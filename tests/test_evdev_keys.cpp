// Host test for the evdev keycode translation.
//
// The Cardputer Zero keypad reports the Fn layer already resolved, so the
// arrows, Enter, Space and the letters arrive as their own keycodes. A key
// the reader presses must reach the application, so the translation has to
// cover the whole keypad.

#include "platform/evdev_keys.h"
#include "platform/special_keys.h"

#include <cassert>
#include <cstdio>

#include <linux/input-event-codes.h>
#include <lvgl.h>

int main() {
    using az::platform::map_evdev_key;

    // The navigation keys.
    assert(map_evdev_key(KEY_UP) == LV_KEY_UP);
    assert(map_evdev_key(KEY_DOWN) == LV_KEY_DOWN);
    assert(map_evdev_key(KEY_LEFT) == LV_KEY_LEFT);
    assert(map_evdev_key(KEY_RIGHT) == LV_KEY_RIGHT);
    assert(map_evdev_key(KEY_ESC) == LV_KEY_ESC);
    assert(map_evdev_key(KEY_ENTER) == LV_KEY_ENTER);
    assert(map_evdev_key(KEY_KPENTER) == LV_KEY_ENTER);
    assert(map_evdev_key(KEY_SPACE) == ' ');
    assert(map_evdev_key(KEY_TAB) == LV_KEY_NEXT);
    assert(map_evdev_key(KEY_NEXT) == LV_KEY_NEXT);
    assert(map_evdev_key(KEY_HOME) == LV_KEY_HOME);
    assert(map_evdev_key(KEY_END) == LV_KEY_END);
    assert(map_evdev_key(KEY_BACKSPACE) == LV_KEY_BACKSPACE);
    assert(map_evdev_key(KEY_DELETE) == LV_KEY_DEL);

    // The letters. The application uses them as shortcuts.
    assert(map_evdev_key(KEY_A) == 'a');
    assert(map_evdev_key(KEY_D) == 'd');
    assert(map_evdev_key(KEY_Q) == 'q');
    assert(map_evdev_key(KEY_S) == 's');
    assert(map_evdev_key(KEY_Z) == 'z');

    // The digits.
    assert(map_evdev_key(KEY_1) == '1');
    assert(map_evdev_key(KEY_5) == '5');
    assert(map_evdev_key(KEY_9) == '9');
    assert(map_evdev_key(KEY_0) == '0');
    assert(map_evdev_key(KEY_KP0) == '0');
    assert(map_evdev_key(KEY_KP5) == '5');

    // The Fn layer. The driver resolves it into these codes, so they arrive
    // like any other key and the application has to make sense of them.
    assert(map_evdev_key(KEY_PLAYPAUSE) == ' ');
    assert(map_evdev_key(KEY_NEXTSONG) == platform::kKeyNextTrack);
    assert(map_evdev_key(KEY_PREVIOUSSONG) == platform::kKeyPrevTrack);

    // A key the keypad never reports has no meaning.
    assert(map_evdev_key(KEY_LEFTCTRL) == 0);
    assert(map_evdev_key(KEY_CAPSLOCK) == 0);

    std::printf("PASS test_evdev_keys\n");
    return 0;
}
