#include "key_router.h"

namespace az::app {

RoutedKey route_key(az::platform::Action action, char ch, bool text_field_focused) {
    using az::platform::Action;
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
        case Action::Back: return RoutedKey::Back;
        case Action::Space: return RoutedKey::Space;
        case Action::Tab: return RoutedKey::Tab;
        case Action::PageUp: return RoutedKey::PageUp;
        case Action::PageDown: return RoutedKey::PageDown;
        case Action::PlayPause: return RoutedKey::Space;
        case Action::PrevTrack: return RoutedKey::Left;
        case Action::NextTrack: return RoutedKey::Right;
        default: return action == Action::Char ? RoutedKey::Char : RoutedKey::None;
    }
}

}  // namespace az::app
