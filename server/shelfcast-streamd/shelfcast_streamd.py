#!/usr/bin/env python3
"""shelfcast-streamd - the ShelfCast server-side transcode proxy.

Runs on the sleeper next to Audiobookshelf. The device talks to it over the
LAN using the same Audiobookshelf bearer token it already holds:

    GET /items/<id>/stream?offset=<sec>&token=<t>   -> 200 audio/mpeg (chunked)
    GET /items/<id>/cover?w=<px>&token=<t>         -> 200 image/jpeg
    GET /items/<id>/meta?token=<t>                 -> 200 application/json
    GET /health?token=<t>                          -> 200 {"ok": true}

Every request is authenticated against the Audiobookshelf API before any file
is opened, and no response ever contains a filesystem path: media locations
are resolved through ``GET /api/items/<id>`` and stay on the server.

The device has no AAC decoder, so audio is transcoded to MP3 48 kbps mono
24 kHz (global constraint G16).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import logging
import os
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any, Dict, List, Optional, Tuple

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from transcode import (  # noqa: E402  (path set up above)
    ClientDisconnected,
    build_cache_transcode_command,
    build_cover_command,
    build_transcode_command,
    read_stderr,
    spawn,
    stream_output,
)

ABS_BASE = os.environ.get("ABS_BASE", "http://127.0.0.1:13378").rstrip("/")
BIND = os.environ.get("STREAMD_BIND", "192.168.4.219")
PORT = int(os.environ.get("STREAMD_PORT", "13380"))
MAX_CONCURRENT = int(os.environ.get("STREAMD_MAX_CONCURRENT", "2"))

# The client may only ask for sane widths; the device asks for 320.
MIN_COVER_WIDTH = 16
MAX_COVER_WIDTH = 1024

# A token is re-validated against Audiobookshelf at most this often.
TOKEN_CACHE_TTL = 60.0
TOKEN_NEGATIVE_CACHE_TTL = 10.0
TOKEN_CACHE_MAX = 64

ITEM_ID_RE = re.compile(r"^[A-Za-z0-9_-]{1,64}$")

log = logging.getLogger("shelfcast-streamd")

_token_cache: Dict[str, Tuple[float, bool]] = {}
_token_cache_lock = threading.Lock()
_transcode_slots = threading.BoundedSemaphore(max(1, MAX_CONCURRENT))


# --------------------------------------------------------------------------
# Authentication
# --------------------------------------------------------------------------

def _token_key(token: str) -> str:
    """Return a cache key for ``token`` that does not contain the token."""
    return hashlib.sha256(token.encode("utf-8")).hexdigest()


def _check_token(token: str) -> Tuple[bool, bool]:
    """Validate ``token`` against Audiobookshelf.

    Returns ``(valid, upstream_ok)``. ``upstream_ok`` is False when
    Audiobookshelf could not be reached, which is different from the token
    being rejected.
    """
    if not token:
        return False, True
    request = urllib.request.Request(
        ABS_BASE + "/api/me",
        headers={"Authorization": "Bearer " + token},
    )
    try:
        with urllib.request.urlopen(request, timeout=5) as response:
            return response.status == 200, True
    except urllib.error.HTTPError as error:
        error.close()
        return False, True
    except Exception:
        return False, False


def token_is_valid(token: str) -> bool:
    """Return True when ``token`` is a live Audiobookshelf bearer token."""
    if not token:
        return False

    key = _token_key(token)
    now = time.monotonic()
    with _token_cache_lock:
        cached = _token_cache.get(key)
        if cached is not None and cached[0] > now:
            return cached[1]

    valid, upstream_ok = _check_token(token)
    if not upstream_ok:
        # Do not cache an upstream failure as a verdict on the token.
        return False

    ttl = TOKEN_CACHE_TTL if valid else TOKEN_NEGATIVE_CACHE_TTL
    with _token_cache_lock:
        if len(_token_cache) >= TOKEN_CACHE_MAX:
            expired = [k for k, v in _token_cache.items() if v[0] <= now]
            for stale in expired:
                del _token_cache[stale]
            if len(_token_cache) >= TOKEN_CACHE_MAX:
                oldest = min(_token_cache.items(), key=lambda kv: kv[1][0])[0]
                del _token_cache[oldest]
        _token_cache[key] = (now + ttl, valid)
    return valid


# --------------------------------------------------------------------------
# Audiobookshelf item resolution
# --------------------------------------------------------------------------

class ItemNotFound(Exception):
    """The item id does not exist in Audiobookshelf."""


class UpstreamError(Exception):
    """Audiobookshelf could not be queried."""


def _abs_get_json(path: str, token: str) -> Any:
    request = urllib.request.Request(
        ABS_BASE + path,
        headers={"Authorization": "Bearer " + token},
    )
    try:
        with urllib.request.urlopen(request, timeout=15) as response:
            return json.loads(response.read().decode("utf-8"))
    except urllib.error.HTTPError as error:
        if error.code == 404:
            raise ItemNotFound(path)
        raise UpstreamError(f"audiobookshelf returned {error.code}")
    except Exception as error:
        raise UpstreamError(str(error))


def _names(value: Any) -> List[str]:
    """Normalise an Audiobookshelf author/narrator field to a list of names."""
    names: List[str] = []
    for entry in value or []:
        if isinstance(entry, dict):
            name = entry.get("name")
        else:
            name = entry
        if name:
            names.append(str(name))
    return names


def _abs_get_bytes(path: str, token: str) -> bytes:
    """Fetch a binary asset from Audiobookshelf, e.g. the cover image."""
    request = urllib.request.Request(
        ABS_BASE + path,
        headers={"Authorization": "Bearer " + token},
    )
    try:
        with urllib.request.urlopen(request, timeout=15) as response:
            return response.read()
    except urllib.error.HTTPError as error:
        if error.code == 404:
            raise ItemNotFound(path)
        error.close()
        raise UpstreamError(f"audiobookshelf returned {error.code}")
    except Exception as error:
        raise UpstreamError(str(error))


def resolve_item(item_id: str, token: str) -> Dict[str, Any]:
    """Resolve ``item_id`` through the Audiobookshelf API.

    The returned dict carries the server-side file locations; they are never
    sent to the client.
    """
    if not ITEM_ID_RE.match(item_id):
        raise ItemNotFound(item_id)

    data = _abs_get_json("/api/items/" + urllib.parse.quote(item_id), token)
    if not isinstance(data, dict):
        raise ItemNotFound(item_id)

    media = data.get("media") or {}
    metadata = media.get("metadata") or {}

    files: List[Dict[str, Any]] = []
    for audio_file in sorted(media.get("audioFiles") or [],
                             key=lambda af: af.get("index") or 0):
        file_metadata = audio_file.get("metadata") or {}
        path = file_metadata.get("path")
        if not path:
            continue
        duration = audio_file.get("duration")
        if duration is None:
            duration = probe_duration(path)
        files.append({
            "path": path,
            "duration": float(duration or 0.0),
            "index": audio_file.get("index"),
        })

    chapters = []
    for chapter in media.get("chapters") or []:
        chapters.append({
            "id": chapter.get("id"),
            "start": chapter.get("start"),
            "end": chapter.get("end"),
            "title": chapter.get("title"),
        })

    total_duration = media.get("duration")
    if total_duration is None:
        total_duration = sum(f["duration"] for f in files)

    authors = _names(metadata.get("authors"))
    if not authors and metadata.get("authorName"):
        authors = [metadata["authorName"]]
    narrators = _names(metadata.get("narrators"))
    if not narrators and metadata.get("narratorName"):
        narrators = [metadata["narratorName"]]

    return {
        "id": data.get("id", item_id),
        "title": metadata.get("title") or data.get("title") or "",
        "subtitle": metadata.get("subtitle") or "",
        "authors": authors,
        "narrators": narrators,
        "duration": float(total_duration or 0.0),
        "chapters": chapters,
        "files": files,
    }


def build_meta_payload(item: Dict[str, Any]) -> Dict[str, Any]:
    """Build the JSON body of ``/items/<id>/meta``.

    Deliberately free of any filesystem information.
    """
    return {
        "id": item["id"],
        "title": item["title"],
        "subtitle": item["subtitle"],
        "authors": item["authors"],
        "narrators": item["narrators"],
        "duration": item["duration"],
        "chapters": item["chapters"],
        "tracks": [
            {"index": f["index"], "duration": f["duration"]}
            for f in item["files"]
        ],
    }


def locate_offset(files: List[Dict[str, Any]], offset: float) -> Tuple[int, float]:
    """Map a book-relative offset onto (file index, offset inside that file).

    Multi-file books are stored as one file per chapter, so a global offset
    has to be translated before the transcoder can seek.
    """
    remaining = float(offset)
    for index, entry in enumerate(files):
        duration = entry["duration"]
        if duration > 0 and remaining >= duration:
            remaining -= duration
            continue
        return index, max(remaining, 0.0)
    return len(files) - 1, 0.0


CACHE_DIR = os.environ.get("STREAMD_CACHE", "/var/tmp/shelfcast-streamd")
CACHE_TTL = 24 * 60 * 60

# One lock per item. Two clients asking for the same book must not transcode
# it into the same file at the same time: the second one would overwrite the
# first one's output and the recorded digest would no longer match the file.
_transcode_locks: Dict[str, threading.Lock] = {}
_transcode_locks_guard = threading.Lock()


def _transcode_lock(item_id: str) -> threading.Lock:
    with _transcode_locks_guard:
        lock = _transcode_locks.get(item_id)
        if lock is None:
            lock = threading.Lock()
            _transcode_locks[item_id] = lock
        return lock


def cache_paths(item_id: str) -> Tuple[str, str]:
    safe = re.sub(r"[^A-Za-z0-9_-]", "", item_id)[:64]
    return os.path.join(CACHE_DIR, safe + ".mp3"), os.path.join(CACHE_DIR, safe + ".json")


def cache_ready(item_id: str) -> Optional[Dict[str, Any]]:
    mp3, meta = cache_paths(item_id)
    if not os.path.isfile(mp3) or not os.path.isfile(meta):
        return None
    if time.time() - os.path.getmtime(mp3) > CACHE_TTL:
        return None
    try:
        with open(meta, "r", encoding="utf-8") as handle:
            info = json.load(handle)
    except (OSError, json.JSONDecodeError):
        return None
    # The digest must describe the file that is actually on disk. A cache
    # entry written by an interrupted or racing transcode is not usable.
    if info.get("state") != "ready":
        return None
    if info.get("size") != os.path.getsize(mp3):
        return None
    return info


def build_download(item: Dict[str, Any]) -> Dict[str, Any]:
    """Transcode the item once into the cache. Idempotent.

    The transcode runs into a temporary file and is moved into place
    atomically, so a reader never sees a half-written MP3 and the recorded
    digest always describes the file on disk.
    """
    item_id = item["id"]
    os.makedirs(CACHE_DIR, exist_ok=True)
    existing = cache_ready(item_id)
    if existing:
        return existing
    mp3, meta_path = cache_paths(item_id)
    files = item.get("files") or []
    if not files:
        raise ItemNotFound("no audio")

    with _transcode_lock(item_id):
        # Another request may have finished the transcode while we waited.
        existing = cache_ready(item_id)
        if existing:
            return existing
        # Transcode into a scratch file, then move it into place.
        scratch = mp3 + ".part"
        try:
            if len(files) == 1:
                command = build_cache_transcode_command(files[0]["path"], scratch)
                subprocess.run(command, check=True)
            else:
                listing = tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False)
                try:
                    for entry in files:
                        escaped = entry["path"].replace("'", "'\\''")
                        listing.write("file '" + escaped + "'\n")
                    listing.close()
                    command = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
                               "-f", "concat", "-safe", "0", "-i", listing.name]
                    command += ["-vn", "-c:a", "libmp3lame", "-b:a", "48k", "-ac", "1",
                                "-ar", "24000", "-f", "mp3", scratch]
                    subprocess.run(command, check=True)
                finally:
                    os.unlink(listing.name)
            # Hash the finished file, then publish it with a rename.
            digest = hashlib.sha256()
            with open(scratch, "rb") as handle:
                for chunk in iter(lambda: handle.read(1024 * 1024), b""):
                    digest.update(chunk)
            size = os.path.getsize(scratch)
            os.replace(scratch, mp3)
        finally:
            if os.path.exists(scratch):
                os.unlink(scratch)
        info = {"state": "ready", "size": size, "sha256": digest.hexdigest()}
        meta_tmp = meta_path + ".part"
        with open(meta_tmp, "w", encoding="utf-8") as handle:
            json.dump(info, handle)
        os.replace(meta_tmp, meta_path)
        return info

# --------------------------------------------------------------------------
# HTTP layer
# --------------------------------------------------------------------------

class StreamdHandler(BaseHTTPRequestHandler):
    server_version = "shelfcast-streamd/1.0"
    protocol_version = "HTTP/1.1"

    # Idle-connection timeout. Applied per socket operation, so a long
    # stream that keeps producing data is never cut short by it.
    timeout = 300

    # -- helpers ----------------------------------------------------------

    def log_message(self, format: str, *args: Any) -> None:
        """Log without the query string: it carries the bearer token."""
        log.info("%s %s", self.address_string(), format % args)

    def log_request(self, code: Any = "-", size: Any = "-") -> None:
        log.info("%s %s", self.requestline.split("?", 1)[0], code)

    def _send_json(self, code: int, payload: Dict[str, Any]) -> None:
        body = json.dumps(payload).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def _send_bytes(self, code: int, content_type: str, body: bytes) -> None:
        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def _token(self) -> str:
        parsed = urllib.parse.urlparse(self.path)
        values = urllib.parse.parse_qs(parsed.query).get("token") or [""]
        return values[0]

    def _param(self, name: str, default: str = "") -> str:
        parsed = urllib.parse.urlparse(self.path)
        values = urllib.parse.parse_qs(parsed.query).get(name) or [default]
        return values[0]

    def _authorise(self) -> bool:
        """Validate the token before anything else happens."""
        token = self._token()
        if not token:
            self._send_json(401, {"error": "missing token"})
            return False
        if token_is_valid(token):
            return True
        valid, upstream_ok = _check_token(token)
        if not upstream_ok:
            self._send_json(502, {"error": "audiobookshelf unreachable"})
            return False
        if not valid:
            self._send_json(401, {"error": "invalid token"})
            return False
        return True

    # -- routing ----------------------------------------------------------

    def do_GET(self) -> None:  # noqa: N802  (BaseHTTPRequestHandler API)
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path.rstrip("/") or "/"

        if path == "/health":
            self._handle_health()
            return

        match = re.match(r"^/items/([^/]+)/(stream|cover|meta|download/file)$", path)
        if not match:
            self._send_json(404, {"error": "not found"})
            return

        item_id, action = match.group(1), match.group(2)
        if not self._authorise():
            return

        try:
            item = resolve_item(item_id, self._token())
        except ItemNotFound:
            self._send_json(404, {"error": "item not found"})
            return
        except UpstreamError as error:
            log.warning("audiobookshelf lookup failed: %s", error)
            self._send_json(502, {"error": "audiobookshelf unreachable"})
            return

        if action == "meta":
            self._handle_meta(item)
        elif action == "cover":
            self._handle_cover(item)
        elif action == "download/file":
            self._handle_download_file(item)
        else:
            self._handle_stream(item)

    def do_POST(self) -> None:  # noqa: N802
        parsed = urllib.parse.urlparse(self.path)
        match = re.match(r"^/items/([^/]+)/download$", parsed.path.rstrip("/") or "/")
        if not match:
            self._send_json(404, {"error": "not found"})
            return
        if not self._authorise():
            return
        try:
            item = resolve_item(match.group(1), self._token())
            info = build_download(item)
        except ItemNotFound:
            self._send_json(404, {"error": "item not found"})
            return
        except (subprocess.CalledProcessError, OSError) as error:
            log.warning("download transcode failed: %s", error)
            self._send_json(500, {"error": "transcode failed"})
            return
        self._send_json(200, info)

    def _handle_download_file(self, item: Dict[str, Any]) -> None:
        try:
            info = cache_ready(item["id"]) or build_download(item)
        except (subprocess.CalledProcessError, OSError, ItemNotFound) as error:
            log.warning("download transcode failed: %s", error)
            self._send_json(500, {"error": "transcode failed"})
            return
        if not info:
            self._send_json(409, {"error": "not ready"})
            return
        mp3, _meta = cache_paths(item["id"])
        try:
            with open(mp3, "rb") as handle:
                body = handle.read()
        except OSError:
            self._send_json(500, {"error": "cache read failed"})
            return
        self._send_bytes(200, "audio/mpeg", body)

    def do_HEAD(self) -> None:  # noqa: N802
        self.send_response(405)
        self.send_header("Allow", "GET")
        self.send_header("Content-Length", "0")
        self.end_headers()

    # -- endpoints --------------------------------------------------------

    def _handle_health(self) -> None:
        if not self._authorise():
            return
        self._send_json(200, {"ok": True})

    def _handle_meta(self, item: Dict[str, Any]) -> None:
        self._send_json(200, build_meta_payload(item))

    def _handle_cover(self, item: Dict[str, Any]) -> None:
        try:
            width = int(self._param("w", "320"))
        except ValueError:
            width = 320
        width = max(MIN_COVER_WIDTH, min(MAX_COVER_WIDTH, width))

        # Audiobookshelf serves the cover as WebP, which LVGL cannot decode.
        # Pull the bytes over the API and re-encode them as baseline JPEG.
        try:
            raw = _abs_get_bytes(
                "/api/items/" + urllib.parse.quote(item["id"]) + "/cover", self._token())
        except ItemNotFound:
            self._send_json(404, {"error": "cover not found"})
            return
        except UpstreamError as error:
            log.warning("cover fetch failed for item %s: %s", item["id"], error)
            self._send_json(502, {"error": "audiobookshelf unreachable"})
            return

        try:
            data = self._convert_cover(raw, width)
        except Exception as error:
            log.warning("cover conversion failed for item %s: %s", item["id"], error)
            self._send_json(500, {"error": "cover conversion failed"})
            return

        if not data:
            self._send_json(500, {"error": "cover conversion produced no data"})
            return
        self._send_bytes(200, "image/jpeg", data)

    def _convert_cover(self, raw: bytes, width: int) -> bytes:
        """Re-encode cover bytes as a baseline JPEG of the requested width."""
        with tempfile.NamedTemporaryFile(suffix=".cover") as temp:
            temp.write(raw)
            temp.flush()
            process = spawn(build_cover_command(temp.name, width))
            assert process.stdout is not None
            data = process.stdout.read()
            process.stdout.close()
            stderr = read_stderr(process)
            if process.wait() != 0:
                raise RuntimeError(stderr)
            return data

    def _handle_stream(self, item: Dict[str, Any]) -> None:
        files = item["files"]
        if not files:
            self._send_json(404, {"error": "item has no audio"})
            return

        try:
            offset = float(self._param("offset", "0"))
        except ValueError:
            offset = 0.0
        if offset < 0:
            offset = 0.0

        index, local_offset = locate_offset(files, offset)
        if index < 0 or index >= len(files):
            self._send_json(404, {"error": "offset beyond media"})
            return
        if offset >= item["duration"] > 0:
            self._send_json(404, {"error": "offset beyond media"})
            return

        if not _transcode_slots.acquire(blocking=False):
            self._send_json(503, {"error": "too many concurrent streams"})
            return

        try:
            self._stream_files(files, index, local_offset)
        finally:
            _transcode_slots.release()

    def _stream_files(self, files: List[Dict[str, Any]], index: int,
                      local_offset: float) -> None:
        """Transcode from ``index`` onwards and push the MP3 frames out."""
        self.send_response(200)
        self.send_header("Content-Type", "audio/mpeg")
        self.send_header("Transfer-Encoding", "chunked")
        self.send_header("Cache-Control", "no-store")
        self.end_headers()

        for position in range(index, len(files)):
            entry = files[position]
            seek = local_offset if position == index else 0.0
            command = build_transcode_command(entry["path"], seek)
            process = spawn(command)
            aborted = False
            try:
                for chunk in stream_output(process, peer=self.connection):
                    self._write_chunk(chunk)
            except ClientDisconnected:
                log.info("client disconnected during stream")
                aborted = True
                # The chunked body was never terminated, so this connection
                # cannot be reused for another request.
                self.close_connection = True
                self._kill(process)
            except (BrokenPipeError, ConnectionResetError, socket.timeout) as error:
                log.info("client disconnected during stream: %s", error)
                aborted = True
                self.close_connection = True
                self._kill(process)
            finally:
                stderr = read_stderr(process)
                returncode = process.wait()
            if aborted:
                return
            if returncode:
                log.warning("transcode of file %s failed (rc=%s): %s",
                            entry["index"], returncode, stderr[:200])

        try:
            self.wfile.write(b"0\r\n\r\n")
            self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError, socket.timeout):
            pass

    def _write_chunk(self, data: bytes) -> None:
        self.wfile.write(b"%X\r\n" % len(data) + data + b"\r\n")
        self.wfile.flush()

    def _kill(self, process: Any) -> None:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="ShelfCast transcode proxy")
    parser.add_argument("--bind", default=BIND, help="address to listen on")
    parser.add_argument("--port", type=int, default=PORT, help="port to listen on")
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args(argv)

    logging.basicConfig(
        level=logging.DEBUG if args.verbose else logging.INFO,
        format="%(asctime)s %(levelname)s %(message)s",
    )

    server = ThreadingHTTPServer((args.bind, args.port), StreamdHandler)
    server.daemon_threads = True
    log.info("shelfcast-streamd listening on %s:%d, audiobookshelf at %s",
             args.bind, args.port, ABS_BASE)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
