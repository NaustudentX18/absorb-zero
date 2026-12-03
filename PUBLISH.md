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
- Description: `Absorb Zero plays your Audiobookshelf library on the Cardputer Zero.
  Browse libraries, authors, series and collections, queue books, and stream chapters
  straight from your own Audiobookshelf server over the home network. Covers are cached
  on the device, playback progress is tracked, and downloaded books stay playable
  offline.`
- Categories (maximum 6): `Media`

## Assets

- 256 x 256 source icon: `assets/images/absorb-zero.png` (the logo, not the
  project template's placeholder)
- Icon packaged in `.deb`: `/usr/share/APPLaunch/share/images/absorb-zero.png`
- Screenshot 1 (320 x 170): `screenshot/home.png`
- Screenshot 2 (320 x 170): `screenshot/library.png`
- Screenshot 3 (320 x 170): `screenshot/detail.png`
- Screenshot 4 (320 x 170): `screenshot/player.png`

The store takes exactly four. The settings and stats screens are kept in
`screenshot/` and shown on the landing page.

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
