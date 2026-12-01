#pragma once

namespace az::app {

// Builds the 320x170 Absorb shell on the active LVGL screen and takes over
// key routing. Returns 0; the caller keeps pumping lv_timer_handler().
int start_absorb_shell();

}  // namespace az::app
