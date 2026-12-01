#pragma once

// Evdev keypad input for the Cardputer Zero.
//
// The TCA8418 keypad driver pre-resolves the Fn layer into distinct keycodes
// (KEY_F1..KEY_F12, KEY_UP/DOWN/LEFT/RIGHT, KEY_PLAYPAUSE, ...), so there is no
// KEY_FN to branch on. The mapping layer below therefore maps keycodes to
// actions directly and stays free of any Fn-modifier state.

#include <cstdint>
#include <memory>
#include <string>

namespace az::platform {

enum class Action {
    None, Up, Down, Left, Right, Enter, Back, Space, PageUp, PageDown,
    Tab, Home, PlayPause, PrevTrack, NextTrack, Mute, VolumeUp, VolumeDown,
    Char,       // a literal character arrived
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
};

struct KeyEvent {
    Action action = Action::None;
    char ch = '\0';
    bool pressed = false;
    bool repeat = false;
};

// Maps a Linux keycode to an Action. Pure function - unit tested.
// When the action is Action::Char the produced character is written to
// *out_char (may be null). The character is written for Action::Back as well,
// when the key was a backspace ('\b') or a delete ('\x7f'), so the application
// layer can tell them apart from ESC.
Action map_keycode(uint16_t code, char* out_char);

// Where the kernel lists the input devices, and the by-path node the keypad
// driver creates for the Cardputer Zero.
inline constexpr const char* kProcBusInputDevices = "/proc/bus/input/devices";
inline constexpr const char* kFallbackKeypadDevice =
    "/dev/input/by-path/platform-3f804000.i2c-event";

// Scans a /proc/bus/input/devices listing for the tca8418c keypad and returns
// its event node ("/dev/input/eventN"). Returns an empty string when the
// listing holds no such device.
std::string find_keypad_event_node(const char* proc_devices_path);

// Resolves the device node to open: an explicit path wins, otherwise the
// tca8418c entry of the proc listing is used, otherwise the by-path name.
std::string resolve_input_device_path(const char* explicit_path = nullptr,
                                      const char* proc_devices_path = kProcBusInputDevices,
                                      const char* fallback_path = kFallbackKeypadDevice);

class Keypad {
public:
    Keypad();
    ~Keypad();

    Keypad(const Keypad&) = delete;
    Keypad& operator=(const Keypad&) = delete;

    // Opens the evdev node read-only. The device is never grabbed: the
    // launcher shares the node. A null or empty path triggers
    // resolve_input_device_path().
    bool open(const char* path, std::string* error);
    void close();

    // Reads the available events and hands out the next translated one.
    // Returns false when nothing is pending.
    bool poll(KeyEvent* out);

    bool is_open() const;
    const std::string& device_path() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace az::platform
