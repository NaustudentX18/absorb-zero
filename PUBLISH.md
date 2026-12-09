# Application Store Publish Record

Keep this file in the application project root. Update it when package
metadata, listing copy, assets, privacy choices, or submission status changes.

Portal: <https://dev.cardputer.cc/#/upload>

## Package

- Debian package path: `dist/absorb-zero_0.1.0_rev1_arm64.deb`
- Package: `absorb-zero`
- Version: `0.1.0`
- Architecture: `arm64`
- Maintainer: `jake m <forestgemini1992@gmail.com>`
- APPLaunch desktop path: `/usr/share/APPLaunch/applications/absorb-zero.desktop`
- Executable path: `/usr/bin/absorb_zero`

## Source and Ownership

- Public source repository: `https://github.com/NaustudentX18/absorb-zero`
- Expected GitHub uploader/owner: `NaustudentX18`
- Hide uploader email: `true`

## Listing

- Application name: `Absorb Zero`
- One-line summary (maximum 80 characters): `Absorb audiobook client for Audiobookshelf`
- Description: `Absorb Zero is a native Material 3 Expressive Audiobookshelf client
  built in C++17 and LVGL 9.5 for the M5Stack Cardputer Zero, featuring a
  3-column Cover Grid with full metadata, pitch-preserving WSOLA playback
  (0.5x-3.0x) + Voice Clarity EQ, non-blocking async sync, offline downloads,
  7-day listening stats & streaks, bookmarks/notes/quotes, persistent queue,
  and on-device username/password login.`
- Categories (maximum 6): `Media`

## Assets

- 256 x 256 source icon: `assets/images/absorb-zero.png` (the logo, not the
  project template's placeholder)
- Icon packaged in `.deb`: `/usr/share/APPLaunch/share/images/absorb-zero.png`
- Screenshot 1 (320 x 170): `screenshot/home.png`
- Screenshot 2 (320 x 170): `screenshot/library.png`
- Screenshot 3 (320 x 170): `screenshot/detail.png`
- Screenshot 4 (320 x 170): `screenshot/player.png`
- Screenshot 5 (320 x 170): `screenshot/stats.png`
- Screenshot 6 (320 x 170): `screenshot/settings.png`

All six 320x170 screenshots are listed in `app-builder.json` (`MAX_SCREENSHOTS = 6`)
and validated by `store_meta_policy.py`.

Take the screenshots with `scripts/make-screenshots.sh`. The script starts the
app with `AZ_SCREENSHOT` set, which makes it draw one screen, capture it and
exit. The app needs a server it can reach, so the settings file at
`~/.config/absorb-zero/settings.json` holds the server, the token and the
library. The captures in the repository show a real library of 83 books.

## Preflight

- [x] `.deb` exists and can be parsed.
- [x] Control fields contain Package, Version, Architecture, and Maintainer.
- [x] Architecture is appropriate for the package (`arm64` for native binaries).
- [x] APPLaunch `.desktop`, executable, and PNG icon exist inside the package.
- [x] Package name ownership and update version are valid.
- [x] Listing copy and categories have been reviewed.
- [x] Four clean 320 x 170 baseline screenshots exist.
- [x] No credentials, tokens, or private server details are embedded.
- [x] The app runs on the device: the framebuffer opens at 320x170, the keypad
      opens, the library loads, and the screens render.
- [ ] The user explicitly approved external submission.

## Submission Result

- Status: `not submitted`
- Submitted at: TODO
- Portal message: TODO
- Actions URL: TODO
- Tracking or pull-request URL: TODO
