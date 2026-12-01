# Third-party sources

## minimp3

- **Upstream:** https://github.com/lieff/minimp3
- **Vendored file:** `minimp3.h`
- **Upstream URL used:** https://raw.githubusercontent.com/lieff/minimp3/master/minimp3.h
- **Upstream commit:** `48e3a085f0e1a99446b34614e1e7f17f09dc2e82` (2026-11-22, "initialise free_format_bytes in mp3dec_detect_cb (issue #161)")
- **SHA-256 of the vendored file:** `eb4b44812cfe77a358aa1820462cc877473a8d97206009ebecd18b60a123875a`
- **Size:** 80975 bytes, 1948 lines
- **License:** public domain (CC0 1.0) — the upstream author dedicated the work
  to the public domain worldwide.
- **Version macro:** upstream does not define `MINIMP3_VERSION`; the commit hash
  above identifies the exact revision that was vendored.

### How it is used

`src/audio/mp3_decoder.cpp` includes the header with `MINIMP3_IMPLEMENTATION`
defined, so the decoder implementation is compiled into exactly one
translation unit (`src/audio/mp3_decoder.cpp`). No other file includes
`minimp3.h`.

The header is unmodified from upstream.
