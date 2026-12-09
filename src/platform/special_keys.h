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
constexpr uint32_t kKeyPageUp = kSpecialKeyBase | 22U;
constexpr uint32_t kKeyPageDown = kSpecialKeyBase | 23U;
constexpr uint32_t kKeyMute = kSpecialKeyBase | 24U;
constexpr uint32_t kKeyVolumeUp = kSpecialKeyBase | 25U;
constexpr uint32_t kKeyVolumeDown = kSpecialKeyBase | 26U;
constexpr uint32_t kKeyPlayPause = kSpecialKeyBase | 27U;
constexpr uint32_t kKeyF1 = kSpecialKeyBase | 28U;
constexpr uint32_t kKeyF2 = kSpecialKeyBase | 29U;
constexpr uint32_t kKeyF3 = kSpecialKeyBase | 30U;
constexpr uint32_t kKeyF4 = kSpecialKeyBase | 31U;
constexpr uint32_t kKeyF5 = kSpecialKeyBase | 32U;
constexpr uint32_t kKeyF6 = kSpecialKeyBase | 33U;

}  // namespace platform
