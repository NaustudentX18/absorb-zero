#!/usr/bin/env bash
# Builds and runs the host tests of Absorb Zero.
#
# Each test is a standalone program that returns zero when it passes, so they
# are compiled one by one and run. The tests that need a source file next to
# them name it in their own list.
set -uo pipefail

cd "$(dirname "$0")/.."

BUILD=${BUILD:-build/tests}
mkdir -p "$BUILD"

# test name|source files...
LVGL=.cache/linux-x86_64-deps/lvgl-src
LVGL_INC="-I$LVGL -I$LVGL/src -I.cache/linux-x86_64-deps -I/usr/include/libdrm"

TESTS=(
    "test_json|src/data/json.cpp"
    "test_http_parsing|src/data/http.cpp"
    "test_sha256|src/data/sha256.cpp"
    "test_base64|src/data/base64.cpp"
    "test_notes|src/data/notes.cpp src/data/json.cpp"
    "test_settings_store|src/app/settings_store.cpp src/data/json.cpp"
    "test_achievements|src/data/achievements.cpp"
    "test_abs_entities|src/data/abs_entities.cpp src/data/json.cpp"
    "test_keypad_mapping|src/platform/keypad.cpp"
    "test_fbdev_geometry|src/platform/fbdev.cpp"
    "test_evdev_keys|src/platform/evdev_keys.cpp"
    "test_cover_accent|src/theme/cover_accent.cpp src/theme/presets.cpp src/theme/rgb.cpp"
    "test_tonal_palette|src/theme/tonal_palette.cpp src/theme/color_scheme.cpp src/theme/rgb.cpp src/theme/cover_accent.cpp"
    "test_time_stretch|src/audio/time_stretch.cpp src/audio/audio_dsp.cpp"
    "test_listening_stats|src/data/listening_stats.cpp"
    "test_app_persistence|src/data/app_persistence.cpp src/data/json.cpp"
)

fail=0
for entry in "${TESTS[@]}"; do
    name=${entry%%|*}
    sources=${entry#*|}
    extra=""
    if [[ "$name" == "test_evdev_keys" ]]; then
        # The test includes LVGL's headers, so the same config path the app
        # build uses has to be given to the compiler.
        extra="$LVGL_INC -DLV_CONF_PATH=\"$PWD/src/config/lv_conf.h\""
    fi
    # shellcheck disable=SC2086
    if ! g++ -std=c++17 -Isrc -Isrc/platform -Isrc/app -Isrc/data $extra tests/$name.cpp $sources \
            -o "$BUILD/$name" 2>"$BUILD/$name.log"; then
        echo "BUILD FAIL $name"
        tail -5 "$BUILD/$name.log"
        fail=1
        continue
    fi
    if ! "$BUILD/$name" >"$BUILD/$name.out" 2>&1; then
        echo "FAIL $name"
        tail -10 "$BUILD/$name.out"
        fail=1
        continue
    fi
    echo "pass $name"
done

exit $fail
