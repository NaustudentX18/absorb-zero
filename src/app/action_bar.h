#pragma once

// The action bar of a screen: the row of buttons along the bottom that names
// what the screen can do.

#include "shell_state.h"

#include <lvgl.h>

#include <vector>

namespace az::app {

// Replaces the buttons of the bar and puts the cursor back on the first one.
void set_action_bar(Shell* shell, std::vector<ActionButton> buttons);

// Draws the bar at the given y. The bar is not drawn when it has no buttons.
void draw_action_bar(Shell* shell, lv_obj_t* scr, int y);

// Moves the cursor along the bar, wrapping at both ends.
void move_action(Shell* shell, int direction);

// The action under the cursor.
Action current_action(const Shell& shell);

}  // namespace az::app
