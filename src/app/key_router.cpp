#include "key_router.h"

namespace az::app {

RoutedKey route_key(az::platform::Action action, char ch, bool text_field_focused) {
    using az::platform::Action;
    // The keypad's four keys around the space bar act as the arrows on their
    // own, without the Fn modifier (project rule G6). The rewrite happens here
    // rather than in the mapping layer, so that map_keycode stays honest and
    // testable. A text field takes the letters as letters.
    if (!text_field_focused && action == Action::Char) {
        switch (ch) {
            case 'f':
            case 'F':
                return RoutedKey::Up;
            case 'x':
            case 'X':
                return RoutedKey::Down;
            case 'z':
            case 'Z':
                return RoutedKey::Left;
            case 'c':
            case 'C':
                return RoutedKey::Right;
            default:
                break;
        }
    }
    switch (action) {
        case Action::Up: return RoutedKey::Up;
        case Action::Down: return RoutedKey::Down;
        case Action::Left: return RoutedKey::Left;
        case Action::Right: return RoutedKey::Right;
        case Action::Enter: return RoutedKey::Enter;
        case Action::Back:
            // The keypad's delete key arrives as a backspace character, so it
            // is told apart from ESC by the character it carries.
            if (ch == '\x7f') return RoutedKey::Delete;
            if (ch == '\b') return RoutedKey::Backspace;
            return RoutedKey::Back;
        case Action::Space: return RoutedKey::Space;
        case Action::Tab: return RoutedKey::Tab;
        case Action::PageUp: return RoutedKey::PageUp;
        case Action::PageDown: return RoutedKey::PageDown;
        case Action::Home: return RoutedKey::Home;
        case Action::F1: return RoutedKey::Fn1;
        case Action::F2: return RoutedKey::Fn2;
        case Action::F3: return RoutedKey::Fn3;
        case Action::F4: return RoutedKey::Fn4;
        case Action::F5: return RoutedKey::Fn5;
        case Action::F6: return RoutedKey::Fn6;
        case Action::PlayPause: return RoutedKey::PlayPause;
        case Action::PrevTrack: return RoutedKey::PrevTrack;
        case Action::NextTrack: return RoutedKey::NextTrack;
        case Action::Mute: return RoutedKey::Mute;
        case Action::VolumeUp: return RoutedKey::VolumeUp;
        case Action::VolumeDown: return RoutedKey::VolumeDown;
        default: return action == Action::Char ? RoutedKey::Char : RoutedKey::None;
    }
}

}  // namespace az::app
