import json, os, socket, subprocess, sys, tempfile, threading, unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import absorb_streamd as svc

class TokenTests(unittest.TestCase):
    def test_rejects_missing_token(self):
        self.assertFalse(svc.token_is_valid(""))

    def test_rejects_unknown_token(self):
        self.assertFalse(svc.token_is_valid("not-a-real-token"))

class TranscodeCommandTests(unittest.TestCase):
    def test_command_uses_mp3_48k_mono_24k(self):
        cmd = svc.build_transcode_command("/media/book.m4b", 0)
        joined = " ".join(cmd)
        self.assertIn("libmp3lame", joined)
        self.assertIn("-b:a 48k", joined)
        self.assertIn("-ac 1", joined)
        self.assertIn("-ar 24000", joined)
        self.assertIn("-f mp3", joined)
        self.assertIn("pipe:1", joined)

    def test_seek_offset_is_passed(self):
        cmd = svc.build_transcode_command("/media/book.m4b", 3600)
        self.assertIn("-ss", cmd)
        self.assertIn("3600", cmd)

class CoverCommandTests(unittest.TestCase):
    def test_cover_converts_webp_to_jpeg(self):
        cmd = svc.build_cover_command("/tmp/c.webp", 320)
        joined = " ".join(cmd)
        self.assertIn("-f", cmd)
        self.assertIn("mjpeg", joined)
        self.assertIn("-vf", cmd)
        self.assertIn("scale=320:-1", joined)


# ---------------------------------------------------------------------------
# Extra coverage for the parts the brief left to the implementer.
# ---------------------------------------------------------------------------

class TranscodeStreamShapeTests(unittest.TestCase):
    def test_output_starts_with_an_mpeg_frame_not_an_id3_tag(self):
        """The device's frame synchroniser wants byte 0 to be a frame sync."""
        cmd = svc.build_transcode_command("/media/book.m4b", 0)
        self.assertIn("-write_xing", cmd)
        self.assertIn("-id3v2_version", cmd)

    def test_no_seek_is_emitted_for_offset_zero(self):
        cmd = svc.build_transcode_command("/media/book.m4b", 0)
        self.assertNotIn("-ss", cmd)

    def test_output_is_a_pipe_not_a_file(self):
        cmd = svc.build_transcode_command("/media/book.m4b", 0)
        self.assertEqual(cmd[-1], "pipe:1")
        self.assertNotIn("-y", cmd)


class LocateOffsetTests(unittest.TestCase):
    def test_offset_inside_first_file(self):
        files = [{"duration": 100.0, "index": 1}, {"duration": 200.0, "index": 2}]
        self.assertEqual(svc.locate_offset(files, 30.0), (0, 30.0))

    def test_offset_crosses_into_second_file(self):
        files = [{"duration": 100.0, "index": 1}, {"duration": 200.0, "index": 2}]
        self.assertEqual(svc.locate_offset(files, 130.0), (1, 30.0))

    def test_offset_on_a_file_boundary(self):
        files = [{"duration": 100.0, "index": 1}, {"duration": 200.0, "index": 2}]
        self.assertEqual(svc.locate_offset(files, 100.0), (1, 0.0))

    def test_offset_past_the_end_lands_on_the_last_file(self):
        files = [{"duration": 100.0, "index": 1}, {"duration": 200.0, "index": 2}]
        self.assertEqual(svc.locate_offset(files, 999.0), (1, 0.0))


class MetaPayloadTests(unittest.TestCase):
    def _item(self):
        return {
            "id": "abc",
            "title": "A Title",
            "subtitle": "A Subtitle",
            "authors": ["An Author"],
            "narrators": ["A Narrator"],
            "duration": 1234.5,
            "chapters": [{"id": 0, "start": 0.0, "end": 10.0, "title": "One"}],
            "files": [{"path": "/mnt/secret/secret.m4b", "duration": 1234.5, "index": 1}],
            "cover_path": "/var/lib/audiobookshelf/metadata/secret/cover.jpg",
        }

    def test_payload_carries_duration_and_chapters(self):
        payload = svc.build_meta_payload(self._item())
        self.assertEqual(payload["duration"], 1234.5)
        self.assertEqual(len(payload["chapters"]), 1)
        self.assertEqual(payload["chapters"][0]["title"], "One")

    def test_payload_carries_title_and_authors(self):
        payload = svc.build_meta_payload(self._item())
        self.assertEqual(payload["title"], "A Title")
        self.assertEqual(payload["authors"], ["An Author"])

    def test_payload_never_leaks_a_filesystem_path(self):
        body = json.dumps(svc.build_meta_payload(self._item()))
        self.assertNotIn("/mnt/secret", body)
        self.assertNotIn(".m4b", body)
        self.assertNotIn("cover.jpg", body)
        self.assertNotIn("/var/lib", body)


class ItemIdValidationTests(unittest.TestCase):
    def test_path_traversal_is_rejected(self):
        self.assertFalse(svc.ITEM_ID_RE.match("../../etc/passwd"))
        self.assertFalse(svc.ITEM_ID_RE.match("a/b"))
        self.assertFalse(svc.ITEM_ID_RE.match(""))

    def test_uuid_like_id_is_accepted(self):
        self.assertTrue(svc.ITEM_ID_RE.match("9aae9524-4ed4-4c97-903d-878befe23383"))


class NameNormalisationTests(unittest.TestCase):
    def test_dict_entries_become_names(self):
        self.assertEqual(svc._names([{"id": "x", "name": "Ada"}]), ["Ada"])

    def test_plain_strings_become_names(self):
        self.assertEqual(svc._names(["Ada"]), ["Ada"])

    def test_empty_input_becomes_empty_list(self):
        self.assertEqual(svc._names(None), [])


class FfmpegIntegrationTests(unittest.TestCase):
    """Real ffmpeg runs; skipped when ffmpeg is not installed."""

    @classmethod
    def setUpClass(cls):
        if not any(os.access(os.path.join(p, "ffmpeg"), os.X_OK)
                   for p in os.environ.get("PATH", "").split(os.pathsep)):
            raise unittest.SkipTest("ffmpeg is not installed")

    def test_transcode_produces_mpeg_layer_iii_mono_24k(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = os.path.join(tmp, "src.m4a")
            subprocess.run(
                ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
                 "-f", "lavfi", "-i", "sine=frequency=440:duration=3",
                 "-c:a", "aac", src],
                check=True, capture_output=True)
            cmd = svc.build_transcode_command(src, 0)
            out = subprocess.run(cmd, check=True, capture_output=True).stdout
            self.assertGreater(len(out), 1000)
            # MPEG audio frame sync: 11 set bits.
            self.assertEqual(out[0], 0xFF)
            self.assertEqual(out[1] & 0xE0, 0xE0)
            # No ID3 tag in front of the frames.
            self.assertNotEqual(out[:3], b"ID3")

    def test_cover_conversion_yields_a_baseline_jpeg(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = os.path.join(tmp, "c.webp")
            subprocess.run(
                ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
                 "-f", "lavfi", "-i", "color=c=red:s=400x400:d=1",
                 "-frames:v", "1", src],
                check=True, capture_output=True)
            cmd = svc.build_cover_command(src, 320)
            out = subprocess.run(cmd, check=True, capture_output=True).stdout
            self.assertTrue(out.startswith(b"\xff\xd8\xff"))
            self.assertTrue(out.rstrip(b"\x00").endswith(b"\xff\xd9"))

    def test_stream_output_coalesces_frames_into_larger_chunks(self):
        """One MP3 frame is 144 bytes; the stream must not be one frame per chunk."""
        with tempfile.TemporaryDirectory() as tmp:
            src = os.path.join(tmp, "src.m4a")
            subprocess.run(
                ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
                 "-f", "lavfi", "-i", "sine=frequency=440:duration=5",
                 "-c:a", "aac", src],
                check=True, capture_output=True)
            process = svc.spawn(svc.build_transcode_command(src, 0))
            chunks = list(svc.stream_output(process))
            total = sum(len(c) for c in chunks)
            self.assertGreater(total, 1000)
            self.assertLess(len(chunks), total / 144.0,
                            "chunks are not coalesced: one MP3 frame each")
            self.assertGreater(max(len(c) for c in chunks), 144)

    def test_stream_output_raises_when_the_peer_disconnects(self):
        """A vanished client must be detected, not waited out on a write error."""
        with tempfile.TemporaryDirectory() as tmp:
            src = os.path.join(tmp, "src.m4a")
            subprocess.run(
                ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
                 "-f", "lavfi", "-i", "sine=frequency=440:duration=60",
                 "-c:a", "aac", src],
                check=True, capture_output=True)

            listener = socket.socket()
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            port = listener.getsockname()[1]

            def client():
                peer = socket.create_connection(("127.0.0.1", port))
                peer.close()

            connector = threading.Thread(target=client)
            connector.start()
            connection, _ = listener.accept()
            connector.join()
            listener.close()

            process = svc.spawn(svc.build_transcode_command(src, 0))
            try:
                with self.assertRaises(svc.ClientDisconnected):
                    for _ in svc.stream_output(process, peer=connection):
                        pass
            finally:
                connection.close()
                if process.poll() is None:
                    process.kill()
                    process.wait()


class DownloadCommandTests(unittest.TestCase):
    def test_transcode_to_file_uses_cache_path(self):
        cmd = svc.build_cache_transcode_command("/media/book.m4b", "/cache/abc.mp3")
        joined = " ".join(cmd)
        self.assertIn("/cache/abc.mp3", joined)
        self.assertIn("-f mp3", joined)
        self.assertNotIn("pipe:1", joined)


if __name__ == "__main__":
    unittest.main()
