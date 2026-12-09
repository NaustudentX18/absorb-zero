<p align="center">
  <img src="docs/assets/logo.svg" alt="Absorb Zero" width="104" height="104">
</p>

<h1 align="center">Absorb Zero</h1>

<p align="center">
  <b>A Material 3 Expressive <a href="https://www.audiobookshelf.org/">Audiobookshelf</a> client built from scratch in C++17 &amp; LVGL 9.5 for the <a href="https://docs.m5stack.com/en/core/CardputerZero">M5Stack Cardputer Zero</a>.</b>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Target-Cardputer%20Zero%20(arm64)-00897B?style=flat-square" alt="Target">
  <img src="https://img.shields.io/badge/UI-LVGL%209.5%20%C2%B7%20320%C3%97170-4DB6AC?style=flat-square" alt="LVGL 9.5">
  <img src="https://img.shields.io/badge/Audio-WSOLA%200.5x--3.0x%20%2B%20Voice%20EQ-2E6FB0?style=flat-square" alt="Audio">
  <img src="https://img.shields.io/badge/License-GPL--3.0-blue?style=flat-square" alt="GPL-3.0">
</p>

<p align="center">
  <a href="#-screenshots">Screenshots</a> ·
  <a href="#-features">Features</a> ·
  <a href="#-step-by-step-setup">Step-by-Step Setup</a> ·
  <a href="#-step-by-step-user-guide">User Guide</a> ·
  <a href="#-controls--shortcuts">Controls</a> ·
  <a href="#-build--test">Build &amp; Test</a> ·
  <a href="https://naustudentx18.github.io/absorb-zero/">Landing Page</a>
</p>

---

## 📸 Screenshots

All six screens below are captured live at the Cardputer Zero's native **320 × 170** resolution against an 83-book Audiobookshelf library:

| Home (Hero + Shelves) | Library (3-Col Cover Grid) | Book Detail |
| :---: | :---: | :---: |
| ![Home](screenshot/home.png) | ![Library](screenshot/library.png) | ![Detail](screenshot/detail.png) |
| **Absorbing Player** | **Stats & 7-Day Activity** | **Settings (29 Groups)** |
| ![Player](screenshot/player.png) | ![Stats](screenshot/stats.png) | ![Settings](screenshot/settings.png) |

---

## ✨ Features

- **Material 3 Expressive UI at 320 × 170:** Dynamic HCT `ColorScheme` extracted from cover art (`vivid_in_dark()` + configurable Cover Glow `off | subtle | vivid`), rounded cards and pill chips, `Phosphor-Fill` telemetry icons (Wi-Fi & battery %), and CJK fallback for non-Latin titles.
- **Cover Grid Default with Full Clean Metadata:** Browse 3 covers across with progress badges (`New` / `%` / `Done`), duration, offline & series `#seq` badges, 2-line title, author, series/narrator, and progress bar—or tap `v` / `View` to switch to List mode anytime.
- **Pitch-Preserving Playback (`0.50×` – `3.00×`):** Fixed-point WSOLA time-stretching preserves natural voice pitch at fast speeds, backed by **Voice Clarity EQ** (`flat | voice | bass | treble`), soft-limited preamp boost (`0–9 dB`), **5 s sleep-timer fade-out**, **smart rewind on resume**, and **per-book speed memory**.
- **Non-Blocking Async Engine & True Offline Mode:** Library loading, search, author/series/collection browsing, progress syncing, and cover caching run on a two-lane background worker so the keypad never freezes. Downloaded books (`~/.local/share/absorb-zero/books/`) stay browsable and playable with zero LAN access.
- **Complete Audiobook Workflow:** Persistent play queue with `Play Next` and `Auto-queue next book in series`, chapter list & chapter skipping, bookmarks (create/edit/delete + `This Book | All` filter), notes & quotes, 7-day listening activity chart, streak tracking, and 33 local achievement tiers.
- **29-Group Settings & Diagnostics:** On-device `Username / Password` Audiobookshelf login, editable Server & Stream Proxy URLs, connection tester, rotating file logger, and in-app Log Viewer.

---

## 🚀 Step-by-Step Setup

### Step 1 — Run the Stream Proxy (`absorb-streamd`) on Your Server

The Cardputer Zero has no hardware AAC decoder while most Audiobookshelf libraries use `.m4b` (AAC). `absorb-streamd` runs alongside your Audiobookshelf server, authenticates every request against your ABS token, transcodes audio on the fly to MP3 (`48 kbps mono 24 kHz`), and serves resized JPEG covers.

```bash
# On the machine hosting Audiobookshelf (requires Python 3 and ffmpeg):
cd server/absorb-streamd
ABS_BASE=http://127.0.0.1:13378 \
STREAMD_BIND=0.0.0.0 \
STREAMD_PORT=13380 \
python3 absorb_streamd.py
```

Verify it is reachable:

```bash
curl "http://<server-ip>:13380/health?token=<your-abs-token>"
# → {"ok": true}
```

> [!TIP]
> A sample systemd unit is included at [server/absorb-streamd/absorb-streamd.service](server/absorb-streamd/absorb-streamd.service) so you can run `absorb-streamd` automatically in the background.

### Step 2 — Install Absorb Zero on Your Cardputer Zero

Copy and install the `.deb` package over SSH (or deploy directly from source with `./scripts/deploy-device.sh`):

```bash
# Install an existing release .deb on the device:
scp dist/absorb-zero_0.1.0_rev1_arm64.deb fogo@<device-ip>:/tmp/
ssh fogo@<device-ip> "sudo dpkg -i /tmp/absorb-zero_0.1.0_rev1_arm64.deb"
```

APPLaunch automatically detects `/usr/share/APPLaunch/applications/absorb-zero.desktop` and adds **Absorb Zero** to your launcher.

### Step 3 — Connect & Sign In

You can sign in **directly on the Cardputer Zero** with your keypad:

1. Launch **Absorb Zero** and press **`5`** to open **Set** (Settings).
2. Scroll to **Connection** (`X` / `Down`) and press **`Enter`**.
3. Set **Server** (`http://<abs-ip>:13378`) and **Stream proxy** (`http://<abs-ip>:13380`).
4. Select **Login (User/Pass)**, enter your Audiobookshelf username and password (masked on screen), and press **`Enter`**.
5. Absorb Zero fetches your JWT token, saves it with `0600` permissions to `~/.config/absorb-zero/settings.json`, and loads your library automatically.

<details>
<summary>Optional: Pre-configure <code>settings.json</code> over SSH</summary>

```bash
mkdir -p ~/.config/absorb-zero
cat > ~/.config/absorb-zero/settings.json <<'EOF'
{
  "server": "http://192.168.1.50:13378",
  "stream": "http://192.168.1.50:13380",
  "token": "YOUR-ABS-TOKEN"
}
EOF
chmod 600 ~/.config/absorb-zero/settings.json
```

</details>

---

## 📖 Step-by-Step User Guide

### 1. Navigating the Tabs & Action Bar
- Press **`1`–`5`** or **`Tab`** to switch between the 5 top tabs: **Home**, **Lib**, **Play**, **Stats**, and **Set**.
- The top-right strip displays live **Wi-Fi / Offline status** and **Battery %**.
- Every screen has an **Action Bar** along the bottom naming its primary actions. Press **`M`** (or **`Down`** past the last item, or **`Fn+1`–`Fn+6`**) to focus/trigger any button without memorizing letter shortcuts.

### 2. Browsing Home & the Cover Grid Library
1. **Home (`1`):** The top **Continue Absorbing** hero card lets you jump right back into your active book (`Enter` for details, `P` or `Space` to resume). Below it, use **`[`** / **`]`** (or **`Z`** / **`C`** on the hero card) to switch between your Audiobookshelf shelves (`Continue Listening`, `Continue Series`, `Recently Added`, `Discover`).
2. **Library (`2`):** Opens in **3-column Cover Grid** mode by default:
   - Navigate cards with **`F` / `X` / `Z` / `C`** (Up / Down / Left / Right).
   - Press **`V`** to toggle between **Cover Grid** and **List** views.
   - Press **`/`** for live incremental search across titles, authors, and series (`ESC` clears search).
   - Use **`A`** (Authors), **`S`** (Series), **`O`** (Collections), or click the top **All / Active / Done / Offline** filter pill to narrow your library.

### 3. Book Details & Offline Downloads
1. Press **`Enter`** on any book to open **Detail** (shows full cover art, series `#seq`, narrator, year, duration, chapter count, progress bar, and scrollable description).
2. Scroll the description with **`F` / `X`** (Up / Down).
3. Press **`D`** (or select **Get**) to transcode and download a verified SHA-256 offline copy to `~/.local/share/absorb-zero/books/<id>/book.mp3`.
4. Press **`Finish`** in the action bar to mark finished/unfinished, **`0`** to reset progress, or **`Next` / `Q`** to insert at the front or back of your Play Queue.
5. Toggle **Offline mode** under `Settings → Connection` (or launch away from your home network) to browse and play downloaded books with zero network traffic.

### 4. Playing, Speed, EQ & Sleep Timer
1. Press **`Space`** or **`P`** to start/pause playback; the **Absorbing Player (`3`)** shows cover-tinted Material 3 styling with **dual Chapter + Book progress bars** and elapsed/remaining clocks.
2. **Speed & EQ:** Press **`S`** to cycle pitch-preserving playback speed (`0.8x` → `2.0x`, or configure `0.5x–3.0x` & **Per-book speed** in `Settings → Player`). Press **`E`** to cycle **EQ presets** (`flat | voice | bass | treble`).
3. **Scrubbing & Chapters:** Press **`Z` / `C`** (or `SkipBack` / `SkipForward`) to skip ±15s/30s, **`,` / `.`** to scrub ±10s, **`Up` (`F`)** to open the Chapter picker, or **`Fn+Q` / `Fn+E`** (`PrevTrack` / `NextTrack`) to jump chapters.
4. **Sleep Timer:** Click **Sleep** (or press **`T`** in Player to enter custom minutes). Audio smoothly fades out over the final 5 seconds before pausing, stopping, or finishing the current chapter (`Settings → When the timer ends`).

### 5. Bookmarks, Notes, Quotes & Stats
- While playing or viewing a book: press **`B`** to add a **Bookmark**, **`N`** to add a **Note**, or **`U`** to save a **Quote**.
- From Home/Library: press **`B`** for **Bookmarks** (`E` to edit title, `B` to toggle `This Book | All`, `Del` to delete) or **`N`** for **Notes & Quotes** (`N` to toggle `This Book | All`).
- Press **`W`** anywhere to open the persistent **Queue** (`J` / `K` to reorder, `Del` to remove).
- Open **Stats (`4`)** for your year total, active/finished counts, **current listening streak**, **7-day bar chart**, daily goal bar, and **Badges** (33 tiers across Reading, Library, Exploration, and Dedication).

### 6. Audio Output (Headphones, Speaker & Bluetooth)
- **3.5 mm Headphones / Onboard Speaker (Default):** Uses `plughw:CARD=ES8389Audio,DEV=0` automatically for low-latency direct codec playback.
- **Bluetooth Speaker (PipeWire):** Pair your Bluetooth speaker on the device and switch `Settings → Player → Audio output` to **`default`**.
- **Volume:** Use **`Fn+A`** (Mute), **`Fn+S`** (Vol −), and **`Fn+D`** (Vol +).

---

## ⌨️ Controls & Shortcuts

On the Cardputer Zero, **`F` / `X` / `Z` / `C`** directly act as **Up / Down / Left / Right** outside text inputs—no `Fn` modifier needed.

| Key | Action |
| :--- | :--- |
| <kbd>F</kbd> / <kbd>X</kbd> / <kbd>Z</kbd> / <kbd>C</kbd> | Navigate Up / Down / Left / Right (scrolls Grid, Shelves, Lists, or Detail description) |
| <kbd>Enter</kbd> | Open book / activate item / press focused Action Bar button |
| <kbd>Space</kbd> | Play / Pause (with automatic smart rewind after ≥30s pause) |
| <kbd>1</kbd> – <kbd>5</kbd> or <kbd>Tab</kbd> | Switch between Home, Library, Player, Stats, Settings |
| <kbd>M</kbd> or <kbd>Fn+1</kbd>–<kbd>Fn+6</kbd> | Focus Action Bar / trigger Action Bar button `1`–`6` |
| <kbd>Esc</kbd> / **Hold <kbd>Esc</kbd>** | Go back / cleanly stop audio, sync progress, save state & exit |
| <kbd>/</kbd> | Incremental search in Library |
| <kbd>V</kbd> | Toggle Library **Cover Grid** / **List** |
| <kbd>A</kbd> / <kbd>S</kbd> / <kbd>O</kbd> | Browse Authors / Series / Collections (in Player: <kbd>S</kbd> cycles Speed) |
| <kbd>D</kbd> | Download / remove offline file (in Detail) |
| <kbd>B</kbd> / <kbd>N</kbd> / <kbd>U</kbd> | Bookmarks / Notes / Quotes (create in Player/Detail; open lists in Home/Lib) |
| <kbd>Q</kbd> / <kbd>W</kbd> | Add to Queue / open Queue overlay (<kbd>J</kbd>/<kbd>K</kbd> reorder, <kbd>Del</kbd> drop) |
| <kbd>E</kbd> / <kbd>T</kbd> / <kbd>,</kbd> / <kbd>.</kbd> | Player: cycle EQ / custom Sleep minutes / scrub −10s / +10s |
| <kbd>[</kbd> / <kbd>]</kbd> | Home: switch shelf |
| <kbd>Fn+A</kbd> / <kbd>Fn+S</kbd> / <kbd>Fn+D</kbd> | Mute / Volume − / Volume + |

---

## 🛠️ Build & Test

```bash
# 1. Run all 16 host C++ unit tests
./scripts/run-tests.sh

# 2. Run all 29 absorb-streamd Python unit tests
python3 -m unittest discover -s server/absorb-streamd

# 3. Build & run the desktop SDL2 simulator
cmake --preset linux-x86-64
cmake --build --preset linux-x86-64-rel -j4
./build/linux-x86-64/Release/absorb_zero

# 4. Regenerate all 6 screenshots via xvfb
./scripts/make-screenshots.sh

# 5. Cross-compile arm64 & build .deb package, then deploy over SSH
cmake --preset cp0-cross
cmake --build --preset cp0-cross-rel -j4
cpack --preset cp0-cross-deb
DEVICE=192.168.4.11 ./scripts/deploy-device.sh
```

---

## 🧩 Architecture

```
┌─ Server (LAN) ───────────────────────────────────────────────┐
│  Audiobookshelf (:13378)                                     │
│    libraries, items, metadata, progress, sessions, bookmarks │
│                      │                                       │
│                      ▼                                       │
│  absorb-streamd (:13380)                                     │
│    • bearer-token validation against ABS                     │
│    • on-demand ffmpeg → MP3 (48 kbps mono 24 kHz)            │
│    • WebP → resized JPEG covers & SHA-256 offline downloads  │
└──────────────────────┬───────────────────────────────────────┘
                       │ LAN HTTP
┌──────────────────────▼───────────────────────────────────────┐
│  Cardputer Zero — absorb-zero (C++17 · LVGL 9.5 · 320×170)   │
│    src/app/      Material 3 shell, Cover Grid, overlays      │
│    src/theme/    HCT tonal palette, cover accent extraction  │
│    src/audio/    minimp3, WSOLA time-stretch, biquad DSP     │
│    src/data/     ABS client, async worker, cache, downloads  │
│    src/platform/ fbdev, evdev keypad, ALSA ES8389, telemetry │
└──────────────────────────────────────────────────────────────┘
```

---

## 📄 Licence & Credits

Licensed under **GPL-3.0-only**. Inspired visually and functionally by [Absorb](https://github.com/pounat/absorb) for Android (`GPL-3.0`), built independently from scratch for the M5Stack Cardputer Zero and [Audiobookshelf](https://www.audiobookshelf.org/). Not affiliated with M5Stack or Audiobookshelf.
