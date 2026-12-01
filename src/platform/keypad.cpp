#include "keypad.h"

#include <fcntl.h>
#include <unistd.h>

#include <linux/input.h>
#include <linux/input-event-codes.h>

#include <cctype>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <string>

namespace az::platform {
namespace {

// Number of raw evdev records kept between two reads.
constexpr size_t kQueueSize = 32;

bool contains_case_insensitive(const std::string& haystack, const char* needle) {
    const size_t n = std::strlen(needle);
    if (n == 0 || haystack.size() < n) {
        return false;
    }
    for (size_t i = 0; i + n <= haystack.size(); ++i) {
        size_t j = 0;
        while (j < n &&
               std::tolower(static_cast<unsigned char>(haystack[i + j])) ==
                   std::tolower(static_cast<unsigned char>(needle[j]))) {
            ++j;
        }
        if (j == n) {
            return true;
        }
    }
    return false;
}

// US layout: the shifted variant of a character produced by a key.
char shifted_char(char c) {
    if (c >= 'a' && c <= 'z') {
        return static_cast<char>(c - 'a' + 'A');
    }
    switch (c) {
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
        default: return c;
    }
}

} // namespace

Action map_keycode(uint16_t code, char* out_char) {
    if (out_char) {
        *out_char = '\0';
    }
    switch (code) {
        case KEY_UP: return Action::Up;
        case KEY_DOWN: return Action::Down;
        case KEY_LEFT: return Action::Left;
        case KEY_RIGHT: return Action::Right;
        case KEY_ENTER:
        case KEY_KPENTER: return Action::Enter;
        case KEY_ESC: return Action::Back;
        case KEY_BACKSPACE:
            if (out_char) *out_char = '\b';
            return Action::Back;
        case KEY_DELETE:
            if (out_char) *out_char = '\x7f';
            return Action::Back;
        case KEY_SPACE: return Action::Space;
        case KEY_TAB: return Action::Tab;
        case KEY_HOME: return Action::Home;
        case KEY_PAGEUP: return Action::PageUp;
        case KEY_PAGEDOWN: return Action::PageDown;
        case KEY_PLAYPAUSE: return Action::PlayPause;
        case KEY_NEXTSONG: return Action::NextTrack;
        case KEY_PREVIOUSSONG: return Action::PrevTrack;
        case KEY_MUTE: return Action::Mute;
        case KEY_VOLUMEUP: return Action::VolumeUp;
        case KEY_VOLUMEDOWN: return Action::VolumeDown;
        case KEY_F1:
        case KEY_F2:
        case KEY_F3:
        case KEY_F4:
        case KEY_F5:
        case KEY_F6:
        case KEY_F7:
        case KEY_F8:
        case KEY_F9:
        case KEY_F10:
            // KEY_F1..KEY_F10 are contiguous; KEY_F11/KEY_F12 are not.
            return static_cast<Action>(static_cast<int>(Action::F1) + (code - KEY_F1));
        case KEY_F11: return Action::F11;
        case KEY_F12: return Action::F12;
        default: break;
    }

    // The letter keycodes are scattered over the range 16..50, they are not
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
    if (letter != '\0') {
        if (out_char) *out_char = letter;
        return Action::Char;
    }
    // KEY_1..KEY_9 and KEY_0 are two separate ranges in the kernel header.
    if (code >= KEY_1 && code <= KEY_9) {
        if (out_char) *out_char = static_cast<char>('1' + (code - KEY_1));
        return Action::Char;
    }
    if (code == KEY_0) {
        if (out_char) *out_char = '0';
        return Action::Char;
    }
    // The numeric keypad codes descend along the pad, they are not contiguous.
    char keypad_digit = '\0';
    switch (code) {
        case KEY_KP0: keypad_digit = '0'; break;
        case KEY_KP1: keypad_digit = '1'; break;
        case KEY_KP2: keypad_digit = '2'; break;
        case KEY_KP3: keypad_digit = '3'; break;
        case KEY_KP4: keypad_digit = '4'; break;
        case KEY_KP5: keypad_digit = '5'; break;
        case KEY_KP6: keypad_digit = '6'; break;
        case KEY_KP7: keypad_digit = '7'; break;
        case KEY_KP8: keypad_digit = '8'; break;
        case KEY_KP9: keypad_digit = '9'; break;
        default: break;
    }
    if (keypad_digit != '\0') {
        if (out_char) *out_char = keypad_digit;
        return Action::Char;
    }

    char punct = '\0';
    switch (code) {
        case KEY_MINUS: punct = '-'; break;
        case KEY_EQUAL: punct = '='; break;
        case KEY_LEFTBRACE: punct = '['; break;
        case KEY_RIGHTBRACE: punct = ']'; break;
        case KEY_BACKSLASH: punct = '\\'; break;
        case KEY_SEMICOLON: punct = ';'; break;
        case KEY_APOSTROPHE: punct = '\''; break;
        case KEY_GRAVE: punct = '`'; break;
        case KEY_COMMA: punct = ','; break;
        case KEY_DOT: punct = '.'; break;
        case KEY_SLASH: punct = '/'; break;
        case KEY_KPDOT: punct = '.'; break;
        case KEY_KPMINUS: punct = '-'; break;
        case KEY_KPPLUS: punct = '+'; break;
        case KEY_KPASTERISK: punct = '*'; break;
        case KEY_KPSLASH: punct = '/'; break;
        default: return Action::None;
    }
    if (out_char) *out_char = punct;
    return Action::Char;
}

std::string find_keypad_event_node(const char* proc_devices_path) {
    if (!proc_devices_path || !*proc_devices_path) {
        return std::string();
    }
    std::ifstream listing(proc_devices_path);
    if (!listing.is_open()) {
        return std::string();
    }

    bool candidate = false;
    std::string line;
    while (std::getline(listing, line)) {
        if (line.compare(0, 2, "N:") == 0) {
            // A new device block starts: only the tca8418c one interests us.
            candidate = contains_case_insensitive(line, "tca8418c");
        } else if (line.compare(0, 2, "H:") == 0 && candidate) {
            const std::string::size_type handlers = line.find("Handlers=");
            if (handlers == std::string::npos) {
                continue;
            }
            std::string value = line.substr(handlers + 9);
            // The value is a space separated list: "event3 js0".
            const std::string::size_type space = value.find(' ');
            if (space != std::string::npos) {
                value = value.substr(0, space);
            }
            if (value.compare(0, 5, "event") == 0 && value.size() > 5) {
                return "/dev/input/" + value;
            }
        }
    }
    return std::string();
}

std::string resolve_input_device_path(const char* explicit_path,
                                      const char* proc_devices_path,
                                      const char* fallback_path) {
    if (explicit_path && *explicit_path) {
        return std::string(explicit_path);
    }
    const std::string node = find_keypad_event_node(proc_devices_path);
    if (!node.empty()) {
        return node;
    }
    if (fallback_path && *fallback_path) {
        return std::string(fallback_path);
    }
    return std::string();
}

struct Keypad::Impl {
    int fd = -1;
    std::string path;
    bool shift = false;
    bool caps = false;
    struct input_event queue[kQueueSize];
    size_t head = 0;
    size_t count = 0;
};

Keypad::Keypad() : impl_(new Impl()) {}

Keypad::~Keypad() {
    close();
}

bool Keypad::is_open() const {
    return impl_ && impl_->fd >= 0;
}

const std::string& Keypad::device_path() const {
    return impl_->path;
}

bool Keypad::open(const char* path, std::string* error) {
    close();

    std::string target = (path && *path) ? std::string(path) : resolve_input_device_path();
    if (target.empty()) {
        if (error) *error = "no keypad input device found";
        return false;
    }

    // Read-only and non-blocking; the node is deliberately not grabbed because
    // the launcher shares it.
    const int fd = ::open(target.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        if (error) {
            *error = std::string("open ") + target + ": " + std::strerror(errno);
        }
        return false;
    }

    impl_->fd = fd;
    impl_->path = target;
    impl_->shift = false;
    impl_->caps = false;
    impl_->head = 0;
    impl_->count = 0;
    if (error) error->clear();
    return true;
}

void Keypad::close() {
    if (impl_ && impl_->fd >= 0) {
        ::close(impl_->fd);
        impl_->fd = -1;
    }
    if (impl_) {
        impl_->path.clear();
        impl_->shift = false;
        impl_->caps = false;
        impl_->head = 0;
        impl_->count = 0;
    }
}

bool Keypad::poll(KeyEvent* out) {
    if (!out || !impl_ || impl_->fd < 0) {
        return false;
    }

    while (true) {
        if (impl_->count == 0) {
            const ssize_t bytes =
                ::read(impl_->fd, impl_->queue, sizeof(impl_->queue));
            if (bytes <= 0) {
                // EAGAIN: nothing pending. Errors are reported as "no event".
                return false;
            }
            impl_->head = 0;
            impl_->count = static_cast<size_t>(bytes) / sizeof(struct input_event);
            if (impl_->count == 0) {
                return false;
            }
        }

        const struct input_event ev = impl_->queue[impl_->head];
        impl_->head = (impl_->head + 1) % kQueueSize;
        --impl_->count;

        if (ev.type != EV_KEY) {
            continue;   // SYN and friends carry no action
        }

        switch (ev.code) {
            case KEY_LEFTSHIFT:
            case KEY_RIGHTSHIFT:
                impl_->shift = (ev.value != 0);
                continue;   // modifiers are state, not actions
            case KEY_CAPSLOCK:
                if (ev.value == 1) {
                    impl_->caps = !impl_->caps;
                }
                continue;
            default:
                break;
        }

        char ch = '\0';
        const Action action = map_keycode(ev.code, &ch);
        if (action == Action::None) {
            continue;   // unmapped key: nothing for the application to do
        }

        out->action = action;
        out->ch = ch;
        out->pressed = (ev.value != 0);
        // value == 2 is auto-repeat: honour it for scrolling, ignore it for
        // activation (the application layer decides).
        out->repeat = (ev.value == 2);
        if (out->pressed && out->action == Action::Char &&
            (impl_->shift != impl_->caps)) {
            // Shift alone gives the shifted symbol, caps lock only affects
            // letters, and shift+caps cancel each other out.
            if (impl_->shift || (out->ch >= 'a' && out->ch <= 'z')) {
                out->ch = shifted_char(out->ch);
            }
        }
        return true;
    }
}

} // namespace az::platform
