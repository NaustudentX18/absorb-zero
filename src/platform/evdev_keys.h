#pragma once

// The Linux evdev keycode to LVGL key translation.
//
// The Cardputer Zero keypad is a tca8418c matrix keyboard. Its driver reports
// the Fn layer already resolved, so the arrow keys, Enter, Space and the
// letters arrive as their own keycodes. This header holds the translation so
// it can be unit tested on the host.

#include <cstdint>

namespace sc::platform {

// Translates an evdev keycode into the LVGL key the application sees.
// Returns 0 when the keycode has no meaning for the application.
uint32_t map_evdev_key(uint16_t code);

// Translates an evdev keycode emitted by the CardputerZero TCA8418 keypad
// driver (including its 32-symbol Sym-layer event codes and Shift state).
uint32_t map_tca8418_key(uint16_t code, bool shift_held);

}  // namespace sc::platform
