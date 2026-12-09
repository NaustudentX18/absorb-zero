#pragma once

#include <functional>

namespace app {
class AssetManager;
}

namespace sc::app {

// Builds the 320x170 ShelfCast shell on the active LVGL screen and takes over
// key routing. `on_quit` is invoked when the user requests exit (e.g. long ESC).
// `on_dark_mode` (when provided) is notified whenever the shell loads or
// changes dark mode so auxiliary overlays stay in sync.
// Returns 0; the caller keeps pumping lv_timer_handler().
int start_shelfcast_shell(std::function<void()> on_quit = {},
                       std::function<void(bool)> on_dark_mode = {},
                       ::app::AssetManager* assets = nullptr);

}  // namespace sc::app
