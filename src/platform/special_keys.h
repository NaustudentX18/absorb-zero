#pragma once

// The keys the shell handles that LVGL has no code for.
//
// The Cardputer Zero keypad reports a print-screen and a help key. LVGL does
// not know them, so the platform gives them codes of its own, above every
// code LVGL uses. They live in their own header because the evdev key
// translation needs them, and the input header pulls in the display drivers.

#include <cstdint>

namespace platform {

constexpr uint32_t kSpecialKeyBase = 0x200000U;
constexpr uint32_t kKeyPrintScreen = kSpecialKeyBase | 18U;
constexpr uint32_t kKeyHelp = kSpecialKeyBase | 19U;
// The keypad's next and previous track keys. LVGL has no code for them, and
// for an audiobook they mean the next and the previous chapter.
constexpr uint32_t kKeyNextTrack = kSpecialKeyBase | 20U;
constexpr uint32_t kKeyPrevTrack = kSpecialKeyBase | 21U;

}  // namespace platform
