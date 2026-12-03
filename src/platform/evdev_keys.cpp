// The Linux evdev keycode to LVGL key translation.
//
// The Cardputer Zero keypad is a tca8418c matrix keyboard. Its driver reports
// the Fn layer already resolved, so the arrow keys, Enter, Space and the
// letters arrive as their own keycodes.
//
// The navigation keys follow LVGL's own evdev driver, so a key behaves the
// same here as it does in any other LVGL application. The letters and the
// digits are passed through as their character, because the application uses
// them as shortcuts. A key the keypad never reports has no meaning.

#include "evdev_keys.h"

#include "special_keys.h"

#include <lvgl.h>

#include <linux/input-event-codes.h>

namespace az::platform {

uint32_t map_evdev_key(uint16_t code) {
    switch (code) {
        case KEY_UP: return LV_KEY_UP;
        case KEY_DOWN: return LV_KEY_DOWN;
        case KEY_LEFT: return LV_KEY_LEFT;
        case KEY_RIGHT: return LV_KEY_RIGHT;
        case KEY_ESC: return LV_KEY_ESC;
        case KEY_DELETE: return LV_KEY_DEL;
        case KEY_BACKSPACE: return LV_KEY_BACKSPACE;
        case KEY_ENTER:
        case KEY_KPENTER: return LV_KEY_ENTER;
        case KEY_NEXT:
        case KEY_TAB: return LV_KEY_NEXT;
        case KEY_PREVIOUS: return LV_KEY_PREV;
        case KEY_HOME: return LV_KEY_HOME;
        case KEY_END: return LV_KEY_END;
        case KEY_SPACE: return ' ';
        case KEY_SYSRQ: return ::platform::kKeyPrintScreen;
        case KEY_HELP: return ::platform::kKeyHelp;
        // The keypad driver resolves the Fn layer into these codes, so they
        // arrive like any other key. The play/pause key plays and pauses; the
        // track keys move between chapters, which is what they mean for an
        // audiobook.
        case KEY_PLAYPAUSE: return ' ';
        case KEY_NEXTSONG: return ::platform::kKeyNextTrack;
        case KEY_PREVIOUSSONG: return ::platform::kKeyPrevTrack;
        default: break;
    }

    // The letters are scattered over the range 30..48, they are not
    // contiguous, so they need an explicit table.
    char letter = '\0';
    switch (code) {
        case KEY_A: letter = 'a'; break;
        case KEY_B: letter = 'b'; break;
        case KEY_C: letter = 'c'; break;
        case KEY_D: letter = 'd'; break;
        case KEY_E: letter = 'e'; break;
        case KEY_F: letter = 'f'; break;
        case KEY_G: letter = 'g'; break;
        case KEY_H: letter = 'h'; break;
        case KEY_I: letter = 'i'; break;
        case KEY_J: letter = 'j'; break;
        case KEY_K: letter = 'k'; break;
        case KEY_L: letter = 'l'; break;
        case KEY_M: letter = 'm'; break;
        case KEY_N: letter = 'n'; break;
        case KEY_O: letter = 'o'; break;
        case KEY_P: letter = 'p'; break;
        case KEY_Q: letter = 'q'; break;
        case KEY_R: letter = 'r'; break;
        case KEY_S: letter = 's'; break;
        case KEY_T: letter = 't'; break;
        case KEY_U: letter = 'u'; break;
        case KEY_V: letter = 'v'; break;
        case KEY_W: letter = 'w'; break;
        case KEY_X: letter = 'x'; break;
        case KEY_Y: letter = 'y'; break;
        case KEY_Z: letter = 'z'; break;
        default: break;
    }
    if (letter != '\0') return static_cast<uint32_t>(letter);

    // The digits are two separate ranges in the kernel header.
    if (code >= KEY_1 && code <= KEY_9) {
        return static_cast<uint32_t>('1' + (code - KEY_1));
    }
    if (code == KEY_0) return static_cast<uint32_t>('0');

    // The numeric keypad codes are scattered over the range 71..83, they are
    // not contiguous, so they need an explicit table.
    char pad_digit = '\0';
    switch (code) {
        case KEY_KP0: pad_digit = '0'; break;
        case KEY_KP1: pad_digit = '1'; break;
        case KEY_KP2: pad_digit = '2'; break;
        case KEY_KP3: pad_digit = '3'; break;
        case KEY_KP4: pad_digit = '4'; break;
        case KEY_KP5: pad_digit = '5'; break;
        case KEY_KP6: pad_digit = '6'; break;
        case KEY_KP7: pad_digit = '7'; break;
        case KEY_KP8: pad_digit = '8'; break;
        case KEY_KP9: pad_digit = '9'; break;
        default: break;
    }
    if (pad_digit != '\0') return static_cast<uint32_t>(pad_digit);

    return 0;
}

}  // namespace az::platform
