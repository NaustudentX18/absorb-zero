#!/usr/bin/env bash
# Takes the store screenshots of Absorb Zero.
#
# The app is started with AZ_SCREENSHOT set, which makes it draw one screen,
# capture it, and exit. The capture lands in $HOME/Pictures/Screenshots; this
# script moves it into the repository's screenshot/ directory under the name
# the publish record uses.
#
# The screenshots show real data, so the app needs a server it can reach. The
# settings file at ~/.config/absorb-zero/settings.json holds the server, the
# token and the library.
set -euo pipefail

cd "$(dirname "$0")/.."

BUILD=${BUILD:-build/linux-x86-64/Release/absorb_zero}
OUT=screenshot
SHOTS=$HOME/Pictures/Screenshots

if [[ ! -x "$BUILD" ]]; then
    echo "no binary at $BUILD; build it first" >&2
    exit 1
fi

mkdir -p "$OUT"

for view in home library player settings detail stats; do
    # The capture name carries a timestamp, so the newest file is the one
    # this run produced.
    before=$(ls -t "$SHOTS" 2>/dev/null | head -1 || true)
    AZ_SCREENSHOT=1 AZ_SCREENSHOT_VIEW="$view" \
        xvfb-run -a "$BUILD" >/dev/null 2>&1 || true
    after=$(ls -t "$SHOTS" 2>/dev/null | head -1 || true)
    if [[ -z "$after" || "$after" == "$before" ]]; then
        echo "no capture for $view" >&2
        continue
    fi
    cp "$SHOTS/$after" "$OUT/$view.png"
    echo "$OUT/$view.png"
done
