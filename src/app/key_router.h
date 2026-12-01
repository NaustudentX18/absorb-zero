#pragma once

#include "keypad.h"

namespace az::app {

enum class RoutedKey { Up, Down, Left, Right, Enter, Back, Space, Tab, PageUp, PageDown, Char, None };

RoutedKey route_key(az::platform::Action action, char ch, bool text_field_focused);

}  // namespace az::app
