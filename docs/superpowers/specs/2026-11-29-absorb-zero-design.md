# Absorb Zero — design spec

**Date:** 2026-11-29
**Status:** draft for review
**Target:** M5Stack Cardputer Zero (Raspberry Pi CM0 / BCM2837, quad Cortex-A53 @ 1 GHz, 361 MB RAM, 320×170 ST7789v3, ES8389 codec, 46-key keypad, **no touchscreen**)
**Reference app:** Absorb (`com.barnabas.absorb`, BarnabasApps) — Flutter/Dart, **GPL-3.0**, source at `github.com/pounat/absorb`, v1.14.0
**Server:** Audiobookshelf 2.37.1 at `192.168.4.219:13378` (sleeper), 90 books / 72 authors / 3 series / 2 libraries

---

## 1. Goal

Build a Cardputer Zero app that is a **clone of Absorb**: the same screens, the same visual identity, the same feature set, talking to the same Audiobookshelf server. Everything is written from scratch in C++/LVGL. Absorb's Dart source is used as the **functional and visual specification**, never as source code to copy.

### 1.1 Decided scope

| Axis | Decision |
|---|---|
| UI fidelity | **Clone screens 1:1** — replicate Absorb's layouts, scaled to 320×170 |
| Feature scope | **Wide** — full Absorb feature set incl. series/author/collection browsing, filters, stats, bookmarks, notes, queue, achievements, discovery shelves, all settings groups |
| Audio delivery | **Stream** — live server-side transcode is the default; **real offline downloads** are additionally implemented (§3.5) |
| Repository | **New** — `~/Work/projects/absorb-zero` |
| Cover cache | **On disk** — `$HOME/.config/absorb-zero/covers/` |
| Publishing | **Private only** — no App Store submission; `.deb` built and installed on the device (§3.6) |
| Languages | **English only** — UI strings English; no i18n framework |

### 1.2 Non-goals

* Podcast support (the server has zero podcasts; Absorb's podcast mode is a separate backend shape).
* E-book / EPUB reading (Absorb ships a full reader; the Zero's 320×170 cannot host it meaningfully, and no ebooks exist in the library).
* Android Auto, Cast, notifications, lock-screen media controls (no equivalents on the device).
* Whisper on-device transcription (Absorb's opt-in feature; a 361 MB ARM box with no model runtime is the wrong host).
* Admin screens (Absorb's 17 `admin_*` screens belong to a server operator with a desktop, not to a handheld listener).
* **Public App Store publication** — the app is built, packaged and installed on the device privately (§3.6). `czdev publish` and the store PR flow are out of scope, so the store-specific requirements (four store screenshots, `share_code`, `published_at`/`updated_at` timestamps) are not part of the definition of done.
* **Localisation** — Absorb ships 30+ locales; this app's UI strings are English only. No i18n framework, no runtime string tables.

### 1.3 Licensing

Absorb is GPL-3.0. This project contains **no Absorb code**. It is an independent implementation of Absorb's features and visual design. Absorb is credited in the app's About screen and in `PUBLISH.md` as the design reference. The project is published under GPL-3.0 so that the reference relationship is unambiguous and the store's public-source requirement is met.

Two Absorb details are *not* free to copy verbatim and are reimplemented instead:

* Absorb's colour scheme comes from Flutter's `ColorScheme.fromSeed` (Material 3 tonal mapping). LVGL has no such algorithm, so a **tonal-palette generator** is implemented in C++ from the published Material 3 tonal palette maths.
* Absorb's cover-accent extraction uses the `palette_generator` package. A **cover-palette extractor** is implemented in C++ (dominant-hue bucketing, ignoring near-black/near-white), matching Absorb's observable behaviour.

---

## 2. The central constraint

Absorb is a touch-first phone app: swipeable card stack, bottom nav bar, long-press gestures, floating action buttons. The Cardputer Zero is **320×170 pixels with a 46-key keyboard and no touchscreen**.

A literal pixel-for-pixel clone is impossible — Absorb's phone layout is ~411×891 dp. The resolution is therefore:

> **Replicate Absorb's screen compositions and visual language at 320×170, and map every touch gesture onto the keypad.**

This is a port, not a shrink. Each Absorb screen is re-composed to the device's aspect ratio while keeping: the same information, the same ordering, the same accent-colour behaviour, the same controls, the same labels.

### 2.1 Screen inventory to clone

| Absorb screen | Source | Zero composition |
|---|---|---|
| **Home** | `lib/screens/home_screen.dart` | Vertical scroll of shelves: Continue Series, Recently Added, Listen Again, Discover. Each shelf is a horizontal card row. |
| **Library** | `lib/screens/library_screen.dart` | Same shelves, all filters/sorts |
| **Absorbing** (card player) | `lib/screens/absorbing_screen.dart` | The signature screen: card stack + transport |
| **Search** | `lib/widgets/library_search_results.dart` (no separate screen — search lives inside Library) | Inline search field + results list, opened from the Library tab |
| **Stats** | `lib/screens/stats_screen.dart` | Listening stats, charts |
| **Settings** | `lib/screens/settings_screen.dart` | All settings groups |
| **Book detail sheet** | `lib/widgets/book_detail_sheet.dart` | Cover, title, author, progress, actions, metadata, description |
| **Full-screen player** | `lib/widgets/absorbing_card.dart` | Cover, scrubber, chapter, transport, action pills |
| **Chapters sheet** | `lib/widgets/card_chapters_sheet.dart` | Chapter list with times |
| **Sleep timer sheet** | `lib/widgets/sleep_timer_sheet.dart` | Presets + custom |
| **Bookmarks / Notes / Quotes** | `lib/widgets/bookmark_detail_dialog.dart`, `notes_sheet.dart`, `quote_share_sheet.dart` | Lists + editor |
| **Author / Series / Collection** | `lib/widgets/author_card.dart`, etc. | Detail + book list |
| **Achievements** | `lib/screens/achievements_screen.dart` | Badge grid |
| **Queue** | `lib/widgets/*queue*` | Queue list |

### 2.2 Navigation model

Absorb's bottom nav (5–6 tabs) becomes a **top tab strip** (Absorb's `app_shell.dart` `_buildDestinations`): Home · Library · Absorbing · Stats · Settings. Podcasts tab omitted (§1.2).

Tab switching: `F`/`X`/`Z`/`C` mapped to Up/Down/Left/Right (the vendor's recommended direct arrow mapping, no Fn modifier needed) plus `Tab` to cycle tabs. `ESC` pops one level; long `ESC` exits.

---

## 3. Architecture

Three components. The device is a **thin client**; all heavy media work happens on the sleeper.

```
┌─ SLEEPER (192.168.4.219) ────────────────────────────┐
│  Audiobookshelf 2.37.1  :13378                        │
│    libraries, items, metadata, covers, progress       │
│                    │                                   │
│                    ▼                                   │
│  absorb-streamd  :13380   (new, this project)        │
│    • bearer-token auth via ABS                        │
│    • ffmpeg transcode → MP3 48 kbps mono 24 kHz       │
│    • byte-range / seek by absolute offset             │
│    • cover WebP → JPEG (LVGL-decodable)               │
│    • persistent per-item transcode cache              │
└────────────────────────┬───────────────────────────────┘
                         │ LAN HTTP (192.168.4.0/22)
┌────────────────────────▼───────────────────────────────┐
│  CARDPUTER ZERO — absorb-zero (LVGL 9.5, C++17)       │
│    UI layer    : screens, widgets, theme, navigation   │
│    Data layer  : ABS client (HTTP+JSON), player       │
│    Platform    : fbdev /dev/fb0, ALSA ES8389, evdev   │
└────────────────────────────────────────────────────────┘
```

### 3.1 Why a server-side transcode proxy

The Zero has **no AAC decoder**. 60 of the library's 63 book files are `.m4b`/AAC; 175 files are MP3, and the biggest single title is 864 MB of AAC. Decoding AAC in software on a 1 GHz Cortex-A53 at 48 kHz stereo is not viable in real time.

Options considered:

| Option | Verdict |
|---|---|
| Decode AAC on device | Rejected — no hardware decoder, CPU far too slow, 361 MB RAM |
| Stream MP3 files directly, skip m4b | Rejected — drops 2/3 of the library |
| ABS's own transcode endpoint | Rejected — ABS 2.37.1's transcoder emits **AAC over HLS** (it forces AAC: `server/objects/Stream.js` `mimeTypesToForceAAC`); the device still cannot decode it |
| **Server-side ffmpeg → MP3, streamed** | **Chosen** |

Measured on the sleeper, real library file: **60 s of audio transcoded in 0.58 s (≈100× realtime)**, and seeking to 7200 s produced 10 s of MP3 in 0.435 s. The transcode is never the bottleneck.

`absorb-streamd` is a small Python service (mirroring the proven `~/Work/projects/m5bookshelf/packer` pattern: bearer-token auth checked against the ABS database, bounded ffmpeg invocations, temp-file cleanup). It exposes:

| Endpoint | Purpose |
|---|---|
| `GET /items/{id}/stream?offset=<sec>&token=<t>` | MP3 stream from `offset`, `Content-Type: audio/mpeg` |
| `GET /items/{id}/cover?w=<px>&token=<t>` | Cover as JPEG (ABS WebP is not LVGL-decodable) |
| `GET /items/{id}/meta?token=<t>` | Chapters, duration, track list (ABS metadata + ffprobe) |

Auth: the client's ABS bearer token is forwarded and validated by `absorb-streamd` against the ABS API before any file is touched. The service never exposes the filesystem.

### 3.2 Device-side stack

| Layer | Choice |
|---|---|
| Language / UI | C++17, LVGL 9.5, built from the `CardputerZero/Template` CMake cross flow (`cp0-cross` preset) |
| Display | fbdev `/dev/fb0`, `pwrite(fd, buf, 108800, 0)`, RGB565 (offsets 11/5/0) |
| Input | evdev `/dev/input/by-path/platform-3f804000.i2c-event`, TCA8418; **no `KEY_FN`** — bind resolved keycodes directly |
| Audio | ALSA `plughw:CARD=ES8389Audio,DEV=0`, 48 kHz S16_LE stereo, `SCHED_FIFO` at `min(80, RLIMIT_RTPRIO)` |
| HTTP client | Minimal HTTP/1.1 + chunked + Range client over plain sockets (no TLS on the LAN path; the server is LAN-only) |
| JSON | Hand-rolled streaming JSON parser sized for ABS responses |
| MP3 decode | `minimp3` (single-file, public-domain-ish decoder, ~90 KB) → PCM → ALSA |
| Cover decode | LVGL built-in JPEG/PNG decoder; images cached as RGB565 in RAM |
| Storage | `$HOME/.config/absorb-zero/` for settings and the cover cache (`covers/`); `$HOME/.local/share/absorb-zero/books/` for offline downloads |

RSS budget: **≤ 64 MB**. The 361 MB device runs PipeWire and the launcher; the app must not push it into swap.

### 3.3 Audio path in detail

1. User opens a book → the device fetches `/items/{id}/meta` (chapters, duration).
2. Play → `GET /items/{id}/stream?offset=<progress>&token=<t>`.
3. `absorb-streamd` resolves the item via the ABS API, runs `ffmpeg -ss <offset> -i <file> -vn -c:a libmp3lame -b:a 48k -ac 1 -ar 24000 -f mp3`, and pipes MP3 frames back.
4. The device decodes MP3 frames with `minimp3`, converts mono 24 kHz → stereo 48 kHz, and writes to ALSA.
5. The device tracks elapsed time from decoded samples and **PATCHes** `/api/me/progress/{libraryItemId}` every 30 s and on pause/stop.
6. Seeking = new `GET` with a new `offset`; the device flushes its decoder and buffer.

**Master clock:** the ALSA write position is the clock, exactly as `riff-zero` does it — the displayed position is derived from samples actually written, never from wall time.

### 3.4 Progress and sync

* Read: `GET /api/me/progress` (compact, ABS ≥ 2.36) with `/api/me` fallback.
* Write: `PATCH /api/me/progress/{libraryItemId}` with `{ currentTime, duration, progress, isFinished }`.
* Playback session: `POST /api/items/{id}/play` returns chapters and `audioTracks[].contentUrl`, exactly as Absorb does.

### 3.5 Offline downloads

Absorb's Download button is part of the cloned UI and is implemented for real, not stubbed. The device has a 32 GB microSD, so offline listening is meaningful.

**Flow.** The device requests a download from `absorb-streamd`, which transcodes the item once to a single MP3 and writes it to a server-side cache directory; the device then pulls that file over HTTP into local storage.

| Step | Detail |
|---|---|
| Request | `POST /items/{id}/download` → server transcodes to `<cache>/<id>.mp3` (idempotent; a completed file is returned as-is) |
| Transfer | `GET /items/{id}/download/file` → the MP3, streamed to the device |
| Local store | `$HOME/.local/share/absorb-zero/books/<libraryItemId>/book.mp3` + `book.json` (title, author, duration, chapter starts) — the same on-disk shape `m5bookshelf` already uses for the Cardputer-Adv |
| Playback | A downloaded book plays from local storage with no network and no server |
| Integrity | SHA-256 of the transferred file is verified against the server's value before the download is marked complete |

**Bounds.** A download is refused with a clear message if the transcoded file would exceed the free space on the card. The download list shows per-item size and state (queued / transcoding / transferring / ready / failed), matching Absorb's download manager. A transfer that is interrupted is **not** resumed: the partial file is deleted and the download restarts from the beginning, because the transcode is a stream and byte-range resume into it is not meaningful. The server-side transcode is not repeated, however — that artifact is cached and reused, so a restart only re-transfers.

**Server-side cache.** Transcoded downloads are cached by `absorb-streamd` and reused by the streaming endpoint for the same item, so a downloaded book and a streamed book of the same title share one transcode. Cache entries expire (24 h, matching `m5bookshelf`'s `PACK_RETENTION_SECONDS`).

### 3.6 Packaging and private installation

The app is packaged as an APPLaunch `.deb` and installed on the device privately. No App Store submission.

* Built with the `CardputerZero/Template` CMake cross flow (`cp0-cross` preset), producing `<pkg>_<ver>_arm64.deb`.
* Staged as `/usr/share/APPLaunch/applications/absorb-zero.desktop`, `bin/`, `share/images/absorb-zero.png`, `share/font/`.
* Installed with `sudo dpkg -i` on the device; APPLaunch picks the entry up within ~3 s (or `systemctl --user restart APPLaunch.service`).
* `PUBLISH.md` is still created from the vendor template and filled in (package path, version, architecture, source repo, licence, icon) so a future store release is one command away — but **no PR is opened and nothing is uploaded**.

---

## 4. Visual design

### 4.1 Colour

Absorb builds its theme from a **seed colour** derived from the cover art of the current item, using Material 3's `ColorScheme.fromSeed` with `DynamicSchemeVariant.vibrant`, then overriding `primary` to the raw seed.

The Zero implementation:

1. **Seed extraction** — decode a 32×32 downscale of the cover, bucket pixels by hue, discard near-black (<5% L) and near-white (>95% L), score each hue by `saturation × share`, and take the winning hue's most vivid representative. Mirrors Absorb's `cover_accent.dart` behaviour.
2. **Tonal palette** — implement Material 3's HCT tonal mapping in C++: seed → `TonalPalette` → the role set Absorb actually uses (`primary`, `onPrimary`, `primaryContainer`, `onPrimaryContainer`, `surface`, `surfaceContainerHigh`, `surfaceContainerLow`, `onSurface`, `onSurfaceVariant`, `outline`, `inverseSurface`, `onInverseSurface`, `inversePrimary`, `error`).
3. **Dark-mode adjustment** — Absorb's `vividInDark()` keeps the accent close to the cover colour in dark mode (Material otherwise turns red pink). Reproduced.
4. **Manual presets** — Absorb's 11 named presets (`kThemePresets` in `lib/widgets/theme_presets.dart`): Wavelength `0xFF4DB6AC`, Soak `0xFF2E6FB0`, Inkwell `0xFF3D4A8C`, Tincture `0xFF7C6FBF`, Saturate `0xFFC8487E`, Steeped `0xFFB07A3C`, Event Horizon `0xFFF97316`, Redshift `0xFFCC4436`, Osmosis `0xFF2A9D8F`, Chlorophyll `0xFF4CAF50`, Adsorb `0xFF3A3A3A`.
5. **True-cover mode** — Absorb's `trueCoverScheme()` keeps the main colour close to the cover while the secondary and tertiary stay soft. Reproduced.

### 4.2 Layout constants (from Absorb's ThemeData)

| Token | Value | Source |
|---|---|---|
| Card corner radius | 16 | `cardTheme.shape` |
| Sheet top radius | 24 | `bottomSheetTheme.shape` |
| Search field radius | 16 | `searchBarTheme.shape` |
| Snack bar radius | 12 | `snackBarTheme.shape` |
| Nav icon size | 24 | `navigationBarTheme.iconTheme` |
| Nav label size | 11, weight 500 | `navigationBarTheme.labelTextStyle` |
| Selected nav indicator | `primary` @ 15 % alpha | `navigationBarTheme.indicatorColor` |
| Dark scaffold | `#0E0E0E` | `darkTheme.scaffoldBackgroundColor` |
| Player backdrop | blurred cover, cover colour wash | `absorbing_card.dart` |

### 4.3 Typography

Absorb ships only `NotoSansJP-Regular.otf` and otherwise uses the platform default (Roboto). The Zero has **DejaVu Sans/Serif, JetBrains Mono, Noto CJK** pre-installed per the device's font policy, and the vendor guidance is DejaVu Sans at ≥12 px.

Decision: use the **device's DejaVu Sans** for the UI, at 10/12/14 px (10 for dense list rows and status text, 12 for body, 14 for screen titles), matching the vendor's typographic guidance for a 320×170 panel. Absorb's exact Roboto metrics are not reproducible without shipping a font we would rather not.

The UI is **English only** (§1.1), so no CJK font is enabled and no runtime font switching exists. Book *titles and authors* are data, not UI: the library contains a Spanish-language shelf ("El Audiobooks"), so DejaVu Sans covers Latin-1 accented text, and the device's Noto CJK is registered as a **fallback face only**, loaded lazily the first time a title contains a glyph DejaVu cannot render. If a title still cannot be rendered, it is shown truncated with an ellipsis rather than as a tofu box.

### 4.4 Icons

Absorb uses Material Symbols and Flutter's `Icons.*` set. The Zero cannot ship the full Material set at a sane size. Instead, a **curated 40-icon subset** is drawn as C-array RGB565 sprites, matching Absorb's icons for the icons Absorb uses: play, pause, skip-back-15, skip-forward-30, replay-35, forward-20, chapters, book-details, speed, sleep-timer, more, home, library, wave (absorbing), stats, settings, search, back, download, finished, bookmark, chevrons.

The nav strip uses Absorb's icon vocabulary: `home_outlined`/`home_rounded`, `library_books_outlined`/`library_books_rounded`, the animated wave for Absorbing, `bar_chart_rounded`, `settings_outlined`/`settings_rounded`.

---

## 5. Key mapping

The device has **no arrow keys**. Absorb's gestures map as follows.

| Absorb gesture | Zero key |
|---|---|
| Tap | `ENTER` |
| Swipe card left/right | `X` (left) / `C` (right) — or `Z`/`F` with arrows |
| Scroll list | `F` (up) / `X` (down) |
| Bottom-nav tap | `1`–`5`, or `TAB` to cycle |
| Long-press (context menu) | hold `ENTER` / `SPACE` |
| Swipe down (dismiss sheet) | `ESC` |
| Back | `ESC` |
| Play / pause | `SPACE` |
| Skip back / forward | `Z` / `C` in player, or `Fn+Q`/`Fn+E` media keys |
| Scrub ±10 s | `,` / `.` |
| Volume | `Fn+A`/`Fn+S`/`Fn+D` (mute/vol down/vol up) |

Two rules from the device's own documentation are binding:

* **Never branch on `KEY_FN`** — the driver pre-resolves the Fn layer into distinct keycodes (`KEY_F1`…`KEY_F12`, `KEY_UP`/`DOWN`/`LEFT`/`RIGHT`, `KEY_PLAYPAUSE`, …). There is no `KEY_FN` (464).
* **`F`/`X`/`Z`/`C` must act as arrows directly**, without the Fn modifier, outside text input — the vendor explicitly recommends this.

Auto-repeat (`value == 2`) is honoured for scrolling, ignored for activation.

---

## 6. Feature groups to implement

Ordered as phases; each phase ends with a working on-device build and captured 320×170 screenshots.

| Phase | Contents |
|---|---|
| **P0** Platform | fbdev draw, evdev input, ALSA playback, HTTP client, JSON parser, MP3 decode, app skeleton, ABS auth + server probe |
| **P1** Theme & shell | tonal palette, cover-accent extraction, presets, tab strip, navigation, settings persistence |
| **P2** Library | shelves (Continue Series, Recently Added, Listen Again, Discover), card grid, filters, sorting, search |
| **P3** Detail | book detail sheet, author/series/collection pages, progress display, actions |
| **P4** Player | Absorbing card stack, full-screen player, scrubber, chapters, speed, sleep timer, queue, progress sync |
| **P5** Downloads | download manager, server-side transcode cache, transfer to the card, offline playback, download list in settings |
| **P6** Extras | stats, bookmarks, notes, quotes, achievements, server-info page |
| **P7** Ship | icon, `.deb`, private install on the device, `PUBLISH.md` |

P0–P4 is a complete, stream-only, usable app. P5 adds offline. P6 is the cuttable tail.

### 6.1 Settings groups (all 29 from Absorb)

App · Auto-downloads · Badges · Browsing · Casting *(device has no cast target — disabled with a reason)* · Charts · Color · Connection · Contact · Covers & Text · Downloading · Glow · Goals · Help · Libraries · Lock screen · Logs · Look · Player · Queue · Rewind · Skipping · Sleep end · Sleep schedule · Sleep triggers · Sorting · Speed · Storage · Tools

29 groups, 96 tiles in Absorb (`lib/screens/settings_screen.dart`). Tiles that depend on absent hardware (Cast, Wear, Android Auto) are shown disabled with an explanation rather than silently hidden.

---

## 7. Error handling

| Condition | Behaviour |
|---|---|
| Server unreachable | Banner on the Home shelf; cached metadata still browsable; audio disabled |
| Bad / expired token | Prompt for the API key on the Connection screen; re-auth flow like Absorb's |
| Item has no audio file | Detail sheet shows "no audio file", Absorb's `homeScreenEpisodeFallback` equivalent |
| Transcode fails | Player shows the error, retries once, then offers "skip this book" |
| Transcode slower than realtime | Streaming continues; a "buffering" state appears; the device shows elapsed vs. played |
| Cover missing | Absorb's `CoverPlaceholder` — title + author on a neutral card |
| Decode error mid-stream | Reopen the stream at the last good offset, once; then error |
| ALSA busy (PipeWire holds the card) | Retry with backoff; surface a clear message naming `plughw:CARD=ES8389Audio,DEV=0` |

---

## 8. Testing

* **Host unit tests** (no device): tonal-palette values against Material 3 reference outputs; cover-accent extraction against a fixture set; JSON parser; URL/percent encoding; MP3 frame sync.
* **Contract tests** against the live ABS server: every endpoint the client calls, asserting shapes — run as a script, not a unit test, so they never depend on the server being up in CI.
* **Device smoke test**: on-device script that logs in, lists shelves, plays 30 s, seeks, and PATCHes progress.
* **Visual check**: capture the framebuffer to PNG (the playbook's `fb.raw` → PNG recipe) for every screen; compare against the Absorb reference screenshots by eye.
* **Package check**: `dpkg-deb -b` produces an installable `.deb`; the `.desktop` entry parses under the APPLaunch contract (`[Desktop Entry]`, `Name`, `Exec`, `Terminal=false`, `Icon` resolving to a shipped PNG); the app appears in the launcher with its icon on the device.

The vendor's `prepublish_check.py` gate is **not** run, because the app is not being published to the store (§1.2). It remains the checklist's source of truth for `.desktop` and icon validity, so the app stays store-ready without paying the store-specific cost.

---

## 9. Risks

| Risk | Impact | Mitigation |
|---|---|---|
| Material 3 HCT is a large algorithm to reimplement | Colour drift from Absorb | Implement only the tonal-palette + role derivation actually used; validate against reference hex values; the 11 presets are exact and cover the fallback path |
| Wide scope balloons | Never ships | Each phase is independently shippable; P0–P4 is a complete usable app. P6 is cuttable without breaking anything |
| Offline downloads fill the 32 GB card | Storage exhaustion | Refuse a download that would not fit; show per-item size; the download list can delete items; the cache on the server expires after 24 h |
| ABS transcode/HLS quirks | Playback failures | `absorb-streamd` uses raw ffmpeg against the file path resolved from the ABS API, bypassing ABS's HLS path entirely |
| 320×170 is cramped for Absorb's compositions | Visual mismatch | Screenshot every screen against Absorb's references during P2/P3 and re-compose before moving on |
| PipeWire holds the ALSA card | No audio | Open `plughw:` directly; document the conflict; `SCHED_FIFO` via the `pipewire` group |
| 361 MB RAM | OOM / swap thrash | 64 MB RSS budget, cover cache capped, no whole-library prefetch |

---

## 10. Deliverables

```
~/Work/projects/absorb-zero/
├── CMakeLists.txt, CMakePresets.json        # cp0-cross build
├── app-builder.json                          # manifest (kept store-ready)
├── PUBLISH.md                                # persistent handoff record
├── src/
│   ├── main.cpp
│   ├── app/            # app shell, tab strip, navigation
│   ├── theme/          # tonal palette, cover accent, presets
│   ├── screens/        # home, library, absorbing, stats, settings, detail
│   ├── widgets/        # cards, scrubber, transport, pills, sheets
│   ├── data/           # abs client, http, json, library model, progress, downloads
│   ├── audio/          # mp3 decode, alsa sink, player clock
│   └── platform/       # fbdev, evdev, alsa device probe
├── server/absorb-streamd/                   # sleeper-side transcode proxy
├── assets/{images,fonts}
├── tests/
└── docs/superpowers/specs/2026-11-29-absorb-zero-design.md
```

---

## 11. Resolved decisions

All four open questions from the first review were answered on 2026-11-29 and folded into §1.1:

| Question | Resolution | Where it landed |
|---|---|---|
| Cover cache location | **On disk** — `$HOME/.config/absorb-zero/covers/` | §3.2 storage row |
| Downloads | **Real offline downloads**, not a disabled button | §3.5, phase P5 |
| Publishing | **Private only** — `.deb` built and installed on the device, no store PR | §1.2, §3.6, phase P7 |
| Languages | **English only** — no i18n framework; Noto CJK is a data fallback for titles, not a UI language | §1.2, §4.3 |

No open questions remain for this phase of the design.
