<p align="center">
  <img src="docs/assets/logo.svg" alt="Absorb Zero" width="96" height="96">
</p>

<h1 align="center">Absorb Zero</h1>

<p align="center">
  An <a href="https://www.audiobookshelf.org/">Audiobookshelf</a> client for the
  <a href="https://docs.m5stack.com/en/core/CardputerZero">M5Stack Cardputer Zero</a> —
  browse your library, stream or download chapters, and keep listening offline on a
  320 × 170 panel.
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#configure">Configure</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#build">Build</a> ·
  <a href="https://naustudentx18.github.io/absorb-zero/">Landing page</a>
</p>

---

## What it does

- **Browse** — home shows the shelves your server defines; the library lists every
  book. Authors, series and collections are first-class, so you can walk from a
  book to everything else by that author.
- **Play** — the audio clock is the master clock, so a slow network cannot drift
  the position away from what you hear. Skip, jump between chapters, change speed,
  set a sleep timer that pauses, stops or rolls on.
- **Download** — take a book with you and it plays with the network unplugged.
  The downloads list shows progress and removes files.
- **Keep track** — bookmarks, notes and quotes, written on the device and read
  back through the same Audiobookshelf account.
- **Badges** — the badge catalogue is computed from your own listening data, on
  the device, with no account anywhere else.
- **Settings** — twenty-nine groups, mirroring the Absorb app. The ones this
  device cannot act on are shown disabled with the reason; the ones it can,
  work.

Every screen has a row of buttons along the bottom that names what it can do.
Down past the last row moves onto the bar, left and right walk it, Enter presses.
Letter keys remain a shortcut.

## Install

On the Cardputer Zero the app is an ordinary package:

```bash
sudo apt update
sudo apt install absorb-zero
```

Or install the release archive directly:

```bash
scp absorb-zero_0.1.0_rev1_arm64.deb fogo@<device>:/tmp/
ssh fogo@<device> sudo dpkg -i /tmp/absorb-zero_0.1.0_rev1_arm64.deb
```

The launcher picks the app up on its own — there is no service to restart.

## Configure

The app needs the address of your Audiobookshelf server and a token. That is the
whole setup:

```bash
mkdir -p ~/.config/absorb-zero
cat > ~/.config/absorb-zero/settings.json <<'EOF'
{
  "server":  "http://192.168.1.50:13378",
  "stream":  "http://192.168.1.50:13380",
  "token":   "YOUR-ABS-TOKEN",
  "library_id": "c3257e63-78ff-4901-8b5e-f72369275aba"
}
EOF
chmod 600 ~/.config/absorb-zero/settings.json
```

The file holds your token, so keep it to your own account. The app writes it back
with the same permissions.

| Key | What it does | Default |
|---|---|---|
| `server` | The Audiobookshelf API base URL. | `http://192.168.4.219:13378` |
| `stream` | The `absorb-streamd` base URL. | `http://192.168.4.219:13380` |
| `token` | An Audiobookshelf API token. | from `ABS_TOKEN` |
| `library_id` | Which library to open. | the first book library |
| `theme` | The accent colour. | `wavelength` |
| `sort_key` | `title`, `author` or `duration`. | `title` |
| `speed` | Playback speed, `0.8` to `2.0`. | `1.0` |
| `skip_back` / `skip_forward` | Skip distances in seconds. | `15` / `30` |
| `sleep_end_action` | `pause`, `stop` or `chapter`. | `pause` |
| `audio_device` | Where the sound goes. Empty means the codec; `default` goes through PipeWire, which is how a Bluetooth speaker gets it. | the codec |
| `cover_cache_mb` | Disk the cover cache may use. | `64` |

### The stream proxy

The Cardputer Zero has no AAC decoder and Audiobookshelf serves M4B, so
`absorb-streamd` sits beside your Audiobookshelf server and transcodes to MP3 as
the bytes are requested. It also serves covers at the size the panel wants, and
validates every request against your token before it touches a file.

```bash
ABS_BASE=http://127.0.0.1:13378 \
STREAMD_BIND=0.0.0.0 STREAMD_PORT=13380 \
python3 server/absorb-streamd/absorb_streamd.py
```

```
GET /items/<id>/stream?offset=<sec>&token=<t>   → 200 audio/mpeg (chunked)
GET /items/<id>/cover?w=<px>&token=<t>         → 200 image/jpeg
GET /health?token=<t>                          → 200 {"ok": true}
```

## Controls

| Key | Action |
|---|---|
| <kbd>←</kbd> <kbd>→</kbd> | Change tab. On the action bar, move along it. |
| <kbd>↑</kbd> <kbd>↓</kbd> | Move through the list. Past the last row moves onto the action bar. |
| <kbd>Enter</kbd> | Open what is selected. On the action bar, press the button. |
| <kbd>Esc</kbd> | Go back. Held, it stops playback and saves the settings. |
| <kbd>Space</kbd> | Play and pause. |
| <kbd>Tab</kbd> | Next tab, or start typing in the search field. |
| <kbd>Del</kbd> | Remove the selected bookmark or download. |
| <kbd>Fn</kbd>+<kbd>←</kbd> <kbd>→</kbd> | Previous and next chapter. |

Shortcuts: <kbd>d</kbd> download · <kbd>q</kbd> queue · <kbd>a</kbd> author ·
<kbd>s</kbd> series · <kbd>b</kbd> bookmarks · <kbd>n</kbd> notes ·
<kbd>l</kbd> downloads · <kbd>w</kbd> queue · <kbd>o</kbd> collections.

## Build

The app is plain C++ over LVGL. The desktop build runs in a simulator window
with a virtual keypad; the device build cross-compiles to arm64.

```bash
# Desktop simulator
cmake --preset linux-x86-64
cmake --build build/linux-x86-64 --config Release
./build/linux-x86-64/Release/absorb_zero

# Device package
cmake --preset cp0-cross
cmake --build build/cp0-cross --config Release --target package
ls dist/absorb-zero_0.1.0_rev1_arm64.deb
```

Tests and store screenshots:

```bash
./scripts/run-tests.sh        # 13 host tests
./scripts/make-screenshots.sh  # the store pictures
```

Deploying to a device over SSH:

```bash
DEVICE=192.168.1.42 ./scripts/deploy-device.sh
```

## Layout

```
src/app/       the shell: screens, key routing, the action bar
src/audio/     the MP3 decoder and the ALSA sink
src/data/      the Audiobookshelf client, notes, badges, the download manager
src/platform/  framebuffer, evdev input, ALSA, screenshots
server/        absorb-streamd, the server-side transcode proxy
tests/         host tests, one file per area
docs/          the landing page
```

## Licence

GPL-3.0-only. Not affiliated with M5Stack or Audiobookshelf.
