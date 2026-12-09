// Host unit test for the evdev keypad mapping and device-path resolution.
//
//   g++ -std=c++17 -Isrc tests/test_keypad_mapping.cpp src/platform/keypad.cpp -o /tmp/t_kp && /tmp/t_kp
//
// No framework: plain asserts, exit code 0 means everything passed.

#include "platform/keypad.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cassert>
#include <cstdio>
#include <fstream>
#include <string>

#include <linux/input.h>
#include <linux/input-event-codes.h>

namespace {

using sc::platform::Action;
using sc::platform::KeyEvent;

void test_navigation_actions() {
    char c = '\0';
    // Direct arrow keys: the driver resolves the Fn layer into KEY_UP..KEY_RIGHT
    // and the F/X/Z/C cluster reports the same codes.
    assert(sc::platform::map_keycode(KEY_UP, &c) == Action::Up);
    assert(sc::platform::map_keycode(KEY_DOWN, &c) == Action::Down);
    assert(sc::platform::map_keycode(KEY_LEFT, &c) == Action::Left);
    assert(sc::platform::map_keycode(KEY_RIGHT, &c) == Action::Right);

    // Fn-resolved codes - there is no KEY_FN at all.
    assert(sc::platform::map_keycode(KEY_F1, &c) == Action::F1);
    assert(sc::platform::map_keycode(KEY_F12, &c) == Action::F12);
    assert(sc::platform::map_keycode(KEY_F2, &c) == Action::F2);
    assert(sc::platform::map_keycode(KEY_F6, &c) == Action::F6);
    assert(sc::platform::map_keycode(KEY_PLAYPAUSE, &c) == Action::PlayPause);
    assert(sc::platform::map_keycode(KEY_NEXTSONG, &c) == Action::NextTrack);
    assert(sc::platform::map_keycode(KEY_PREVIOUSSONG, &c) == Action::PrevTrack);
    assert(sc::platform::map_keycode(KEY_MUTE, &c) == Action::Mute);
    assert(sc::platform::map_keycode(KEY_VOLUMEUP, &c) == Action::VolumeUp);
    assert(sc::platform::map_keycode(KEY_VOLUMEDOWN, &c) == Action::VolumeDown);

    // Basics
    assert(sc::platform::map_keycode(KEY_ENTER, &c) == Action::Enter);
    assert(sc::platform::map_keycode(KEY_KPENTER, &c) == Action::Enter);
    assert(sc::platform::map_keycode(KEY_ESC, &c) == Action::Back);
    assert(sc::platform::map_keycode(KEY_SPACE, &c) == Action::Space);
    assert(sc::platform::map_keycode(KEY_TAB, &c) == Action::Tab);
    assert(sc::platform::map_keycode(KEY_HOME, &c) == Action::Home);
    assert(sc::platform::map_keycode(KEY_PAGEUP, &c) == Action::PageUp);
    assert(sc::platform::map_keycode(KEY_PAGEDOWN, &c) == Action::PageDown);
}

void test_characters() {
    char c = '\0';
    // Letters arrive as characters.
    assert(sc::platform::map_keycode(KEY_A, &c) == Action::Char);
    assert(c == 'a');
    assert(sc::platform::map_keycode(KEY_Z, &c) == Action::Char);
    assert(c == 'z');
    // F/X/Z/C are reported as characters here; the application layer rewrites
    // them to Up/Down/Left/Right when no text field has focus (G6).
    assert(sc::platform::map_keycode(KEY_F, &c) == Action::Char);
    assert(c == 'f');
    assert(sc::platform::map_keycode(KEY_X, &c) == Action::Char);
    assert(c == 'x');
    assert(sc::platform::map_keycode(KEY_C, &c) == Action::Char);
    assert(c == 'c');

    // Digits: 0 and 1..9 are separate ranges in the kernel header.
    assert(sc::platform::map_keycode(KEY_0, &c) == Action::Char);
    assert(c == '0');
    assert(sc::platform::map_keycode(KEY_1, &c) == Action::Char);
    assert(c == '1');
    assert(sc::platform::map_keycode(KEY_9, &c) == Action::Char);
    assert(c == '9');

    // Numeric keypad.
    assert(sc::platform::map_keycode(KEY_KP0, &c) == Action::Char);
    assert(c == '0');
    assert(sc::platform::map_keycode(KEY_KP7, &c) == Action::Char);
    assert(c == '7');

    // Punctuation.
    assert(sc::platform::map_keycode(KEY_COMMA, &c) == Action::Char);
    assert(c == ',');
    assert(sc::platform::map_keycode(KEY_DOT, &c) == Action::Char);
    assert(c == '.');
    assert(sc::platform::map_keycode(KEY_MINUS, &c) == Action::Char);
    assert(c == '-');
    assert(sc::platform::map_keycode(KEY_SLASH, &c) == Action::Char);
    assert(c == '/');
    assert(sc::platform::map_keycode(KEY_EQUAL, &c) == Action::Char);
    assert(c == '=');
    assert(sc::platform::map_keycode(KEY_LEFTBRACE, &c) == Action::Char);
    assert(c == '[');
    assert(sc::platform::map_keycode(KEY_RIGHTBRACE, &c) == Action::Char);
    assert(c == ']');
    assert(sc::platform::map_keycode(KEY_BACKSLASH, &c) == Action::Char);
    assert(c == '\\');
    assert(sc::platform::map_keycode(KEY_SEMICOLON, &c) == Action::Char);
    assert(c == ';');
    assert(sc::platform::map_keycode(KEY_APOSTROPHE, &c) == Action::Char);
    assert(c == '\'');
    assert(sc::platform::map_keycode(KEY_GRAVE, &c) == Action::Char);
    assert(c == '`');
    assert(sc::platform::map_keycode(KEY_KPDOT, &c) == Action::Char);
    assert(c == '.');
}

void test_unknown_and_modifier_keys() {
    char c = 'x';
    // Unknown codes map to None and clear the output character.
    assert(sc::platform::map_keycode(0xffff, &c) == Action::None);
    assert(c == '\0');
    // Modifiers carry no action of their own.
    assert(sc::platform::map_keycode(KEY_LEFTSHIFT, &c) == Action::None);
    assert(sc::platform::map_keycode(KEY_LEFTCTRL, &c) == Action::None);
    assert(sc::platform::map_keycode(KEY_CAPSLOCK, &c) == Action::None);
    // The Fn key is never branched on: it is not a modifier we track.
    assert(sc::platform::map_keycode(KEY_FN, &c) == Action::None);
    // A null output pointer is allowed.
    assert(sc::platform::map_keycode(KEY_A, nullptr) == Action::Char);
}

void test_device_path_resolution() {
    const char* fixture = "/tmp/az_keypad_proc_devices.txt";
    {
        std::ofstream f(fixture);
        assert(f.good());
        f << "I: Bus=0018 Vendor=0000 Product=0000 Version=0000\n"
             "N: Name=\"atkbd serio0\"\n"
             "H: Handlers=event1 js0\n"
             "B: EV=120013\n"
             "\n"
             "I: Bus=0018 Vendor=0000 Product=0000 Version=0000\n"
             "N: Name=\"tca8418c keypad\"\n"
             "P: Phys=platform-3f804000.i2c\n"
             "H: Handlers=event3 js1\n"
             "B: EV=120013\n";
    }

    // The tca8418c block resolves to its event node.
    assert(sc::platform::find_keypad_event_node(fixture) == "/dev/input/event3");

    // An explicit path always wins.
    assert(sc::platform::resolve_input_device_path("/dev/input/event9", fixture) ==
           "/dev/input/event9");
    // Without an explicit path the scan wins.
    assert(sc::platform::resolve_input_device_path(nullptr, fixture) ==
           "/dev/input/event3");
    // An empty explicit path is not an explicit path.
    assert(sc::platform::resolve_input_device_path("", fixture) == "/dev/input/event3");

    // No tca8418c entry: fall back to the by-path name.
    const char* no_keypad = "/tmp/az_keypad_proc_devices_none.txt";
    {
        std::ofstream f(no_keypad);
        assert(f.good());
        f << "I: Bus=0018 Vendor=0000 Product=0000 Version=0000\n"
             "N: Name=\"atkbd serio0\"\n"
             "H: Handlers=event1 js0\n";
    }
    assert(sc::platform::find_keypad_event_node(no_keypad).empty());
    assert(sc::platform::resolve_input_device_path(nullptr, no_keypad) ==
           sc::platform::kFallbackKeypadDevice);

    // A missing proc file also falls back rather than failing.
    assert(sc::platform::resolve_input_device_path(nullptr, "/tmp/sc_no_such_proc_file") ==
           sc::platform::kFallbackKeypadDevice);
    std::remove(fixture);
    std::remove(no_keypad);
}

void test_keypad_open_failure() {
    sc::platform::Keypad keypad;
    assert(!keypad.is_open());
    std::string error;
    assert(!keypad.open("/dev/shelfcast-no-such-device", &error));
    assert(!error.empty());
    assert(!keypad.is_open());
    // Polling a closed keypad is harmless.
    KeyEvent ev;
    assert(!keypad.poll(&ev));
}

void test_poll_reads_evdev_records() {
    // A FIFO stands in for the evdev node: the same read() path is exercised.
    const char* fifo = "/tmp/az_keypad_fifo";
    std::remove(fifo);
    assert(mkfifo(fifo, 0600) == 0);

    sc::platform::Keypad keypad;
    std::string error;
    assert(keypad.open(fifo, &error));
    assert(keypad.is_open());
    assert(keypad.device_path() == fifo);

    const int writer = ::open(fifo, O_WRONLY);
    assert(writer >= 0);

    const auto send = [writer](uint16_t type, uint16_t code, int32_t value) {
        struct input_event ev = {};
        ev.type = type;
        ev.code = code;
        ev.value = value;
        assert(write(writer, &ev, sizeof(ev)) == static_cast<ssize_t>(sizeof(ev)));
    };

    KeyEvent ev;
    // Nothing pending yet.
    assert(!keypad.poll(&ev));

    // Press, auto-repeat and release of the same key.
    send(EV_KEY, KEY_UP, 1);
    assert(keypad.poll(&ev));
    assert(ev.action == Action::Up);
    assert(ev.pressed);
    assert(!ev.repeat);

    send(EV_KEY, KEY_UP, 2);
    assert(keypad.poll(&ev));
    assert(ev.action == Action::Up);
    assert(ev.repeat);

    send(EV_KEY, KEY_UP, 0);
    assert(keypad.poll(&ev));
    assert(ev.action == Action::Up);
    assert(!ev.pressed);
    assert(!ev.repeat);

    // SYN records are skipped, the key after them is still delivered.
    send(EV_SYN, SYN_REPORT, 0);
    send(EV_KEY, KEY_ENTER, 1);
    assert(keypad.poll(&ev));
    assert(ev.action == Action::Enter);

    // Shift makes the following letters upper case.
    send(EV_KEY, KEY_LEFTSHIFT, 1);
    send(EV_KEY, KEY_A, 1);
    assert(keypad.poll(&ev));
    assert(ev.action == Action::Char);
    assert(ev.ch == 'A');
    send(EV_KEY, KEY_LEFTSHIFT, 0);

    // Modifiers produce no event of their own.
    send(EV_KEY, KEY_CAPSLOCK, 1);
    assert(!keypad.poll(&ev));

    ::close(writer);
    keypad.close();
    assert(!keypad.is_open());
    std::remove(fifo);
}

} // namespace

int main() {
    test_navigation_actions();
    test_characters();
    test_unknown_and_modifier_keys();
    test_device_path_resolution();
    test_keypad_open_failure();
    test_poll_reads_evdev_records();
    return 0;
}
