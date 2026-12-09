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
namespace {

uint32_t map_common_key(uint16_t code) {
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
        case KEY_PAGEUP: return ::platform::kKeyPageUp;
        case KEY_PAGEDOWN: return ::platform::kKeyPageDown;
        case KEY_SPACE: return ' ';
        case KEY_SYSRQ: return ::platform::kKeyPrintScreen;
        case KEY_HELP: return ::platform::kKeyHelp;
        case KEY_MUTE: return ::platform::kKeyMute;
        case KEY_VOLUMEUP: return ::platform::kKeyVolumeUp;
        case KEY_VOLUMEDOWN: return ::platform::kKeyVolumeDown;
        // The keypad driver resolves the Fn layer into these codes, so they
        // arrive like any other key. The play/pause key plays and pauses; the
        // track keys move between chapters, which is what they mean for an
        // audiobook.
        case KEY_PLAYPAUSE: return ::platform::kKeyPlayPause;
        case KEY_NEXTSONG: return ::platform::kKeyNextTrack;
        case KEY_PREVIOUSSONG: return ::platform::kKeyPrevTrack;
        case KEY_F1: return ::platform::kKeyF1;
        case KEY_F2: return ::platform::kKeyF2;
        case KEY_F3: return ::platform::kKeyF3;
        case KEY_F4: return ::platform::kKeyF4;
        case KEY_F5: return ::platform::kKeyF5;
        case KEY_F6: return ::platform::kKeyF6;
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

    return 0;
}

uint32_t apply_shift(uint32_t ch) {
    if (ch >= 'a' && ch <= 'z') {
        return ch - 'a' + 'A';
    }
    switch (ch) {
        case '1': return '!';
        case '2': return '@';
        case '3': return '#';
        case '4': return '$';
        case '5': return '%';
        case '6': return '^';
        case '7': return '&';
        case '8': return '*';
        case '9': return '(';
        case '0': return ')';
        case '-': return '_';
        case '=': return '+';
        case '[': return '{';
        case ']': return '}';
        case '\\': return '|';
        case ';': return ':';
        case '\'': return '"';
        case ',': return '<';
        case '.': return '>';
        case '/': return '?';
        case '`': return '~';
        default: return ch;
    }
}

}  // namespace

uint32_t map_evdev_key(uint16_t code) {
    if (const uint32_t common = map_common_key(code)) {
        return common;
    }

    // Standard US keyboard punctuation.
    switch (code) {
        case KEY_MINUS: return '-';
        case KEY_EQUAL: return '=';
        case KEY_LEFTBRACE: return '[';
        case KEY_RIGHTBRACE: return ']';
        case KEY_BACKSLASH: return '\\';
        case KEY_SEMICOLON: return ';';
        case KEY_APOSTROPHE: return '\'';
        case KEY_GRAVE: return '`';
        case KEY_COMMA: return ',';
        case KEY_DOT: return '.';
        case KEY_SLASH: return '/';
        case KEY_KPDOT: return '.';
        case KEY_KPMINUS: return '-';
        case KEY_KPPLUS: return '+';
        case KEY_KPASTERISK: return '*';
        case KEY_KPSLASH: return '/';
        default: break;
    }

    // The numeric keypad codes are scattered over the range 71..83, they are
    // not contiguous, so they need an explicit table.
    switch (code) {
        case KEY_KP0: return '0';
        case KEY_KP1: return '1';
        case KEY_KP2: return '2';
        case KEY_KP3: return '3';
        case KEY_KP4: return '4';
        case KEY_KP5: return '5';
        case KEY_KP6: return '6';
        case KEY_KP7: return '7';
        case KEY_KP8: return '8';
        case KEY_KP9: return '9';
        default: break;
    }

    return 0;
}

uint32_t map_tca8418_key(uint16_t code, bool shift_held) {
    // Official 32-symbol Linux event codes emitted by tca8418_keypad_m5stack.ko
    // (/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map). Must be checked
    // before KEY_KP* because several codes overlap kernel keypad numbers.
    switch (code) {
        case 26: return '!';
        case 27: return '@';
        case 39: return '#';
        case 40: return '$';
        case 41: return '%';
        case 43: return '^';
        case 51: return '&';
        case 52: return '*';
        case 53: return '(';
        case 94: return ')';
        case 55: return '~';
        case 69: return '`';
        case 70: return '_';
        case 71: return '-';
        case 72: return '+';
        case 73: return '=';
        case 74: return '[';
        case 75: return ']';
        case 76: return '{';
        case 77: return '}';
        case 79: return ';';
        case 80: return ':';
        case 81: return '\'';
        case 82: return '"';
        case 83: return '<';
        case 85: return '>';
        case 86: return '\\';
        case 89: return '|';
        case 90: return ',';
        case 91: return '.';
        case 92: return '/';
        case 93: return '?';
        default: break;
    }

    if (const uint32_t common = map_common_key(code)) {
        if (shift_held && common >= 32 && common < 127) {
            return apply_shift(common);
        }
        return common;
    }
    return 0;
}

}  // namespace az::platform
