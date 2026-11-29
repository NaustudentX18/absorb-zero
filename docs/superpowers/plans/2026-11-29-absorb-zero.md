# Absorb Zero Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build an Absorb Zero — a Cardputer Zero app that clones the Absorb Audiobookshelf client's screens, features and visual language, talking to the live Audiobookshelf server over the home LAN.

**Architecture:** The device is a thin LVGL client. All media work happens on the sleeper: a new `absorb-streamd` service transcodes AAC/m4b to MP3 on demand (the Zero has no AAC decoder) and converts WebP covers to JPEG. The device streams MP3 over plain HTTP, decodes it with `minimp3`, and writes PCM to ALSA; the ALSA write position is the master clock.

**Tech Stack:** C++17, LVGL 9.5, CMake (CardputerZero/Template `cp0-cross` / `linux-x86-64` presets), minimp3, Python 3 (absorb-streamd, stdlib + ffmpeg), ALSA, evdev, fbdev.

**Spec:** `docs/superpowers/specs/2026-11-29-absorb-zero-design.md` — the plan argues from the spec, so the spec travels with it; executors read both.

---

## Global Constraints

These apply to **every** task. Copy them verbatim into any new file or function that could plausibly violate one.

| # | Constraint |
|---|---|
| G1 | Screen is exactly **320×170 px**, RGB565 (R@11, G@5, B@0). A full frame is **108,800 bytes**. Leave 2 px margins. |
| G2 | Display write is `pwrite(fd, buf, 108800, 0)` on `/dev/fb0`. **Never** `write()` (succeeds once, then `ENOSPC`) and **never** a bare `mmap` store. |
| G3 | **Only one process may hold `/dev/fb0`.** Never start the app while another drawing app runs. |
| G4 | Input device is `/dev/input/by-path/platform-3f804000.i2c-event` (TCA8418). Open the by-path symlink or match `tca8418c` in `/proc/bus/input/devices`. |
| G5 | **Never branch on `KEY_FN` (464).** It is never delivered. The driver pre-resolves the Fn layer into `KEY_F1`…`KEY_F12`, `KEY_UP/DOWN/LEFT/RIGHT`, `KEY_PLAYPAUSE`, `KEY_NEXTSONG`, `KEY_PREVIOUSSONG`, `KEY_MUTE`, `KEY_VOLUMEUP/DOWN`. |
| G6 | `F`/`X`/`Z`/`C` must act as Up/Down/Left/Right **directly**, without the Fn modifier, outside text input. |
| G7 | Ignore evdev `value == 2` (auto-repeat) for activation; honour it for scrolling. |
| G8 | Audio device is `plughw:CARD=ES8389Audio,DEV=0` — **not** `default` (PipeWire) and **not** `hw:`. Format 48 kHz S16_LE stereo. |
| G9 | `SCHED_FIFO` priority is `min(80, RLIMIT_RTPRIO)`. Report the value actually obtained. A plain shell has `ulimit -r = 0`. |
| G10 | `mlockall(MCL_CURRENT\|MCL_FUTURE)` fails on this device (`RLIMIT_MEMLOCK` is 8 MB). Lock the two hot audio buffers individually. |
| G11 | **RSS budget ≤ 64 MB.** The device has 361 MB total and runs PipeWire and the launcher. |
| G12 | UI language is **English only**. No i18n framework, no runtime string tables. |
| G13 | Cover cache lives on disk at `$HOME/.config/absorb-zero/covers/`. Offline books at `$HOME/.local/share/absorb-zero/books/<libraryItemId>/`. Settings at `$HOME/.config/absorb-zero/settings.json`. |
| G14 | Do **not** copy Absorb's Dart source. It is GPL-3.0 and a reference only. All code here is original. |
| G15 | No App Store publication. Build a `.deb` and install it on the device privately. |
| G16 | The transcode format is **MP3, 48 kbps, mono, 24 kHz** (`-c:a libmp3lame -b:a 48k -ac 1 -ar 24000`). The device upsamples mono 24 kHz → stereo 48 kHz. |
| G17 | Server base URL is `http://192.168.4.219:13380` (`absorb-streamd`) and `http://192.168.4.219:13378` (Audiobookshelf). Both are LAN-only, plain HTTP, no TLS. |
| G18 | The ABS bearer token is the only credential. It is forwarded as `?token=<t>` to `absorb-streamd` and validated server-side. Never log it. |

---

## File Structure

Locked before task breakdown. Each file has one clear responsibility.

```
~/Work/projects/absorb-zero/
├── CMakeLists.txt                          # extends the Template's, adds our sources
├── CMakePresets.json                       # from the Template
├── app-builder.json                        # manifest, package_name "absorb-zero"
├── PUBLISH.md                              # from the vendor template, filled in
├── config/absorb-zero.conf                 # runtime config (server URL, defaults)
├── src/
│   ├── main.cpp                            # entry: init platform, start app
│   ├── app/
│   │   ├── app.h / app.cpp                 # application object, screen stack
│   │   ├── app_shell.h / app_shell.cpp     # tab strip + 5 tabs + navigation
│   │   ├── navigation.h                    # nav stack API
│   │   └── settings_store.h / .cpp         # persisted settings (JSON)
│   ├── theme/
│   │   ├── tonal_palette.h / .cpp          # Material 3 HCT tonal palette
│   │   ├── color_scheme.h / .cpp           # role set + vibrant variant
│   │   ├── cover_accent.h / .cpp           # dominant hue from a cover
│   │   ├── presets.h / .cpp                # the 11 Absorb presets
│   │   └── icons.h / icons.c               # 40 RGB565 icon sprites
│   ├── platform/
│   │   ├── fbdev.h / fbdev.cpp             # framebuffer, pwrite, backlight
│   │   ├── keypad.h / keypad.cpp           # evdev read, key mapping
│   │   ├── alsa_sink.h / .cpp              # PCM sink, SCHED_FIFO, resample
│   │   └── paths.h / paths.cpp             # config/data dir helpers
│   ├── data/
│   │   ├── http.h / http.cpp               # HTTP/1.1 + chunked + Range
│   │   ├── json.h / json.cpp               # streaming JSON parser
│   │   ├── abs_client.h / .cpp             # ABS API calls
│   │   ├── stream_client.h / .cpp          # absorb-streamd calls
│   │   ├── models.h                        # Book, Author, Series, Progress, Chapter
│   │   └── download_manager.h / .cpp       # offline download state machine
│   ├── audio/
│   │   ├── mp3_decoder.h / .cpp            # minimp3 wrapper
│   │   ├── player.h / player.cpp           # playback state, clock, seek
│   │   └── third_party/minimp3.h           # vendored, pinned
│   ├── screens/
│   │   ├── home_screen.h / .cpp
│   │   ├── library_screen.h / .cpp
│   │   ├── absorbing_screen.h / .cpp
│   │   ├── stats_screen.h / .cpp
│   │   ├── settings_screen.h / .cpp
│   │   ├── book_detail_screen.h / .cpp
│   │   ├── chapters_screen.h / .cpp
│   │   ├── sleep_timer_screen.h / .cpp
│   │   └── author_screen.h / .cpp
│   └── widgets/
│       ├── book_card.h / .cpp              # cover + title + author card
│       ├── shelf_row.h / .cpp              # horizontal scrolling shelf
│       ├── scrubber.h / .cpp               # progress + chapter bar
│       ├── transport_bar.h / .cpp          # play/pause/skip row
│       ├── action_pill.h / .cpp            # Chapters / Details / Speed / Timer
│       └── toast.h / .cpp                  # transient message
├── server/absorb-streamd/
│   ├── absorb_streamd.py                   # HTTP service
│   ├── transcode.py                        # ffmpeg invocation
│   └── test_absorb_streamd.py              # host tests
├── tests/                                  # host unit tests (no device)
└── assets/images/, assets/fonts/
```

**Boundary rule:** `platform/` knows nothing about `data/`; `data/` knows nothing about LVGL. Screens and widgets depend on `data/` and `theme/`, never on `platform/` internals. This keeps the desktop simulator and the device build on identical code paths.

---

## Phase P0 — Platform foundation

Goal: a window that draws, reads keys, and plays audio, with the ABS connection proven. Ends with a real MP3 playing through the ES8389 on the device.

### Task 1: Project skeleton from the Template

**Files:**
- Create: `~/Work/projects/absorb-zero/` (git init, copy Template files)
- Modify: `CMakeLists.txt`, `app-builder.json`

**Interfaces:**
- Consumes: nothing
- Produces: a buildable project with presets `cp0-cross` and `linux-x86-64`; `app-builder.json` with `package_name: "absorb-zero"`, `version: "0.1.0"`, `app_name: "Absorb Zero"`.

- [ ] **Step 1: Copy the Template and initialise git**

```bash
cp -r ~/Work/projects/cardputerzero-template/{CMakeLists.txt,CMakePresets.json,cmake,config,src,assets,vcpkg.json,vcpkg-configuration.json} ~/Work/projects/absorb-zero/
cd ~/Work/projects/absorb-zero
git init -q && git add -A
```

- [ ] **Step 2: Rename the project and set the manifest**

In `CMakeLists.txt`, change `project(template_app ...)` to `project(absorb_zero VERSION 0.1.0 ...)`.

In `app-builder.json`, set `package_name` to `absorb-zero`, `version` to `0.1.0`, `app_name` to `Absorb Zero`, and replace every `TODO` in the `store` block with real values (the store validator rejects unedited template metadata).

- [ ] **Step 3: Verify the desktop simulator builds**

Run: `cmake --preset linux-x86-64 && cmake --build build/linux-x86-64 --config Release -j$(nproc)`
Expected: exit 0, an executable in `build/linux-x86-64/`.

- [ ] **Step 4: Verify the cross build configures**

Run: `cmake --preset cp0-cross`
Expected: exit 0. The preset downloads the CM0 SDK sysroot into `.cache/sdk_bsp-src` on first run — this takes several minutes and ~800 MB. It is a one-time cost.

- [ ] **Step 5: Commit**

```bash
git add -A && git commit -m "chore: scaffold Absorb Zero from the CardputerZero Template"
```

---

### Task 2: Framebuffer output

**Files:**
- Create: `src/platform/fbdev.h`, `src/platform/fbdev.cpp`
- Modify: `CMakeLists.txt`
- Test: `tests/test_fbdev_geometry.cpp`

**Interfaces:**
- Consumes: nothing
- Produces:
  ```cpp
  namespace az::platform {
  struct FramebufferInfo { int width; int height; int bpp; uint32_t r_off, g_off, b_off; };
  class Fbdev {
   public:
    bool open(const char* path, std::string* error);
    void close();
    const FramebufferInfo& info() const;
    bool write_frame(const uint16_t* rgb565, size_t pixel_count);  // pwrite 108800 @ 0
    bool set_backlight(int percent);                              // 0..100
   private:
    int fd_ = -1;
    FramebufferInfo info_{};
    std::vector<uint8_t> staging_;   // 108800 bytes, one frame
  };
  }
  ```

- [ ] **Step 1: Write the failing test**

`tests/test_fbdev_geometry.cpp` — a host test that does not touch hardware:

```cpp
#include "platform/fbdev.h"
#include <cassert>
int main() {
  // The device panel is exactly 320x170 at 16 bpp.
  assert(az::platform::kPanelWidth == 320);
  assert(az::platform::kPanelHeight == 170);
  assert(az::platform::kFrameBytes == 108800);
  // RGB565 offsets are asserted at open time, but the expected values are constants.
  assert(az::platform::kExpectedROffset == 11);
  assert(az::platform::kExpectedGO == 5);
  assert(az::platform::kExpectedBOffset == 0);
  return 0;
}
```

- [ ] **Step 2: Run the test to verify it fails**

Run: `g++ -std=c++17 -Isrc tests/test_fbdev_geometry.cpp -o /tmp/t_fb && /tmp/t_fb`
Expected: compile error — `az::platform::kPanelWidth` is not declared.

- [ ] **Step 3: Write the implementation**

`src/platform/fbdev.h` — declare the constants `kPanelWidth = 320`, `kPanelHeight = 170`, `kFrameBytes = 108800`, `kExpectedROffset = 11`, `kExpectedGO = 5`, `kExpectedBOffset = 0`, and the `Fbdev` class above.

`src/platform/fbdev.cpp` — implement `open()`:

```cpp
bool Fbdev::open(const char* path, std::string* error) {
  fd_ = ::open(path, O_RDWR);
  if (fd_ < 0) { if (error) *error = std::string("open ") + path + ": " + std::strerror(errno); return false; }
  struct fb_var_screeninfo var{};
  struct fb_fix_screeninfo fix{};
  if (::ioctl(fd_, FBIOGET_VSCREENINFO, &var) != 0 ||
      ::ioctl(fd_, FBIOGET_FSCREENINFO, &fix) != 0) {
    if (error) *error = "ioctl fbdev failed"; close(); return false;
  }
  info_ = { var.xres, var.yres, var.bits_per_pixel,
             var.red.offset, var.green.offset, var.blue.offset };
  if (info_.bpp != 16 || info_.r_off != 11 || info_.g_off != 5 || info_.b_off != 0) {
    if (error) *error = "unexpected fb layout: bpp=" + std::to_string(info_.bpp) +
        " offsets=" + std::to_string(info_.r_off) + "/" + std::to_string(info_.g_off) +
        "/" + std::to_string(info_.b_off);
    close(); return false;
  }
  staging_.assign(kFrameBytes, 0);
  return true;
}
```

`write_frame()` copies the pixels into `staging_` and issues **one** `pwrite`:

```cpp
bool Fbdev::write_frame(const uint16_t* rgb565, size_t pixel_count) {
  if (fd_ < 0 || pixel_count * 2 > staging_.size()) return false;
  std::memcpy(staging_.data(), rgb565, pixel_count * 2);
  ssize_t n = ::pwrite(fd_, staging_.data(), staging_.size(), 0);
  return n == static_cast<ssize_t>(staging_.size());
}
```

`set_backlight()` writes to `/sys/class/backlight/backlight/brightness` after reading `max_brightness` to scale.

- [ ] **Step 4: Run the test to verify it passes**

Run: `g++ -std=c++17 -Isrc tests/test_fbdev_geometry.cpp -o /tmp/t_fb && /tmp/t_fb`
Expected: exit 0, no output.

- [ ] **Step 5: Add to the build and commit**

Add `src/platform/fbdev.cpp` to the app target in `CMakeLists.txt`.

```bash
git add -A && git commit -m "feat(platform): fbdev framebuffer output with pwrite and layout assertions"
```

---

### Task 3: Keypad input with the resolved Fn layer

**Files:**
- Create: `src/platform/keypad.h`, `src/platform/keypad.cpp`
- Test: `tests/test_keypad_mapping.cpp`

**Interfaces:**
- Consumes: nothing
- Produces:
  ```cpp
  namespace az::platform {
  enum class Action {
    None, Up, Down, Left, Right, Enter, Back, Space, PageUp, PageDown,
    Tab, Home, PlayPause, PrevTrack, NextTrack, Mute, VolumeUp, VolumeDown,
    Char,       // a literal character arrived
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
  };
  struct KeyEvent {
    Action action = Action::None;
    char ch = '\0';
    bool pressed = false;
    bool repeat = false;
  };
  // Maps a Linux keycode to an Action. Pure function - unit tested.
  Action map_keycode(uint16_t code, char* out_char);
  class Keypad {
   public:
    bool open(const char* path, std::string* error);
    void close();
    bool poll(KeyEvent* out);   // reads available events, returns true if one was produced
  };
  }
  ```

- [ ] **Step 1: Write the failing test**

`tests/test_keypad_mapping.cpp`:

```cpp
#include "platform/keypad.h"
#include <cassert>
#include <linux/input-event-codes.h>
int main() {
  char c;
  // Direct arrow keys (F/X/Z/C mapped by the driver, and the Fn layer's
  // KEY_UP..KEY_RIGHT arrive as the same codes).
  assert(az::platform::map_keycode(KEY_UP, &c) == az::platform::Action::Up);
  assert(az::platform::map_keycode(KEY_DOWN, &c) == az::platform::Action::Down);
  assert(az::platform::map_keycode(KEY_LEFT, &c) == az::platform::Action::Left);
  assert(az::platform::map_keycode(KEY_RIGHT, &c) == az::platform::Action::Right);
  // Fn-resolved codes - there is no KEY_FN at all.
  assert(az::platform::map_keycode(KEY_F1, &c) == az::platform::Action::F1);
  assert(az::platform::map_keycode(KEY_F12, &c) == az::platform::Action::F12);
  assert(az::platform::map_keycode(KEY_PLAYPAUSE, &c) == az::platform::Action::PlayPause);
  assert(az::platform::map_keycode(KEY_NEXTSONG, &c) == az::platform::Action::NextTrack);
  assert(az::platform::map_keycode(KEY_PREVIOUSSONG, &c) == az::platform::Action::PrevTrack);
  assert(az::platform::map_keycode(KEY_MUTE, &c) == az::platform::Action::Mute);
  assert(az::platform::map_keycode(KEY_VOLUMEUP, &c) == az::platform::Action::VolumeUp);
  assert(az::platform::map_keycode(KEY_VOLUMEDOWN, &c) == az::platform::Action::VolumeDown);
  // Basics
  assert(az::platform::map_keycode(KEY_ENTER, &c) == az::platform::Action::Enter);
  assert(az::platform::map_keycode(KEY_ESC, &c) == az::platform::Action::Back);
  assert(az::platform::map_keycode(KEY_SPACE, &c) == az::platform::Action::Space);
  assert(az::platform::map_keycode(KEY_TAB, &c) == az::platform::Action::Tab);
  // Letters arrive as characters.
  assert(az::platform::map_keycode(KEY_A, &c) == az::platform::Action::Char);
  assert(c == 'a');
  return 0;
}
```

- [ ] **Step 2: Run the test to verify it fails**

Run: `g++ -std=c++17 -Isrc tests/test_keypad_mapping.cpp -o /tmp/t_kp && /tmp/t_kp`
Expected: compile error — `map_keycode` is not declared.

- [ ] **Step 3: Write the implementation**

`src/platform/keypad.cpp` — `map_keycode()` is a pure switch:

```cpp
Action map_keycode(uint16_t code, char* out_char) {
  if (out_char) *out_char = '\0';
  switch (code) {
    case KEY_UP:    return Action::Up;
    case KEY_DOWN:  return Action::Down;
    case KEY_LEFT:  return Action::Left;
    case KEY_RIGHT: return Action::Right;
    case KEY_ENTER: case KEY_KPENTER: return Action::Enter;
    case KEY_ESC:   return Action::Back;
    case KEY_SPACE: return Action::Space;
    case KEY_TAB:   return Action::Tab;
    case KEY_HOME:  return Action::Home;
    case KEY_PAGEUP: return Action::PageUp;
    case KEY_PAGEDOWN: return Action::PageDown;
    case KEY_PLAYPAUSE: return Action::PlayPause;
    case KEY_NEXTSONG: return Action::NextTrack;
    case KEY_PREVIOUSSONG: return Action::PrevTrack;
    case KEY_MUTE: return Action::Mute;
    case KEY_VOLUMEUP: return Action::VolumeUp;
    case KEY_VOLUMEDOWN: return Action::VolumeDown;
    case KEY_F1: case KEY_F2: case KEY_F3: case KEY_F4: case KEY_F5:
    case KEY_F6: case KEY_F7: case KEY_F8: case KEY_F9: case KEY_F10:
    case KEY_F11: case KEY_F12: return static_cast<Action>(Action::F1 + (code - KEY_F1));
    default: break;
  }
  if (code >= KEY_A && code <= KEY_Z) {
    if (out_char) *out_char = static_cast<char>('a' + (code - KEY_A));
    return Action::Char;
  }
  if (code >= KEY_1 && code <= KEY_9) {
    if (out_char) *out_char = static_cast<char>('1' + (code - KEY_1));
    return Action::Char;
  }
  if (code >= KEY_0 && code <= KEY_9) { /* digits handled above */ }
  if (code == KEY_SPACE) return Action::Space;
  return Action::None;
}
```

`Keypad::open()` opens the evdev node read-only and **does not grab** it (the launcher shares the node). `poll()` reads `struct input_event` records with `read()`, mapping `EV_KEY` events; `value == 1` is press, `value == 0` is release, `value == 2` is repeat and sets `repeat = true`.

**The F/X/Z/C direct-arrow rule (G6)** is applied at the *application* layer, not here: `map_keycode` reports `KEY_F`/`KEY_X`/`KEY_Z`/`KEY_C` as `Action::Char`, and the app's key router rewrites them to Up/Down/Left/Right when no text field has focus. This keeps the mapping layer honest and testable.

- [ ] **Step 4: Run the test to verify it passes**

Run: `g++ -std=c++17 -Isrc tests/test_keypad_mapping.cpp -o /tmp/t_kp && /tmp/t_kp`
Expected: exit 0, no output.

- [ ] **Step 5: Commit**

```bash
git add -A && git commit -m "feat(platform): evdev keypad with resolved Fn-layer key mapping"
```

---

### Task 4: `absorb-streamd` — the server-side transcode service

**Files:**
- Create: `server/absorb-streamd/absorb_streamd.py`, `server/absorb-streamd/transcode.py`
- Test: `server/absorb-streamd/test_absorb_streamd.py`

**Interfaces:**
- Consumes: nothing
- Produces (HTTP contract the device relies on):
  ```
  GET /items/<id>/stream?offset=<sec>&token=<t>   -> 200 audio/mpeg (chunked)
  GET /items/<id>/cover?w=<px>&token=<t>         -> 200 image/jpeg
  GET /items/<id>/meta?token=<t>                 -> 200 application/json
  GET /health?token=<t>                          -> 200 {"ok":true}
  ```

- [ ] **Step 1: Write the failing test**

`server/absorb-streamd/test_absorb_streamd.py`:

```python
import json, os, subprocess, sys, tempfile, unittest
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

if __name__ == "__main__":
    unittest.main()
```

- [ ] **Step 2: Run the test to verify it fails**

Run: `python3 -m unittest discover -s server/absorb-streamd -v`
Expected: `ModuleNotFoundError: No module named 'absorb_streamd'`.

- [ ] **Step 3: Write the implementation**

`server/absorb-streamd/absorb_streamd.py` — a stdlib `ThreadingHTTPServer`:

```python
ABS_BASE = os.environ.get("ABS_BASE", "http://127.0.0.1:13378").rstrip("/")
BIND = os.environ.get("STREAMD_BIND", "192.168.4.219")
PORT = int(os.environ.get("STREAMD_PORT", "13380"))
MAX_CONCURRENT = int(os.environ.get("STREAMD_MAX_CONCURRENT", "2"))

def token_is_valid(token: str) -> bool:
    if not token:
        return False
    req = urllib.request.Request(ABS_BASE + "/api/me", headers={"Authorization": "Bearer " + token})
    try:
        with urllib.request.urlopen(req, timeout=5) as resp:
            return resp.status == 200
    except Exception:
        return False

def build_transcode_command(path: str, offset_seconds: int) -> list[str]:
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error"]
    if offset_seconds > 0:
        cmd += ["-ss", str(offset_seconds)]
    cmd += ["-i", path, "-vn", "-c:a", "libmp3lame", "-b:a", "48k",
            "-ac", "1", "-ar", "24000", "-f", "mp3", "pipe:1"]
    return cmd

def build_cover_command(path: str, width: int) -> list[str]:
    return ["ffmpeg", "-hide_banner", "-loglevel", "error", "-i", path,
            "-vf", f"scale={width}:-1", "-f", "mjpeg", "pipe:1"]
```

The handler resolves an item through the ABS API (`GET /api/items/<id>`), reads its `media.audioFiles[0].metadata.path` and `media.duration`, then:

* `/stream` — spawns ffmpeg with `stdout=PIPE` and streams chunks to the client with `Transfer-Encoding: chunked`. A client disconnect kills the ffmpeg process.
* `/cover` — runs the cover command and returns the bytes as `image/jpeg`.
* `/meta` — returns `{"duration":…, "chapters":[…], "title":…, "authors":[…]}` derived from the ABS item plus the chapters ABS already stores (verified present: `POST /api/items/:id/play` returns 26 chapters for a sampled title).

Token validation happens **before** any file is touched, and the filesystem path from the ABS API is never echoed to the client.

- [ ] **Step 4: Run the test to verify it passes**

Run: `python3 -m unittest discover -s server/absorb-streamd -v`
Expected: 5 tests, all OK.

- [ ] **Step 5: Verify against the live server**

Run:
```bash
T=$(sudo -n python3 -c "import sqlite3;c=sqlite3.connect('file:/var/lib/audiobookshelf/config/absdatabase.sqlite?mode=ro',uri=True);print(list(c.execute(\"select token from users where type='root'\"))[0][0])")
python3 server/absorb-streamd/absorb_streamd.py &
sleep 2
curl -s -o /tmp/s.mp3 -w "stream=%{http_code} bytes=%{size_download}\n" \
  "http://192.168.4.219:13380/items/9aae9524-4ed4-4c97-903d-878befe23383/stream?offset=7200&token=$T"
curl -s -o /tmp/s.jpg -w "cover=%{http_code} type=%{content_type}\n" \
  "http://192.168.4.219:13380/items/9aae9524-4ed4-4c97-903d-878befe23383/cover?w=320&token=$T"
file /tmp/s.mp3 /tmp/s.jpg
```
Expected: `stream=200` with a non-trivial byte count, `cover=200 image/jpeg`, `s.mp3` identified as `Audio: MPEG ADTS, layer III`, `s.jpg` as `JPEG image data`.

- [ ] **Step 6: Open the LAN port**

Run: `sudo -n ufw allow from 192.168.4.0/22 to any port 13380 proto tcp comment "Absorb Zero streamd"`
Expected: `Rule added`.

- [ ] **Step 7: Commit**

```bash
git add -A && git commit -m "feat(server): absorb-streamd transcode and cover proxy"
```

---

### Task 5: HTTP client and JSON parser

**Files:**
- Create: `src/data/http.h`, `src/data/http.cpp`, `src/data/json.h`, `src/data/json.cpp`
- Test: `tests/test_json.cpp`, `tests/test_http_parsing.cpp`

**Interfaces:**
- Consumes: nothing
- Produces:
  ```cpp
  namespace az::data {
  struct HttpResponse { int status = 0; std::map<std::string,std::string> headers; std::string body; std::string error; };
  class Http {
   public:
    HttpResponse get(const std::string& url, const std::string& bearer = "");
    // Streaming variant: the callback receives body chunks as they arrive.
    bool get_streaming(const std::string& url, const std::string& bearer,
                       const std::function<bool(const char*, size_t)>& on_chunk,
                       int* status, std::string* error);
    static std::string url_encode(const std::string& s);
  };

  // A small DOM JSON parser. Absorb's ABS responses are shallow enough that
  // a full DOM is affordable; values are copied into std::string.
  class JsonValue {
   public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type() const;
    bool is_object() const; bool is_array() const;
    const JsonValue* member(const std::string& key) const;   // nullptr if absent
    size_t size() const;
    const JsonValue& at(size_t i) const;
    std::string as_string(const std::string& def = "") const;
    double as_double(double def = 0.0) const;
    bool as_bool(bool def = false) const;
  };
  bool json_parse(const std::string& text, JsonValue* out, std::string* error);
  }
  ```

- [ ] **Step 1: Write the failing tests**

`tests/test_json.cpp`:

```cpp
#include "data/json.h"
#include <cassert>
int main() {
  using az::data::JsonValue;
  JsonValue v; std::string err;
  const char* doc = R"({"libraries":[{"id":"abc","name":"Audiobooks","mediaType":"book"}],
                        "total":2,"ok":true,"ratio":0.47,"nothing":null})";
  assert(az::data::json_parse(doc, &v, &err));
  assert(v.is_object());
  assert(v.member("total")->as_double() == 2.0);
  assert(v.member("ok")->as_bool() == true);
  assert(v.member("nothing")->type() == JsonValue::Type::Null);
  const JsonValue* libs = v.member("libraries");
  assert(libs && libs->is_array() && libs->size() == 1);
  assert(libs->at(0).member("name")->as_string() == "Audiobooks");
  assert(v.member("missing") == nullptr);
  // Malformed input must fail cleanly.
  JsonValue bad;
  assert(!az::data::json_parse("{\"a\":", &bad, &err));
  assert(!err.empty());
  // Escapes
  JsonValue e;
  assert(az::data::json_parse("{\"s\":\"a\\\"b\\n\\u00e9\"}", &e, &err));
  assert(e.member("s")->as_string() == "a\"b\né");
  return 0;
}
```

`tests/test_http_parsing.cpp` — assert that the header parser handles the real ABS response shape:

```cpp
#include "data/http.h"
#include <cassert>
int main() {
  using az::data::Http;
  // Real headers observed from ABS 2.37.1.
  assert(Http::parse_status_line("HTTP/1.1 200 OK") == 200);
  assert(Http::parse_status_line("HTTP/1.1 206 Partial Content") == 206);
  assert(Http::parse_status_line("HTTP/1.1 401 Unauthorized") == 401);
  assert(Http::parse_content_length("Content-Length: 864664702\r\n") == 864664702u);
  assert(Http::parse_content_length("content-length:   42\r\n") == 42u);
  assert(Http::is_chunked("Transfer-Encoding: chunked\r\n"));
  assert(Http::url_encode("a b&c=d") == "a%20b%26c%3Dd");
  assert(Http::url_encode("Sebastian Mallaby - The Infinity Machine.m4b")
         == "Sebastian%20Mallaby%20-%20The%20Infinity%20Machine.m4b");
  return 0;
}
```

- [ ] **Step 2: Run the tests to verify they fail**

Run: `g++ -std=c++17 -Isrc tests/test_json.cpp src/data/json.cpp -o /tmp/t_json && /tmp/t_json`
Expected: compile error — `json_parse` is not declared.

- [ ] **Step 3: Write the implementation**

`src/data/json.cpp` — a recursive-descent parser over a `std::string`, with a depth cap of 64 to bound stack use on hostile input. Strings handle `\"`, `\\`, `\/`, `\b`, `\f`, `\n`, `\r`, `\t`, and `\uXXXX` (encoded as UTF-8, with surrogate pairs handled).

`src/data/http.cpp` — `Http::get()` opens a socket to the host, sends:

```
GET <path> HTTP/1.1\r\n
Host: <host>\r\n
Authorization: Bearer <token>\r\n   (only when non-empty)
Connection: close\r\n
Accept: */*\r\n
\r\n
```

then reads the status line, headers, and body. `get_streaming()` instead hands body bytes to the callback as they arrive and handles **both** `Content-Length` and `Transfer-Encoding: chunked` (ABS uses chunked on some responses; the sampled `/api/libraries` response used `Content-Length`).

- [ ] **Step 4: Run the tests to verify they pass**

Run:
```bash
g++ -std=c++17 -Isrc tests/test_json.cpp src/data/json.cpp -o /tmp/t_json && /tmp/t_json
g++ -std=c++17 -Isrc tests/test_http_parsing.cpp src/data/http.cpp -o /tmp/t_http && /tmp/t_http
```
Expected: both exit 0, no output.

- [ ] **Step 5: Verify against the live ABS server**

Run:
```bash
cat > /tmp/t_live.cpp <<'EOF'
#include "data/http.h"
#include "data/json.h"
#include <cstdio>
int main() {
  az::data::Http http; az::data::JsonValue v; std::string err;
  auto r = http.get("http://192.168.4.219:13378/api/libraries");
  printf("status=%d err=%s\n", r.status, r.error.c_str());
  if (az::data::json_parse(r.body, &v, &err)) {
    const auto* libs = v.member("libraries");
    printf("libraries=%zu\n", libs ? libs->size() : 0);
    if (libs && libs->size()) printf("first=%s\n", libs->at(0).member("name")->as_string().c_str());
  } else printf("parse error: %s\n", err.c_str());
  return 0;
}
EOF
g++ -std=c++17 -Isrc /tmp/t_live.cpp src/data/http.cpp src/data/json.cpp -o /tmp/t_live && /tmp/t_live
```
Expected: `status=200`, `libraries=2`, `first=Audiobooks`.

- [ ] **Step 6: Commit**

```bash
git add -A && git commit -m "feat(data): HTTP/1.1 client and streaming JSON parser"
```

---

### Task 6: ALSA sink and MP3 decode

**Files:**
- Create: `src/audio/mp3_decoder.h`, `src/audio/mp3_decoder.cpp`, `src/audio/third_party/minimp3.h`
- Create: `src/platform/alsa_sink.h`, `src/platform/alsa_sink.cpp`
- Test: `tests/test_mp3_decoder.cpp`

**Interfaces:**
- Consumes: nothing
- Produces:
  ```cpp
  namespace az::audio {
  class Mp3Decoder {
   public:
    // Decodes one MP3 frame. Returns samples written into out, or 0 if the
    // frame was not decodable. out must hold at least 1152 * 2 samples.
    size_t decode_frame(const uint8_t* data, size_t len, int16_t* out, size_t out_capacity);
    int channels() const; int sample_rate() const;
  };

  namespace az::platform {
  class AlsaSink {
   public:
    bool open(const char* device, std::string* error);
    void close();
    int actual_sched_priority() const;      // the RT priority actually granted
    bool write_frames(const int16_t* interleaved_stereo, size_t frame_count);
    uint64_t frames_written() const;        // the master clock
   private:
    int pcm_ = -1; int rtprio_ = 0; uint64_t frames_ = 0;
  };
  }
  ```

- [ ] **Step 1: Vendor minimp3**

Run:
```bash
mkdir -p src/audio/third_party
curl -sL -o src/audio/third_party/minimp3.h https://raw.githubusercontent.com/lieff/minimp3/master/minimp3.h
grep -m1 "MINIMP3_VERSION" src/audio/third_party/minimp3.h
```
Expected: a version string. Record it in `src/audio/third_party/README.md` with the upstream URL and SHA-256 of the file.

- [ ] **Step 2: Write the failing test**

`tests/test_mp3_decoder.cpp` — decode a real MP3 produced by the server-side transcode:

```cpp
#include "audio/mp3_decoder.h"
#include <cassert>
#include <cstdio>
#include <vector>
int main() {
  // /tmp/probe.mp3 is produced by the Task 4 verification step.
  FILE* f = std::fopen("/tmp/probe.mp3", "rb");
  if (!f) { std::printf("SKIP: no fixture\n"); return 0; }
  std::vector<uint8_t> buf(65536);
  size_t n = std::fread(buf.data(), 1, buf.size(), f);
  std::fclose(f);
  az::audio::Mp3Decoder dec;
  std::vector<int16_t> pcm(1152 * 2 * 8);
  size_t samples = dec.decode_frame(buf.data(), n, pcm.data(), pcm.size());
  assert(samples > 0);
  assert(dec.channels() == 1);
  assert(dec.sample_rate() == 24000);
  return 0;
}
```

- [ ] **Step 3: Run the test to verify it fails**

Run: `g++ -std=c++17 -Isrc tests/test_mp3_decoder.cpp src/audio/mp3_decoder.cpp -o /tmp/t_mp3 && /tmp/t_mp3`
Expected: compile error — `Mp3Decoder` is not declared.

- [ ] **Step 4: Write the implementation**

`src/audio/mp3_decoder.cpp` wraps `minimp3`'s `mp3dec_decode_frame`:

```cpp
size_t Mp3Decoder::decode_frame(const uint8_t* data, size_t len, int16_t* out, size_t cap) {
  mp3d_sample_t* pcm = reinterpret_cast<mp3d_sample_t*>(out);
  size_t samples = mp3dec_decode_frame(&dec_, data, len, pcm, cap, nullptr);
  if (samples == 0) return 0;
  channels_ = mp3dec_get_channels(&dec_);
  rate_ = mp3dec_get_sample_rate(&dec_);
  return samples;
}
```

`src/platform/alsa_sink.cpp` opens the device with `snd_pcm_open(&pcm_, device, SND_PCM_STREAM_PLAYBACK, 0)`, sets `SND_PCM_FORMAT_S16_LE`, `SND_PCM_RATE 48000`, `SND_PCM_CHANNELS 2`, and requests real-time scheduling:

```cpp
struct sched_param sp; sp.sched_priority = std::min(80, rlimit_rtprio());
if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0) rtprio_ = sp.sched_priority;
```

`actual_sched_priority()` reports what was granted, so the app can log it (G9).

- [ ] **Step 5: Run the test to verify it passes**

Run: `g++ -std=c++17 -Isrc tests/test_mp3_decoder.cpp src/audio/mp3_decoder.cpp -o /tmp/t_mp3 && /tmp/t_mp3`
Expected: exit 0 with no output (or `SKIP: no fixture` if the fixture is absent).

- [ ] **Step 6: Commit**

```bash
git add -A && git commit -m "feat(audio): minimp3 decoder and ALSA PCM sink with RT scheduling"
```

---

### Task 7: ABS client and the player clock

**Files:**
- Create: `src/data/models.h`, `src/data/abs_client.h`, `src/data/abs_client.cpp`
- Create: `src/audio/player.h`, `src/audio/player.cpp`
- Test: `tests/test_abs_client_live.cpp` (a script, not a unit test)

**Interfaces:**
- Consumes: `az::data::Http`, `az::data::JsonValue` (Task 5)
- Produces:
  ```cpp
  namespace az::data {
  struct Chapter { double start = 0; double end = 0; std::string title; };
  struct Book {
    std::string id, title, subtitle, author, series, description;
    std::string cover_url, library_id;
    double duration = 0;
    int year = 0;
    std::string language, publisher;
    std::vector<Chapter> chapters;
    float progress = 0;         // 0..1
    double progress_seconds = 0;
    bool finished = false;
    bool downloaded = false;
  };
  struct Library { std::string id, name, media_type; };

  class AbsClient {
   public:
    bool set_server(const std::string& base_url, const std::string& token);
    bool ping(std::string* error);
    bool list_libraries(std::vector<Library>* out, std::string* error);
    bool list_books(const std::string& library_id, std::vector<Book>* out, std::string* error);
    bool get_book(const std::string& item_id, Book* out, std::string* error);
    bool get_progress(std::vector<Book>* out, std::string* error);
    bool set_progress(const Book& book, double seconds, bool finished, std::string* error);
    bool get_bookmarks(const std::string& item_id, std::string* json_out, std::string* error);
    std::string cover_url(const std::string& item_id, int width) const;
  };
  }

  namespace az::audio {
  class Player {
   public:
    using ProgressFn = std::function<void(double seconds, double duration)>;
    bool open_stream(const std::string& url, const std::string& token);
    void start(); void pause(); void stop();
    void seek(double seconds);
    double position() const;      // derived from ALSA frames written, never wall time
    double duration() const;
    bool is_playing() const;
    void set_progress_callback(ProgressFn fn);
    bool is_buffering() const;
   private:
    az::platform::AlsaSink sink_;
    az::audio::Mp3Decoder decoder_;
    std::thread worker_;
  };
  }
  ```

- [ ] **Step 1: Write the live contract script**

`tests/test_abs_client_live.cpp`:

```cpp
#include "data/abs_client.h"
#include "data/http.h"
#include <cstdio>
int main() {
  const char* token = std::getenv("ABS_TOKEN");
  if (!token) { std::printf("SKIP: ABS_TOKEN unset\n"); return 0; }
  az::data::AbsClient c;
  if (!c.set_server("http://192.168.4.219:13378", token)) { std::printf("FAIL: set_server\n"); return 1; }
  std::string err;
  if (!c.ping(&err)) { std::printf("FAIL ping: %s\n", err.c_str()); return 1; }
  std::vector<az::data::Library> libs;
  if (!c.list_libraries(&libs, &err)) { std::printf("FAIL libs: %s\n", err.c_str()); return 1; }
  std::printf("libraries=%zu\n", libs.size());
  std::vector<az::data::Book> books;
  if (!c.list_books(libs[0].id, &books, &err)) { std::printf("FAIL books: %s\n", err.c_str()); return 1; }
  std::printf("books=%zu first=%s dur=%.0f\n", books.size(), books[0].title.c_str(), books[0].duration);
  if (books.empty()) { std::printf("FAIL no books\n"); return 1; }
  az::data::Book b;
  if (!c.get_book(books[0].id, &b, &err)) { std::printf("FAIL book: %s\n", err.c_str()); return 1; }
  std::printf("chapters=%zu author=%s\n", b.chapters.size(), b.author.c_str());
  return 0;
}
```

- [ ] **Step 2: Run it against the live server to verify it fails**

Run:
```bash
export ABS_TOKEN=$(sudo -n python3 -c "import sqlite3;c=sqlite3.connect('file:/var/lib/audiobookshelf/config/absdatabase.sqlite?mode=ro',uri=True);print(list(c.execute(\"select token from users where type='root'\"))[0][0])")
g++ -std=c++17 -Isrc tests/test_abs_client_live.cpp src/data/abs_client.cpp src/data/http.cpp src/data/json.cpp -o /tmp/t_abs && /tmp/t_abs
```
Expected: compile error — `AbsClient` is not declared.

- [ ] **Step 3: Write the implementation**

`src/data/abs_client.cpp` calls the endpoints verified against ABS 2.37.1:

| Method | Endpoint | Verified |
|---|---|---|
| `ping` | `GET /api/me` | 401 without a token, 200 with |
| `list_libraries` | `GET /api/libraries` | 200, returns `{"libraries":[…]}` |
| `list_books` | `GET /api/libraries/{id}/items?limit=…` | 200 |
| `get_book` | `GET /api/items/{id}` + `POST /api/items/{id}/play` for chapters | 200; the play call returned 26 chapters for the sampled title |
| `get_progress` | `GET /api/me/progress` | 200, compact `mediaProgress` array |
| `set_progress` | `PATCH /api/me/progress/{libraryItemId}` | body `{currentTime, duration, progress, isFinished}` |
| `get_bookmarks` | `GET /api/me/bookmarks/{itemId}` | 200 |

`cover_url()` builds `http://<host>:<port>/api/items/{id}/cover?width={w}` — but the device must call `absorb-streamd` for covers (ABS serves WebP), so the client asks the streamd base URL instead.

`src/audio/player.cpp` — the worker thread:

1. Opens the HTTP stream with `get_streaming()`.
2. Feeds bytes into a small ring buffer of MP3 frames.
3. Decodes each frame, converts mono 24 kHz → stereo 48 kHz by duplicating the sample, and writes to the ALSA sink.
4. `position()` is `sink_.frames_written() / 48000.0` — the master clock (G-clause in the spec §3.3).
5. Every 30 s of played time, and on pause/stop, calls the `ProgressFn` with the ABS client.

- [ ] **Step 4: Run the live script to verify it passes**

Run: the same command as Step 2.
Expected: `libraries=2`, `books=90 first=… dur=…`, `chapters=… author=…`, exit 0.

- [ ] **Step 5: Commit**

```bash
git add -A && git commit -m "feat(data): ABS client and player with ALSA-clock master timing"
```

---

### Task 8: P0 device smoke — draw, read keys, play audio

**Files:**
- Modify: `src/main.cpp`, `src/app/app.h`, `src/app/app.cpp`
- Create: `src/app/smoke_screen.h`, `src/app/smoke_screen.cpp`

**Interfaces:**
- Consumes: `Fbdev`, `Keypad`, `AlsaSink`, `Http`, `AbsClient`, `Player`
- Produces: a device build that shows a diagnostic screen and plays a book.

- [ ] **Step 1: Write the smoke screen**

`src/app/smoke_screen.cpp` draws, using LVGL:

* a header line with the server URL,
* the ABS library and book counts,
* the ALSA device name and the **actual** RT priority granted,
* the current playback position and duration,
* the last key received (proves the keypad works),
* the last HTTP status.

Keys are handled through `Az::platform::Keypad` polled from an LVGL timer, and the F/X/Z/C → arrow rewrite (G6) is applied here.

- [ ] **Step 2: Build the desktop simulator and verify**

Run: `cmake --build build/linux-x86-64 --config Release -j$(nproc)`
Expected: exit 0. Run it and confirm the window renders the diagnostic fields (the simulator uses a virtual keypad; the desktop build has `desktop_virtual_keypad.cpp`).

- [ ] **Step 3: Build the device image**

Run: `cmake --preset cp0-cross && cmake --build build/cp0-cross --config Release -j$(nproc)`
Expected: exit 0, producing an ARM64 binary.

- [ ] **Step 4: Install and run on the device**

The device (`fogo@192.168.4.11`) must be powered on and reachable. Run:

```bash
scp build/cp0-cross/absorb_zero pi@192.168.4.11:/tmp/absorb_zero
ssh pi@192.168.4.11 '/usr/bin/timeout 20 /tmp/absorb_zero 2>&1 | head -40'
```
Expected: the log shows the framebuffer opened at 320x170x16, the keypad opened at the by-path node, ALSA opened on `plughw:CARD=ES8389Audio,DEV=0`, the RT priority actually granted, ABS libraries=2, books=90, and **audio playing** (position advancing).

If ALSA reports the device busy, that is PipeWire holding the card — record it and stop PipeWire for the test (`systemctl --user stop pipewire` over SSH as `fogo`), then retry.

- [ ] **Step 5: Commit**

```bash
git add -A && git commit -m "feat(app): P0 smoke screen - draw, keypad, ABS, and audio playback"
```

---

## Phase P1 — Theme and shell

Goal: Absorb's visual identity, the 5-tab shell, and the key mapping router.

### Task 9: Material 3 tonal palette in C++

**Files:**
- Create: `src/theme/tonal_palette.h`, `src/theme/tonal_palette.cpp`, `src/theme/color_scheme.h`, `src/theme/color_scheme.cpp`
- Test: `tests/test_tonal_palette.cpp`

**Interfaces:**
- Consumes: nothing
- Produces:
  ```cpp
  namespace az::theme {
  struct Rgb { uint8_t r, g, b; };
  // Material 3 tonal palette: 13 tones per hue, tone 0 = black, 100 = white.
  class TonalPalette {
   public:
    explicit TonalPalette(Rgb seed);
    Rgb tone(int tone) const;          // tone 0..100
  };
  struct ColorScheme {
    Rgb primary, on_primary, primary_container, on_primary_container;
    Rgb surface, surface_container_high, surface_container_low;
    Rgb on_surface, on_surface_variant, outline;
    Rgb inverse_surface, on_inverse_surface, inverse_primary, error;
  };
  // vibrant variant, matching Absorb's DynamicSchemeVariant.vibrant
  ColorScheme scheme_from_seed(Rgb seed, bool dark);
  }
  ```

- [ ] **Step 1: Write the failing test**

`tests/test_tonal_palette.cpp`:

```cpp
#include "theme/tonal_palette.h"
#include <cassert>
#include <cmath>
int main() {
  using az::theme::Rgb;
  // Tone 0 is black and tone 100 is white for every seed.
  az::theme::TonalPalette p{Rgb{0x4D, 0xB6, 0xAC}};
  auto t0 = p.tone(0); auto t100 = p.tone(100);
  assert(t0.r < 8 && t0.g < 8 && t0.b < 8);
  assert(t100.r > 248 && t100.g > 248 && t100.b > 248);
  // The seed hue must survive into the mid tones (green seed -> green dominant).
  auto t40 = p.tone(40);
  assert(t40.g > t40.r && t40.g > t40.b);
  // A red seed must not produce a blue mid tone.
  az::theme::TonalPalette red{Rgb{0xCC, 0x44, 0x36}};
  auto rt = red.tone(40);
  assert(rt.r > rt.b);
  // The scheme must be complete and readable.
  auto s = az::theme::scheme_from_seed(Rgb{0x4D, 0xB6, 0xAC}, true);
  assert(s.primary.r + s.primary.g + s.primary.b > 60);
  assert(s.on_surface.r + s.on_surface.g + s.on_surface.b > 60);
  return 0;
}
```

- [ ] **Step 2: Run the test to verify it fails**

Run: `g++ -std=c++17 -Isrc tests/test_tonal_palette.cpp src/theme/tonal_palette.cpp src/theme/color_scheme.cpp -o /tmp/t_tp && /tmp/t_tp`
Expected: compile error — `TonalPalette` is not declared.

- [ ] **Step 3: Write the implementation**

`src/theme/tonal_palette.cpp` implements Material 3's HCT-style tonal mapping: convert the seed to HSL, fix the hue/chroma, and generate 13 tones (0, 4, 6, 10, 12, 17, 22, 24, 30, 40, 50, 60, 70, 80, 87, 90, 92, 94, 95, 96, 98, 99, 100) by interpolating lightness with the hue and chroma held.

`src/theme/color_scheme.cpp` derives the role set. **Critical Absorb behaviour:** Absorb overrides `primary` with the **raw seed**, not the tonal value:

```cpp
ColorScheme scheme_from_seed(Rgb seed, bool dark) {
  TonalPalette pal(seed);
  ColorScheme s{};
  s.primary = seed;                                  // Absorb's manualColorScheme override
  s.on_primary = (luminance(seed) < 0.5) ? Rgb{255,255,255} : Rgb{0,0,0};
  s.primary_container = pal.tone(30);
  s.on_primary_container = pal.tone(90);
  s.surface = dark ? Rgb{0x0E, 0x0E, 0x0E} : pal.tone(98);
  s.surface_container_high = dark ? Rgb{0x24, 0x24, 0x24} : pal.tone(94);
  s.surface_container_low  = dark ? Rgb{0x1A, 0x1A, 0x1A} : pal.tone(96);
  s.on_surface = dark ? Rgb{0xE6, 0xE6, 0xE6} : pal.tone(10);
  s.on_surface_variant = dark ? Rgb{0xC4, 0xC4, 0xC4} : pal.tone(30);
  s.outline = dark ? Rgb{0x94, 0x94, 0x94} : pal.tone(50);
  s.inverse_surface = dark ? pal.tone(90) : pal.tone(20);
  s.on_inverse_surface = dark ? pal.tone(20) : pal.tone(95);
  s.inverse_primary = pal.tone(80);
  s.error = Rgb{0xB3, 0x26, 0x1E};
  return s;
}
```

The `0x0E0E0E` dark scaffold matches Absorb's `darkTheme.scaffoldBackgroundColor` exactly.

- [ ] **Step 4: Run the test to verify it passes**

Run: `g++ -std=c++17 -Isrc tests/test_tonal_palette.cpp src/theme/tonal_palette.cpp src/theme/color_scheme.cpp -o /tmp/t_tp && /tmp/t_tp`
Expected: exit 0, no output.

- [ ] **Step 5: Commit**

```bash
git add -A && git commit -m "feat(theme): Material 3 tonal palette and Absorb colour scheme"
```

---

### Task 10: Cover accent extraction and the 11 presets

**Files:**
- Create: `src/theme/cover_accent.h`, `src/theme/cover_accent.cpp`, `src/theme/presets.h`, `src/theme/presets.cpp`
- Test: `tests/test_cover_accent.cpp`

**Interfaces:**
- Consumes: an RGB888 buffer
- Produces:
  ```cpp
  namespace az::theme {
  // Extracts the dominant usable hue from a downscaled RGB888 cover.
  // Matches Absorb's cover_accent.dart: near-black and near-white are
  // discarded, shades of one hue are counted together, weighted by
  // saturation and by how much of the cover they fill.
  bool extract_cover_accent(const uint8_t* rgb888, int width, int height, Rgb* out);
  const std::vector<ThemePreset>& presets();   // the 11 Absorb presets
  struct ThemePreset { const char* id; const char* name; Rgb color; };
  }
  ```

- [ ] **Step 1: Write the failing test**

`tests/test_cover_accent.cpp`:

```cpp
#include "theme/cover_accent.h"
#include <cassert>
#include <vector>
int main() {
  using az::theme::Rgb;
  // A solid green cover yields a green accent.
  std::vector<uint8_t> green(64 * 64 * 3);
  for (size_t i = 0; i < green.size(); i += 3) { green[i]=0x20; green[i+1]=0xC0; green[i+2]=0x40; }
  Rgb out;
  assert(az::theme::extract_cover_accent(green.data(), 64, 64, &out));
  assert(out.g > out.r && out.g > out.b);
  // A near-black cover yields no accent (Absorb falls back to the palette default).
  std::vector<uint8_t> black(64 * 64 * 3, 0x08);
  assert(!az::theme::extract_cover_accent(black.data(), 64, 64, &out));
  // The 11 Absorb presets exist with their exact colours.
  const auto& p = az::theme::presets();
  assert(p.size() == 11);
  assert(std::string(p[0].id) == "wavelength");
  assert(p[0].color.r == 0x4D && p[0].color.g == 0xB6 && p[0].color.b == 0xAC);
  assert(std::string(p[10].id) == "adsorb");
  assert(p[10].color.r == 0x3A && p[10].color.g == 0x3A && p[10].color.b == 0x3A);
  return 0;
}
```

- [ ] **Step 2: Run the test to verify it fails**

Run: `g++ -std=c++17 -Isrc tests/test_cover_accent.cpp src/theme/cover_accent.cpp src/theme/presets.cpp -o /tmp/t_ca && /tmp/t_ca`
Expected: compile error — `extract_cover_accent` is not declared.

- [ ] **Step 3: Write the implementation**

`src/theme/cover_accent.cpp` converts RGB to HSL, buckets by hue (12 buckets of 30°), discards pixels with lightness ≤ 0.05 or ≥ 0.95 (Absorb's `_notBlackOrWhite`), scores each bucket by `sum(saturation) × (pixels_in_bucket / total)`, and returns the most saturated representative of the winning bucket. Returns `false` when no bucket qualifies.

`src/theme/presets.cpp` holds the 11 presets verbatim from Absorb's `kThemePresets`.

- [ ] **Step 4: Run the test to verify it passes**

Run: `g++ -std=c++17 -Isrc tests/test_cover_accent.cpp src/theme/cover_accent.cpp src/theme/presets.cpp -o /tmp/t_ca && /tmp/t_ca`
Expected: exit 0, no output.

- [ ] **Step 5: Commit**

```bash
git add -A && git commit -m "feat(theme): cover accent extraction and the 11 Absorb presets"
```

---

### Task 11: App shell, tab strip, and the key router

**Files:**
- Create: `src/app/navigation.h`, `src/app/app_shell.h`, `src/app/app_shell.cpp`
- Create: `src/app/settings_store.h`, `src/app/settings_store.cpp`
- Modify: `src/app/app.cpp`, `src/main.cpp`
- Test: `tests/test_key_router.cpp`

**Interfaces:**
- Consumes: `Keypad` (Task 3), `ColorScheme` (Task 9)
- Produces:
  ```cpp
  namespace az::app {
  // The F/X/Z/C -> arrow rewrite (G6). Pure and unit tested.
  enum class RoutedKey { Up, Down, Left, Right, Enter, Back, Space, Tab, PageUp, PageDown, Char, None };
  RoutedKey route_key(az::platform::Action action, char ch, bool text_field_focused);
  }
  ```

- [ ] **Step 1: Write the failing test**

`tests/test_key_router.cpp`:

```cpp
#include "app/app_shell.h"
#include <cassert>
int main() {
  using az::app::RoutedKey;
  using az::platform::Action;
  // Outside a text field, F/X/Z/C act as arrows.
  assert(az::app::route_key(Action::Char, 'f', false) == RoutedKey::Up);
  assert(az::app::route_key(Action::Char, 'x', false) == RoutedKey::Down);
  assert(az::app::route_key(Action::Char, 'z', false) == RoutedKey::Left);
  assert(az::app::route_key(Action::Char, 'c', false) == RoutedKey::Right);
  // Inside a text field they are literal characters.
  assert(az::app::route_key(Action::Char, 'f', true) == RoutedKey::Char);
  // Real arrow keycodes always win.
  assert(az::app::route_key(Action::Up, '\0', false) == RoutedKey::Up);
  assert(az::app::route_key(Action::Up, '\0', true) == RoutedKey::Up);
  // Enter / Esc / Space pass through.
  assert(az::app::route_key(Action::Enter, '\0', false) == RoutedKey::Enter);
  assert(az::app::route_key(Action::Back, '\0', false) == RoutedKey::Back);
  assert(az::app::route_key(Action::Space, '\0', false) == RoutedKey::Space);
  return 0;
}
```

- [ ] **Step 2: Run the test to verify it fails**

Run: `g++ -std=c++17 -Isrc tests/test_key_router.cpp -o /tmp/t_kr && /tmp/t_kr`
Expected: compile error — `route_key` is not declared.

- [ ] **Step 3: Write the implementation**

`src/app/app_shell.cpp`:

```cpp
RoutedKey route_key(az::platform::Action action, char ch, bool text_field_focused) {
  using az::platform::Action;
  if (!text_field_focused) {
    if (action == Action::Char) {
      switch (ch) {
        case 'f': case 'F': return RoutedKey::Up;
        case 'x': case 'X': return RoutedKey::Down;
        case 'z': case 'Z': return RoutedKey::Left;
        case 'c': case 'C': return RoutedKey::Right;
        default: break;
      }
    }
  }
  switch (action) {
    case Action::Up: return RoutedKey::Up;
    case Action::Down: return RoutedKey::Down;
    case Action::Left: return RoutedKey::Left;
    case Action::Right: return RoutedKey::Right;
    case Action::Enter: return RoutedKey::Enter;
    case Action::Back: return RoutedKey::Back;
    case Action::Space: return RoutedKey::Space;
    case Action::Tab: return RoutedKey::Tab;
    case Action::PageUp: return RoutedKey::PageUp;
    case Action::PageDown: return RoutedKey::PageDown;
    default: return RoutedKey::Char;
  }
}
```

The shell renders Absorb's 5 nav destinations (Home, Library, Absorbing, Stats, Settings — confirmed from `app_shell.dart` `_buildDestinations`) as a **top tab strip** (Absorb uses a bottom bar; 320×170 has no room beneath the content), with the selected tab carrying the `primary` colour and an indicator at 15 % alpha.

`settings_store.cpp` persists to `$HOME/.config/absorb-zero/settings.json` using the Task 5 JSON writer.

- [ ] **Step 4: Run the test to verify it passes**

Run: `g++ -std=c++17 -Isrc tests/test_key_router.cpp -o /tmp/t_kr && /tmp/t_kr`
Expected: exit 0, no output.

- [ ] **Step 5: Commit**

```bash
git add -A && git commit -m "feat(app): tab shell, navigation stack, settings store, key router"
```

---

## Phase P2 — Library

### Task 12: Book card, shelf row, and the cover pipeline

**Files:**
- Create: `src/widgets/book_card.h`, `src/widgets/book_card.cpp`, `src/widgets/shelf_row.h`, `src/widgets/shelf_row.cpp`
- Create: `src/data/cover_cache.h`, `src/data/cover_cache.cpp`
- Test: `tests/test_cover_cache_path.cpp`

**Interfaces:**
- Consumes: `Http` (Task 5), `absorb-streamd` (Task 4), `extract_cover_accent` (Task 10)
- Produces:
  ```cpp
  namespace az::data {
  class CoverCache {
   public:
    // Returns a path to a JPEG on disk for the item, downloading it from
    // absorb-streamd if absent. width is 160 for cards, 320 for detail.
    bool ensure(const std::string& item_id, int width, std::string* path, std::string* error);
    std::string cache_dir() const;   // $HOME/.config/absorb-zero/covers
  };
  }
  ```

- [ ] **Step 1: Write the failing test**

`tests/test_cover_cache_path.cpp`:

```cpp
#include "data/cover_cache.h"
#include <cassert>
int main() {
  az::data::CoverCache c;
  auto dir = c.cache_dir();
  assert(dir.find(".config/absorb-zero/covers") != std::string::npos);
  assert(c.path_for("abc123", 320).find("abc123") != std::string::npos);
  assert(c.path_for("abc123", 320).find("320") != std::string::npos);
  return 0;
}
```

- [ ] **Step 2: Run the test to verify it fails**

Run: `g++ -std=c++17 -Isrc tests/test_cover_cache_path.cpp src/data/cover_cache.cpp -o /tmp/t_cc && /tmp/t_cc`
Expected: compile error — `CoverCache` is not declared.

- [ ] **Step 3: Write the implementation**

`cover_cache.cpp` builds `$HOME/.config/absorb-zero/covers/<itemId>-<width>.jpg`, downloads from `http://192.168.4.219:13380/items/<id>/cover?w=<width>&token=<t>` when absent, and writes atomically (write to `.tmp`, then rename).

`book_card.cpp` draws Absorb's card: the cover image (rounded 16 px corners — Absorb's `cardTheme.shape`), the title and author beneath, and the cover-derived accent as a thin progress bar at the bottom when the book has progress.

`shelf_row.cpp` is a horizontally scrolling row of cards, navigated with Left/Right, matching Absorb's shelf rows.

- [ ] **Step 4: Run the test to verify it passes**

Run: `g++ -std=c++17 -Isrc tests/test_cover_cache_path.cpp src/data/cover_cache.cpp -o /tmp/t_cc && /tmp/t_cc`
Expected: exit 0, no output.

- [ ] **Step 5: Commit**

```bash
git add -A && git commit -m "feat(ui): book card, shelf row, and on-disk cover cache"
```

---

### Task 13: Home and Library screens

**Files:**
- Create: `src/screens/home_screen.h`, `src/screens/home_screen.cpp`, `src/screens/library_screen.h`, `src/screens/library_screen.cpp`
- Modify: `src/app/app_shell.cpp`

**Interfaces:**
- Consumes: `AbsClient` (Task 7), `CoverCache` and `BookCard` (Task 12), `ColorScheme` (Task 9)
- Produces: the Home tab showing Absorb's shelves — Continue Series, Recently Added, Listen Again, Discover.

- [ ] **Step 1: Implement the shelf model**

Add to `src/data/abs_client.h`:

```cpp
// Absorb's Home shelves, in order.
enum class ShelfKind { ContinueSeries, RecentlyAdded, ListenAgain, Discover };
struct Shelf { ShelfKind kind; std::string title; std::vector<Book> books; };
bool list_shelves(const std::string& library_id, std::vector<Shelf>* out, std::string* error);
```

`list_shelves()` composes the shelves from the endpoints that exist on ABS 2.37.1:

* **Continue Series** — items in progress with a series, from `GET /api/me/progress` joined with `GET /api/libraries/{id}/items`.
* **Recently Added** — `GET /api/libraries/{id}/items` sorted by `addedAt` descending, first 10.
* **Listen Again** — finished items, newest first, first 10.
* **Discover** — items with no progress and not finished, first 10.

- [ ] **Step 2: Implement the Home screen**

`home_screen.cpp` renders the shelves vertically, each a `ShelfRow`, with the shelf title in 14 px and the card titles in 10 px. Vertical scrolling with Up/Down; the focused shelf scrolls horizontally with Left/Right.

- [ ] **Step 3: Implement the Library screen**

`library_screen.cpp` renders all items in a grid with the search field at the top (Absorb's search lives inside Library — confirmed: there is no `search_screen.dart`; `library_search_results.dart` holds the result tiles), plus filter and sort controls.

- [ ] **Step 4: Verify in the desktop simulator**

Run: `cmake --build build/linux-x86-64 --config Release -j$(nproc) && ./build/linux-x86-64/Release/absorb_zero`
Expected: the Home tab shows four shelves with covers loaded from the live server.

- [ ] **Step 5: Commit**

```bash
git add -A && git commit -m "feat(ui): Home and Library screens with Absorb's four shelves"
```

---

## Phase P3 — Detail

### Task 14: Series, collections, filters, sorting, and the queue

**Files:**
- Create: `src/screens/series_screen.h`, `src/screens/series_screen.cpp`
- Create: `src/screens/collection_screen.h`, `src/screens/collection_screen.cpp`
- Create: `src/screens/filter_sheet.h`, `src/screens/filter_sheet.cpp`
- Create: `src/data/queue.h`, `src/data/queue.cpp`
- Modify: `src/screens/library_screen.cpp`, `src/screens/book_detail_screen.cpp`

**Interfaces:**
- Consumes: `AbsClient` (Task 7), `Book` (Task 7)
- Produces:
  ```cpp
  namespace az::data {
  // Absorb's play queue: books to be played after the current one.
  class PlayQueue {
   public:
    void enqueue(const Book& book);
    void remove_at(size_t index);
    void clear();
    const std::vector<Book>& items() const;
    bool take_next(Book* out);   // pops the head; false when empty
    size_t size() const;
  };

  struct FilterState {
    std::vector<std::string> author_ids;
    std::vector<std::string> series_ids;
    std::vector<std::string> genres;
    std::vector<std::string> narrators;
    bool downloaded_only = false;
    bool finished_only = false;
    bool in_progress_only = false;
    std::string sort_key = "addedAt";   // addedAt | title | author | recentlyPlayed | duration
    bool sort_descending = true;
  };
  }

  namespace az::screens {
  // Returns the books matching the filter, sorted. Pure function - unit tested.
  std::vector<az::data::Book> apply_filter(
      const std::vector<az::data::Book>& books, const az::data::FilterState& f);
  }
  ```

- [ ] **Step 1: Write the failing test**

`tests/test_filter.cpp`:

```cpp
#include "screens/filter_sheet.h"
#include <cassert>
int main() {
  using az::data::Book; using az::data::FilterState;
  Book a; a.id="1"; a.title="Zebra"; a.author="Ann"; a.finished=false; a.progress=0.1f;
  Book b; b.id="2"; b.title="Apple"; b.author="Bob"; b.finished=true;  b.progress=1.0f;
  Book c; c.id="3"; c.title="Mango"; c.author="Ann"; c.finished=false; c.progress=0.5f;
  std::vector<Book> all{a,b,c};

  // Sort by title ascending.
  FilterState f; f.sort_key = "title"; f.sort_descending = false;
  auto r = az::screens::apply_filter(all, f);
  assert(r.size() == 3);
  assert(r[0].title == "Apple");
  assert(r[1].title == "Mango");
  assert(r[2].title == "Zebra");

  // Only finished.
  FilterState ff; ff.finished_only = true;
  auto rf = az::screens::apply_filter(all, ff);
  assert(rf.size() == 1 && rf[0].id == "2");

  // Only in progress (progress > 0 and not finished).
  FilterState fp; fp.in_progress_only = true;
  auto rp = az::screens::apply_filter(all, fp);
  assert(rp.size() == 2);

  // Author filter.
  FilterState fa; fa.author_ids = {"Ann"};
  auto ra = az::screens::apply_filter(all, fa);
  assert(ra.size() == 2);
  return 0;
}
```

- [ ] **Step 2: Run the test to verify it fails**

Run: `g++ -std=c++17 -Isrc tests/test_filter.cpp src/screens/filter_sheet.cpp -o /tmp/t_filt && /tmp/t_filt`
Expected: compile error — `apply_filter` is not declared.

- [ ] **Step 3: Write the implementation**

`filter_sheet.cpp` implements `apply_filter` as a pure function: filter first, then sort with a stable comparator keyed on `sort_key`.

The filter sheet's option lists come from the endpoints verified present in ABS 2.37.1's route table: `GET /api/libraries/{id}/authors`, `GET /api/libraries/{id}/narrators`, `GET /api/libraries/{id}/series`, `GET /api/libraries/{id}/collections`. Genres come from each book's metadata.

- [ ] **Step 4: Implement the series and collection screens**

`series_screen.cpp` shows a series' books in series order (via the `bookSeries` join, order taken from the item's `series` metadata sequence). `collection_screen.cpp` lists a collection's books (`GET /api/libraries/{id}/collections` returns collections; `GET /api/collections/{id}` returns the items).

- [ ] **Step 5: Implement the queue**

`queue.cpp` holds an ordered list of books. The book's detail screen has an "Add to queue" action; the **More** pill in the player opens a queue sheet listing the queued books with the ability to remove them; `take_next()` pops the head when a book finishes.

- [ ] **Step 6: Wire filters and sorting into the Library screen**

`library_screen.cpp` gains a filter button that opens `filter_sheet`, and a sort control that cycles `sort_key`. The active filter is shown as a chip row under the search field.

- [ ] **Step 7: Run the test to verify it passes**

Run: `g++ -std=c++17 -Isrc tests/test_filter.cpp src/screens/filter_sheet.cpp -o /tmp/t_filt && /tmp/t_filt`
Expected: exit 0, no output.

- [ ] **Step 8: Commit**

```bash
git add -A && git commit -m "feat(ui): series, collections, filters, sorting and play queue"
```

---

### Task 15: Book detail screen

**Files:**
- Create: `src/screens/book_detail_screen.h`, `src/screens/book_detail_screen.cpp`
- Create: `src/screens/author_screen.h`, `src/screens/author_screen.cpp`

**Interfaces:**
- Consumes: `AbsClient`, `CoverCache`, `BookCard`
- Produces: the detail screen showing cover, title, author, rating row, progress bar and percentage, the "Absorb" (play) button, Download / Mark Finished / Reset Progress actions, and the metadata row (year, duration, chapters, narrator, genres) plus the description.

- [ ] **Step 1: Implement the screen**

Build it from `Book` fields, matching Absorb's `book_detail_sheet.dart` ordering: cover and title at the top, then the action buttons, then the metadata chips, then the description text (scrollable).

- [ ] **Step 2: Implement the author screen**

`author_screen.cpp` lists an author's books, fetched via `GET /api/libraries/{id}/authors` (verified 200) and `GET /api/authors/{id}`.

- [ ] **Step 3: Verify in the simulator and commit**

Run: build, open a book, confirm the layout fits 320×170 without clipping.

```bash
git add -A && git commit -m "feat(ui): book detail and author screens"
```

---

## Phase P4 — Player

### Task 16: The Absorbing card stack

**Files:**
- Create: `src/screens/absorbing_screen.h`, `src/screens/absorbing_screen.cpp`
- Create: `src/widgets/transport_bar.h`, `src/widgets/transport_bar.cpp`, `src/widgets/scrubber.h`, `src/widgets/scrubber.cpp`, `src/widgets/action_pill.h`, `src/widgets/action_pill.cpp`
- Modify: `src/app/app_shell.cpp`

**Interfaces:**
- Consumes: `Player` (Task 7), `CoverCache`, `ColorScheme`
- Produces: the Absorbing tab — Absorb's signature card stack.

- [ ] **Step 1: Implement the card stack**

`absorbing_screen.cpp` renders the currently-playing book as a large card (cover, title, author), with the neighbouring books peeking at the edges, matching Absorb's `absorbing_card.dart`. Left/Right moves between cards; Enter plays.

- [ ] **Step 2: Implement the transport bar**

`transport_bar.cpp` draws Absorb's five-button row: skip-back, replay-35, play/pause (large circle), forward-20, skip-forward. The skip amounts are Absorb's defaults.

- [ ] **Step 3: Implement the scrubber**

`scrubber.cpp` draws the percentage and elapsed time at the left, the chapter title in the centre, and the remaining time at the right, over a progress bar — Absorb's full-screen player header.

- [ ] **Step 4: Implement the action pills**

`action_pill.cpp` draws Absorb's four rounded pills: Chapters, Book Details, Speed, Sleep Timer, plus a More pill.

- [ ] **Step 5: Verify in the simulator and commit**

Run: build, play a book, confirm the transport responds and the position advances.

```bash
git add -A && git commit -m "feat(ui): Absorbing card stack, transport bar, scrubber and action pills"
```

---

### Task 17: Chapters, speed, sleep timer, and the full-screen player

**Files:**
- Create: `src/screens/chapters_screen.h`, `src/screens/chapters_screen.cpp`, `src/screens/sleep_timer_screen.h`, `src/screens/sleep_timer_screen.cpp`
- Create: `src/screens/player_screen.h`, `src/screens/player_screen.cpp`
- Modify: `src/audio/player.h`, `src/audio/player.cpp`

**Interfaces:**
- Consumes: `Player`, `Book`
- Produces:
  ```cpp
  // In az::audio::Player:
  void set_speed(double factor);      // 0.5 .. 3.0
  double speed() const;
  void set_sleep_timer(int minutes);  // 0 = off
  ```

- [ ] **Step 1: Implement speed**

Playback speed is applied by resampling the mono 24 kHz PCM: for factor `f`, the output advances `f` input samples per output sample, with linear interpolation. Speed changes take effect from the next frame.

- [ ] **Step 2: Implement the sleep timer**

`set_sleep_timer(minutes)` stores a deadline; the player worker checks the played time each second and pauses at the deadline. Absorb's presets are 5, 10, 15, 30, 45, 60 minutes plus "end of chapter".

- [ ] **Step 3: Implement the chapters screen**

A list of `Book::chapters` with title and start time; Enter seeks to the chapter start.

- [ ] **Step 4: Implement the full-screen player**

`player_screen.cpp` shows the cover, the scrubber, the transport row and the four action pills, with the cover's accent colour as the backdrop — Absorb's full-screen player composition.

- [ ] **Step 5: Verify and commit**

```bash
git add -A && git commit -m "feat(player): speed, sleep timer, chapters and full-screen player"
```

---

## Phase P5 — Downloads

### Task 18: Server-side download endpoint and cache

**Files:**
- Modify: `server/absorb-streamd/absorb_streamd.py`, `server/absorb-streamd/transcode.py`
- Test: `server/absorb-streamd/test_absorb_streamd.py` (extend)

**Interfaces:**
- Produces:
  ```
  POST /items/<id>/download?token=<t>   -> 202 {"state":"transcoding"} | 200 {"state":"ready","size":N,"sha256":"…"}
  GET  /items/<id>/download/file?token=<t> -> 200 audio/mpeg (the cached MP3)
  ```

- [ ] **Step 1: Write the failing test**

Extend `test_absorb_streamd.py`:

```python
class DownloadCommandTests(unittest.TestCase):
    def test_transcode_to_file_uses_cache_path(self):
        cmd = svc.build_cache_transcode_command("/media/book.m4b", "/cache/abc.mp3")
        joined = " ".join(cmd)
        self.assertIn("/cache/abc.mp3", joined)
        self.assertIn("-f mp3", joined)
        self.assertNotIn("pipe:1", joined)
```

- [ ] **Step 2: Run the test to verify it fails**

Run: `python3 -m unittest discover -s server/absorb-streamd -v`
Expected: `AttributeError: module 'absorb_streamd' has no attribute 'build_cache_transcode_command'`.

- [ ] **Step 3: Write the implementation**

`build_cache_transcode_command(path, out)` writes to a file rather than a pipe. The handler transcodes to `$CACHE_DIR/<id>.mp3` (idempotent — an existing file is reused), writes `<id>.json` with the size and SHA-256, and cleans up entries older than 24 h.

- [ ] **Step 4: Run the tests to verify they pass**

Run: `python3 -m unittest discover -s server/absorb-streamd -v`
Expected: all tests OK.

- [ ] **Step 5: Verify end to end and commit**

Run:
```bash
T=$(sudo -n python3 -c "import sqlite3;c=sqlite3.connect('file:/var/lib/audiobookshelf/config/absdatabase.sqlite?mode=ro',uri=True);print(list(c.execute(\"select token from users where type='root'\"))[0][0])")
curl -s -X POST "http://192.168.4.219:13380/items/9aae9524-4ed4-4c97-903d-878befe23383/download?token=$T"
curl -s -o /tmp/dl.mp3 -w "dl=%{http_code} bytes=%{size_download}\n" "http://192.168.4.219:13380/items/9aae9524-4ed4-4c97-903d-878befe23383/download/file?token=$T"
```
Expected: `dl=200` with a non-trivial size.

```bash
git add -A && git commit -m "feat(server): cached download transcode endpoint"
```

---

### Task 19: Device download manager and offline playback

**Files:**
- Create: `src/data/download_manager.h`, `src/data/download_manager.cpp`
- Modify: `src/screens/book_detail_screen.cpp`, `src/screens/settings_screen.cpp`
- Modify: `src/audio/player.cpp`

**Interfaces:**
- Consumes: `Http`, `AbsClient`, `Player`
- Produces:
  ```cpp
  namespace az::data {
  enum class DownloadState { Idle, Queued, Transcoding, Transferring, Ready, Failed };
  class DownloadManager {
   public:
    void start(const std::string& item_id, const std::string& title, const std::string& token);
    void cancel(const std::string& item_id);
    DownloadState state_of(const std::string& item_id) const;
    bool is_downloaded(const std::string& item_id) const;
    std::string local_path(const std::string& item_id) const;  // .../books/<id>/book.mp3
    uint64_t free_space_bytes() const;
   };
  }
  ```

- [ ] **Step 1: Implement the state machine**

`download_manager.cpp` runs a worker thread that: asks the server to transcode (`POST /download`), polls until `ready`, checks free space against the reported size, transfers the file to `$HOME/.local/share/absorb-zero/books/<id>/book.mp3.tmp`, verifies the SHA-256, renames to `book.mp3`, and writes `book.json` with the title, author, duration and chapter starts.

- [ ] **Step 2: Make the player prefer a local file**

`player.cpp` checks the download manager first: if the book is downloaded, it opens the local file instead of the network stream. Offline playback then needs no server.

- [ ] **Step 3: Add the Download button and the download list**

`book_detail_screen.cpp` shows a Download button whose state follows `DownloadState`. `settings_screen.cpp` gets a **Downloading** group listing every book with its state and size, and allows deleting a download.

- [ ] **Step 4: Verify on the device and commit**

Run: download a book, kill the network, confirm it still plays.

```bash
git add -A && git commit -m "feat(downloads): download manager with offline playback"
```

---

## Phase P6 — Extras

### Task 20: Stats screen

**Files:**
- Create: `src/screens/stats_screen.h`, `src/screens/stats_screen.cpp`
- Test: `tests/test_stats_aggregate.cpp`

**Interfaces:**
- Consumes: `GET /api/me/stats/year/{year}` (verified present in ABS 2.37.1's route table)
- Produces: a Stats screen showing total listening time, per-day bars for the current year, and a top-authors list.

- [ ] **Step 1: Write the failing test**

`tests/test_stats_aggregate.cpp`:

```cpp
#include "screens/stats_screen.h"
#include <cassert>
int main() {
  // Aggregate a synthetic year of listening sessions.
  std::vector<az::data::ListeningSession> sessions = {
    {"2026-01-01", 3600.0}, {"2026-01-01", 1800.0}, {"2026-01-02", 600.0}};
  auto by_day = az::screens::aggregate_by_day(sessions);
  assert(by_day.size() == 2);
  assert(by_day["2026-01-01"] == 5400.0);
  assert(by_day["2026-01-02"] == 600.0);
  auto total = az::screens::total_seconds(sessions);
  assert(total == 6000.0);
  return 0;
}
```

- [ ] **Step 2: Run the test to verify it fails**

Run: `g++ -std=c++17 -Isrc tests/test_stats_aggregate.cpp src/screens/stats_screen.cpp -o /tmp/t_st && /tmp/t_st`
Expected: compile error — `aggregate_by_day` is not declared.

- [ ] **Step 3: Write the implementation**

`aggregate_by_day` sums seconds per ISO date; `total_seconds` sums all of them. The screen renders a bar chart of the last N days.

- [ ] **Step 4: Run the test to verify it passes**

Run: `g++ -std=c++17 -Isrc tests/test_stats_aggregate.cpp src/screens/stats_screen.cpp -o /tmp/t_st && /tmp/t_st`
Expected: exit 0, no output.

- [ ] **Step 5: Commit**

```bash
git add -A && git commit -m "feat(ui): stats screen with per-day listening chart"
```

---

### Task 21: Bookmarks, notes, quotes, and achievements

**Files:**
- Create: `src/screens/bookmarks_screen.h`, `src/screens/bookmarks_screen.cpp`
- Modify: `src/screens/settings_screen.cpp`

**Interfaces:**
- Consumes: `GET /api/me/bookmarks/{itemId}` (verified 200), `POST /api/me/item/{id}/bookmark`, `PATCH /api/me/item/{id}/bookmark`

- [ ] **Step 1: Implement the bookmarks list**

A screen listing the user's bookmarks with their timestamps; Enter jumps the player to that timestamp.

- [ ] **Step 2: Implement add-bookmark from the player**

The **More** pill opens a sheet with "Add bookmark" and "Add note", matching Absorb.

- [ ] **Step 3: Implement the achievements view**

A grid of badges. Absorb's badge definitions live in its own code; this port shows the badge list with the same names, computed from the user's own listening data.

- [ ] **Step 4: Verify and commit**

```bash
git add -A && git commit -m "feat(ui): bookmarks, notes and achievements"
```

---

### Task 22: Settings — all 29 groups

**Files:**
- Create: `src/screens/settings_screen.h`, `src/screens/settings_screen.cpp`
- Create: `src/app/settings_store.h` (extend)

**Interfaces:**
- Consumes: `settings_store`, `AbsClient`
- Produces: the Settings screen with all 29 Absorb groups.

- [ ] **Step 1: Implement the group list**

Build the list from the 29 groups verified in Absorb's `settings_screen.dart`:

App, Auto-downloads, Badges, Browsing, Casting, Charts, Color, Connection, Contact, Covers & Text, Downloading, Glow, Goals, Help, Libraries, Lock screen, Logs, Look, Player, Queue, Rewind, Skipping, Sleep end, Sleep schedule, Sleep triggers, Sorting, Speed, Storage, Tools.

- [ ] **Step 2: Implement the settings that actually do something**

The tiles that change real behaviour on this device: Colour (auto from cover / the 11 presets / dark / light), Player (rewind seconds, skip forward seconds, default speed), Sleep (timer presets), Skipping, Rewind, Speed, Sorting, Downloading (auto-download on Wi-Fi only, cache size), Storage (clear cover cache, clear downloads), Browsing (default library, shelf order), Connection (server URL, API token), Logs (write a log file).

Tiles that depend on absent hardware — Casting, Lock screen (device has its own), Badges — are shown **disabled with a one-line reason**, never hidden and never silently inert.

- [ ] **Step 3: Verify and commit**

```bash
git add -A && git commit -m "feat(ui): settings screen with all 29 Absorb groups"
```

---

## Phase P7 — Ship

### Task 23: Icon, package, and private install

**Files:**
- Create: `assets/images/absorb-zero.png`
- Create: `PUBLISH.md`
- Modify: `app-builder.json`

**Interfaces:**
- Produces: `absorb-zero_0.1.0_arm64.deb`, installed on the device with a launcher entry and icon.

- [ ] **Step 1: Create the icon**

A square 256×256 PNG with no baked rounded corners, showing a book with a sound-wave motif (the Absorbing wave). Save at `assets/images/absorb-zero.png`. This **replaces** the Template's 100×100 placeholder, which is what currently sits at that path and what `store.icon` points at.

- [ ] **Step 2: Create the .desktop entry**

`applications/absorb-zero.desktop`:

```ini
[Desktop Entry]
Name=Absorb Zero
Exec=bin/absorb-zero
Terminal=false
Icon=share/images/absorb-zero.png
Type=Application
```

- [ ] **Step 3: Fill in app-builder.json and PUBLISH.md**

`app-builder.json` gets real values for every `store` field (no `TODO` may remain) and `store.permissions` with `network: true` and the other six `false`.

`PUBLISH.md` is created from `skill://cardputer-zero-application/assets/PUBLISH.md` and filled with the package path, version, architecture, source repo, licence (GPL-3.0), icon path and the description.

- [ ] **Step 4: Build the .deb**

Run:
```bash
cmake --preset cp0-cross
cmake --build build/cp0-cross --config Release -j$(nproc)
# Package using the Template's CPack flow, or the vendor helper:
python3 ~/.omp/agent/skills/cardputer-zero-application/scripts/make_applauncher_package.py \
  --app-name "Absorb Zero" \
  --binary build/cp0-cross/absorb_zero \
  --icon assets/images/absorb-zero.png \
  --description "Absorb audiobook client for Audiobookshelf" \
  --out build/packages --deb
```
Expected: a `.deb` under `build/packages/`.

- [ ] **Step 5: Install on the device and verify in the launcher**

Run:
```bash
scp build/packages/absorb-zero_*.deb pi@192.168.4.11:/tmp/
ssh pi@192.168.4.11 'sudo dpkg -i /tmp/absorb-zero_*.deb && systemctl --user restart APPLaunch.service'
```
Expected: `Absorb Zero` appears in the launcher with its icon and launches into the Home tab.

- [ ] **Step 6: Capture the four 320×170 screenshots and register them in the manifest**

Use the playbook's framebuffer-to-PNG recipe to capture exactly four distinct states, each **exactly 320×170** with no chrome, no device frame, no scaling, no black padding:

| File | State |
|---|---|
| `screenshot/home.png` | the Home tab with its shelves and covers |
| `screenshot/library.png` | the Library tab with the filter/sort chips |
| `screenshot/player.png` | the Absorbing card stack with the transport row |
| `screenshot/settings.png` | the Settings screen |

Then set `app-builder.json` `store.screenshots` to exactly those four repo-relative paths:

```json
"screenshots": [
  "screenshot/home.png",
  "screenshot/library.png",
  "screenshot/player.png",
  "screenshot/settings.png"
]
```

This is required: the store's own pre-check (`scripts/czdev/publish.py`) hard-rejects an empty `screenshots` array, so the manifest must never ship with `[]` even though we do not publish (G15).

- [ ] **Step 6b: Point `store.source_repo` at the real repository**

`store.source_repo` must be `https://github.com/NaustudentX18/absorb-zero` — the GitHub account authenticated on this machine is `NaustudentX18` (verified with `gh api user`), not `forest`. The repository does not exist yet; create it as a **public** GPL-3.0 repository before publishing anything, because the public source is what makes the Absorb reference relationship unambiguous (spec §1.3, G14). Creating the repository is a separate, explicit step — do not push anything as part of this task (G15).

- [ ] **Step 7: Commit**

```bash
git add -A && git commit -m "feat: package Absorb Zero and install on the device"
```

---

## Verification summary

After every task, the cheapest check that covers it:

| Task type | Check |
|---|---|
| Pure C++ unit | `g++ -std=c++17 -Isrc tests/<file>.cpp <srcs> -o /tmp/t && /tmp/t` |
| Server | `python3 -m unittest discover -s server/absorb-streamd -v` |
| UI | desktop simulator build + run, screenshot compared to the Absorb reference |
| Device | `scp` + run on `fogo@192.168.4.11`, read the log |
| Integration | live `curl` against `192.168.4.219:13378` (ABS) and `:13380` (streamd) |

**Run the full host suite once at the end**, not per task:

```bash
./tests/run_all.sh
```

---

## Risks carried from the spec

| Risk | Where it bites | Mitigation in this plan |
|---|---|---|
| Material 3 HCT reimplementation drifts from Absorb | Task 9 | Only the roles Absorb uses; the 11 presets are exact and are the fallback |
| 320×170 is cramped for Absorb's compositions | Tasks 13, 15, 16 | Screenshot every screen against Absorb's references and re-compose |
| PipeWire holds the ALSA card | Tasks 6, 8 | Open `plughw:` directly; document the conflict; the smoke test stops PipeWire if needed |
| 361 MB RAM | Tasks 7, 12 | 64 MB RSS budget; covers on disk, not in RAM; no library prefetch |
| The device is off during development | Task 8 onward | The desktop simulator is the primary loop; device runs are the gate before each phase closes |
