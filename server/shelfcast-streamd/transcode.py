"""ffmpeg helpers for shelfcast-streamd.

Kept apart from the HTTP layer so the command construction can be unit
tested without a network, an Audiobookshelf server or a device.

Format contract (global constraint G16): the Cardputer Zero has no AAC
decoder, so every stream is transcoded to MP3, 48 kbps, mono, 24 kHz. The
device upsamples mono 24 kHz to stereo 48 kHz before ALSA.
"""

from __future__ import annotations

import os
import select
import socket
import subprocess
import tempfile
from typing import Iterator, List, Optional

# Encoder settings shared by every transcode. See G16.
MP3_ENCODE_ARGS = ["-vn", "-c:a", "libmp3lame", "-b:a", "48k", "-ac", "1", "-ar", "24000"]

# The MP3 muxer writes an ID3v2 tag and a Xing/LAME header by default. The
# device's frame synchroniser wants the first MPEG audio frame at byte 0, so
# both are suppressed.
MP3_MUXER_ARGS = ["-write_xing", "0", "-id3v2_version", "0"]

CHUNK_SIZE = 64 * 1024


def format_offset(offset_seconds: float) -> str:
    """Format a seek offset for ffmpeg, keeping whole seconds integral."""
    value = float(offset_seconds)
    if value.is_integer():
        return str(int(value))
    return f"{value:.3f}"


def build_transcode_command(path: str, offset_seconds: float) -> List[str]:
    """Return the ffmpeg argv that transcodes ``path`` to the device format.

    ``offset_seconds`` seeks into the source before decoding. It is placed
    before ``-i`` so ffmpeg seeks by timestamp instead of decoding and
    discarding the skipped audio.
    """
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error"]
    if offset_seconds > 0:
        cmd += ["-ss", format_offset(offset_seconds)]
    cmd += ["-i", path]
    cmd += MP3_ENCODE_ARGS
    cmd += MP3_MUXER_ARGS
    cmd += ["-f", "mp3", "pipe:1"]
    return cmd


def build_cache_transcode_command(path: str, out_path: str) -> List[str]:
    """Transcode a whole file to the device MP3 format, writing ``out_path``.

    Unlike the streaming command this does not seek and does not write to a
    pipe: the result is a reusable cache file.
    """
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", path]
    cmd += MP3_ENCODE_ARGS
    cmd += MP3_MUXER_ARGS
    cmd += ["-f", "mp3", out_path]
    return cmd

def build_cover_command(path: str, width: int) -> List[str]:
    """Return the ffmpeg argv that turns a cover image into a JPEG.

    Audiobookshelf serves cover art as WebP, which LVGL cannot decode, so the
    image is re-encoded as baseline MJPEG and scaled to ``width`` pixels.
    """
    return [
        "ffmpeg", "-hide_banner", "-loglevel", "error",
        "-i", path,
        "-vf", f"scale={width}:-1",
        "-f", "mjpeg", "pipe:1",
    ]


def spawn(command: List[str]) -> subprocess.Popen:
    """Start ``command`` with stdout piped and stderr captured in a file.

    stderr goes to a temporary file rather than a pipe: ffmpeg can emit more
    diagnostics than a pipe buffer holds, and a full stderr pipe would
    deadlock the transcoder mid-stream.
    """
    stderr_file = tempfile.TemporaryFile()
    process = subprocess.Popen(
        command,
        stdout=subprocess.PIPE,
        stderr=stderr_file,
        bufsize=0,
    )
    process.stderr_file = stderr_file  # type: ignore[attr-defined]
    return process


def read_stderr(process: subprocess.Popen, limit: int = 4096) -> str:
    """Return the captured stderr of ``process`` as text."""
    stream = getattr(process, "stderr_file", None)
    if stream is None:
        return ""
    try:
        stream.seek(0)
        data = stream.read(limit)
    except OSError:
        return ""
    finally:
        stream.close()
    return data.decode("utf-8", "replace").strip()


class ClientDisconnected(Exception):
    """The HTTP peer closed the connection while a stream was running."""


def _peer_is_gone(peer: socket.socket) -> bool:
    """Return True when the peer socket has been closed by the client.

    ``MSG_PEEK`` keeps the byte in the queue: a well-behaved HTTP client
    sends nothing while it is reading a response body, so an empty peek means
    the peer closed the connection.
    """
    try:
        data = peer.recv(1, socket.MSG_PEEK)
    except (BlockingIOError, socket.timeout):
        return False
    except OSError:
        return True
    return not data


def stream_output(process: subprocess.Popen, chunk_size: int = CHUNK_SIZE,
                  peer: Optional[socket.socket] = None) -> Iterator[bytes]:
    """Yield stdout of ``process`` in chunks until it closes.

    ffmpeg emits one MP3 frame (144 bytes at 48 kbps) at a time, so the raw
    pipe would produce a flood of tiny chunks. Reads are coalesced: whatever
    has accumulated is yielded once the pipe has no more data ready, which
    keeps the device pulling in useful blocks without adding latency.

    When ``peer`` is given the client socket is watched as well and
    ``ClientDisconnected`` is raised as soon as the client goes away. Waiting
    for a failed write is not enough: the kernel send buffer swallows tens of
    kilobytes, which at 48 kbps is half a minute of audio.

    The caller owns the process lifetime; a consumer that stops early must
    terminate the process itself.
    """
    assert process.stdout is not None
    fd = process.stdout.fileno()
    buffer = bytearray()

    while True:
        watch = [fd]
        if peer is not None:
            watch.append(peer.fileno())
        try:
            ready, _, _ = select.select(watch, [], [], 0.5)
        except OSError:
            break

        if peer is not None and peer.fileno() in ready and _peer_is_gone(peer):
            raise ClientDisconnected()

        if fd not in ready:
            continue

        try:
            data = os.read(fd, chunk_size)
        except OSError:
            break
        if not data:
            break
        buffer += data
        # Drain anything else already queued before handing the block over.
        while len(buffer) < chunk_size:
            ready, _, _ = select.select([fd], [], [], 0)
            if not ready:
                break
            try:
                more = os.read(fd, chunk_size - len(buffer))
            except OSError:
                more = b""
            if not more:
                break
            buffer += more
        if buffer:
            yield bytes(buffer)
            buffer = bytearray()


def probe_duration(path: str) -> Optional[float]:
    """Return the duration of ``path`` in seconds, or None when unknown."""
    command = [
        "ffprobe", "-v", "error",
        "-show_entries", "format=duration",
        "-of", "default=noprint_wrappers=1:nokey=1",
        path,
    ]
    try:
        process = subprocess.run(command, capture_output=True, timeout=30)
    except (OSError, subprocess.TimeoutExpired):
        return None
    if process.returncode != 0:
        return None
    try:
        return float(process.stdout.decode("utf-8", "replace").strip())
    except ValueError:
        return None
