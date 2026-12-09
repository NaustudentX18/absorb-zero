#pragma once

#include "keypad.h"

namespace az::app {

enum class RoutedKey {
    Up, Down, Left, Right, Enter, Back, Backspace, Delete, Space, Tab, PageUp, PageDown,
    Home, End, Fn1, Fn2, Fn3, Fn4, Fn5, Fn6,
    Char, None, NextTrack, PrevTrack, PlayPause, Mute, VolumeUp, VolumeDown
};

RoutedKey route_key(az::platform::Action action, char ch, bool text_field_focused);

}  // namespace az::app
