// The settings screen: Absorb's 29 groups, and the options of the open group.
//
// Absorb shows every group, even the ones this device cannot act on. A group
// whose options need hardware the Cardputer Zero does not have is shown
// disabled with a one-line reason, never hidden and never silently inert.

#include "screens.h"

#include "settings_options.h"
#include "settings_store.h"
#include "shell_state.h"

#include "presets.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace az::app {
namespace {

// The status shown on the right of a group in the group list.
std::string group_status(const Shell& shell, int index) {
    const Settings& s = shell.settings;
    switch (index) {
        case 6: {  // Color
            for (const auto& preset : az::theme::presets()) {
                if (preset.id == s.theme) return preset.name;
            }
            return s.theme;
        }
        case 7:  // Connection
            return s.token.empty() ? "no token" : "connected";
        case 18:  // Player
            return std::to_string(s.skip_back) + "/" + std::to_string(s.skip_forward) + "s";
        case 9:   // Downloading
            return s.auto_download ? "auto" : "manual";
        case 24:  // Sorting
            return s.sort_key;
        case 25:  // Speed
            return s.speed == 1.0 ? "1.00x" : s.speed > 1.0 ? "faster" : "slower";
        default:
            break;
    }
    return "";
}

// The groups whose options all need hardware this device does not have.
bool group_disabled(int index) {
    switch (index) {
        case 4:   // Casting
        case 10:  // Get in touch
        case 11:  // Glow
        case 13:  // Help
        case 16:  // Look
        case 17:  // Notification and lock screen
        case 22:  // Schedule
        case 23:  // Shake and buttons
            return true;
        default:
            return false;
    }
}

}  // namespace

void draw_settings(Shell* shell, lv_obj_t* scr, int y0, int body) {
    const int start = std::max(0, shell->settings_row - 7);
    int y = y0;
    for (int i = start; i < 29 && y < y0 + body; ++i) {
        const bool sel = i == shell->settings_row;
        if (sel) fill(scr, 2, y - 1, 316, 13, 0x24302E);
        const bool disabled = group_disabled(i);
        label(scr, 6, y, 210, group_name(i), sel ? 0xFFFFFF : (disabled ? 0x8A8A8A : 0xE6E6E6));
        const std::string status = group_status(*shell, i);
        if (!status.empty()) label(scr, 216, y, 100, status.c_str(), 0x8A8A8A);
        y += 13;
    }
}

bool open_settings_option(Shell* shell) {
    if (!shell) return false;
    const auto& options = group_options(shell->settings_row);
    shell->settings_options.clear();
    shell->settings_option_title = group_name(shell->settings_row);
    for (const auto& option : options) {
        SettingOption entry;
        entry.label = option.label;
        entry.enabled = option.enabled;
        entry.reason = option.enabled ? "" : option.reason;
        entry.value = option_value(option, shell->settings);
        shell->settings_options.push_back(std::move(entry));
    }
    return !shell->settings_options.empty();
}

bool settings_option_key(Shell* shell, RoutedKey key, char ch) {
    if (!shell) return false;
    const auto& options = group_options(shell->settings_row);
    if (options.empty()) return false;

    // The cursor over the options is the overlay's row.
    int& row = shell->overlay_row;
    const int count = static_cast<int>(options.size());
    if (row < 0) row = 0;
    if (row >= count) row = count - 1;

    const OptionSpec& option = options[static_cast<size_t>(row)];

    switch (key) {
        case RoutedKey::Up:
            if (row > 0) --row;
            return true;
        case RoutedKey::Down:
            if (row + 1 < count) ++row;
            return true;
        case RoutedKey::Left:
        case RoutedKey::Right:
        case RoutedKey::Enter:
            break;
        case RoutedKey::Back:
            shell->settings_options.clear();
            return true;
        default:
            return false;
    }

    if (!option.enabled) {
        shell->status = option.reason;
        return true;
    }

    const int direction = (key == RoutedKey::Left) ? -1 : 1;

    if (option.kind == OptionKind::Action) {
        const std::string label = option.label;
        if (label == "Reconnect" || label == "Reload library") {
            shell->reload_requested = true;
            shell->status = "Reloading library";
        } else if (label == "Clear queue") {
            shell->clear_queue_requested = true;
            shell->status = "Queue cleared";
        } else if (label == "Clear downloads") {
            shell->clear_downloads_requested = true;
            shell->status = "Downloads cleared";
        } else if (label == "Downloads") {
            open_downloads(shell);
        }
        return true;
    }

    if (option.kind == OptionKind::Toggle) {
        const bool on = option_value(option, shell->settings) != "on";
        option_set_value(option, on ? "on" : "off", &shell->settings);
    } else if (option.kind == OptionKind::Choice) {
        const auto choices = option.values;  // the group table supplies values
        const std::string next = cycle_value(choices, option_value(option, shell->settings), direction);
        option_set_value(option, next, &shell->settings);
    }

    SettingsStore{}.save(shell->settings, nullptr);
    // The displayed value follows the new setting.
    shell->settings_options[static_cast<size_t>(row)].value =
        option_value(options[static_cast<size_t>(row)], shell->settings);
    return true;
}

}  // namespace az::app
