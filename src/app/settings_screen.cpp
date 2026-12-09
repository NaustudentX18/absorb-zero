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

std::string format_free_bytes(unsigned long long value) {
    char buf[32];
    if (value >= 1024ull * 1024ull * 1024ull) {
        std::snprintf(buf, sizeof(buf), "%.1f GB", value / (1024.0 * 1024.0 * 1024.0));
    } else if (value >= 1024ull * 1024ull) {
        std::snprintf(buf, sizeof(buf), "%llu MB", value / (1024ull * 1024ull));
    } else {
        std::snprintf(buf, sizeof(buf), "%llu KB", value / 1024ull);
    }
    return buf;
}

// The status shown on the right of a group in the group list.
std::string group_status(const Shell& shell, int index) {
    const Settings& s = shell.settings;
    switch (index) {
        case 6: {  // Color
            if (s.theme == "cover") return "Cover";
            for (const auto& preset : az::theme::presets()) {
                if (preset.id == s.theme) return preset.name;
            }
            return s.theme;
        }
        case 7:  // Connection
            return s.token.empty() ? "no token" : "connected";
        case 9:  // Downloading
            return s.auto_download ? "auto" : "manual";
        case 14:  // Libraries
            for (const auto& lib : shell.libraries) {
                if (lib.id == s.library_id) return lib.name;
            }
            return "";
        case 18:  // Player
            return std::to_string(s.skip_back) + "/" + std::to_string(s.skip_forward) + "s";
        case 23:  // Skipping
            return std::to_string(s.skip_back) + "/" + std::to_string(s.skip_forward) + "s";
        case 24:  // Sorting
            return s.sort_key;
        case 25: {  // Speed
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%.2fx", s.speed);
            return buf;
        }
        case 28:  // When the timer ends
            return s.sleep_end_action;
        default:
            break;
    }
    return "";
}

// True when every option in the group requires hardware this device lacks.
bool group_disabled(int index) {
    const auto& options = group_options(index);
    if (options.empty()) return true;
    for (const auto& opt : options) {
        if (opt.enabled) return false;
    }
    return true;
}

}  // namespace

void draw_settings(Shell* shell, lv_obj_t* scr, int y0, int body) {
    const int visible = std::max(1, body / 13);
    const int start = std::max(0, shell->settings_row - (visible - 1));
    int y = y0;
    for (int i = start; i < 29 && y + 12 <= y0 + body; ++i) {
        const bool sel = i == shell->settings_row && !shell->bar_focus;
        if (sel) fill(scr, 2, y - 1, 316, 13, sel_color());
        const bool disabled = group_disabled(i);
        label(scr, 6, y, 210, group_name(i),
              sel ? text_primary() : (disabled ? text_muted() : text_secondary()));
        const std::string status = group_status(*shell, i);
        if (!status.empty()) label(scr, 216, y, 100, status.c_str(), text_muted());
        y += 13;
    }
}

// The value of an option, as the reader should see it. A library is named by
// its name from the server, not by its id.
std::string display_value(const Shell& shell, const OptionSpec& option) {
    if (option.field == OptionField::FreeSpace) {
        return shell.downloader ? format_free_bytes(shell.downloader->free_space_bytes()) : "unknown";
    }
    if (option.field == OptionField::Theme && shell.settings.theme == "cover") {
        return "Auto (Cover)";
    }
    if (option.field == OptionField::Token) {
        if (shell.settings.token.empty()) return "not set";
        if (shell.settings.token.size() >= 6) {
            return "****" + shell.settings.token.substr(shell.settings.token.size() - 4);
        }
        return "set";
    }
    if (option.field != OptionField::LibraryId) return option_value(option, shell.settings);
    for (const auto& library : shell.libraries) {
        if (library.id == shell.settings.library_id) return library.name;
    }
    return shell.settings.library_id.empty() ? "none" : "unknown";
}

// The values a choice moves through. A choice whose values the table leaves
// empty takes them from the server, which is the only place the list of
// libraries exists.
std::vector<std::string> choice_values(const Shell& shell, const OptionSpec& option) {
    if (!option.values.empty()) return option.values;
    if (option.field != OptionField::LibraryId) return {};
    std::vector<std::string> ids;
    for (const auto& library : shell.libraries) ids.push_back(library.id);
    return ids;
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
        entry.value = display_value(*shell, option);
        shell->settings_options.push_back(std::move(entry));
    }
    return !shell->settings_options.empty();
}

bool settings_option_key(Shell* shell, RoutedKey key, char) {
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
        case RoutedKey::Home:
        case RoutedKey::End:
            row = (key == RoutedKey::Home) ? 0 : (count - 1);
            return true;
        case RoutedKey::Left:
        case RoutedKey::Right:
        case RoutedKey::Enter:
            break;
        case RoutedKey::Back:
        case RoutedKey::Tab:
            shell->settings_options.clear();
            shell->overlay = Overlay::None;
            shell->overlay_row = 0;
            return true;
        default:
            return true;
    }

    if (!option.enabled) {
        shell->status = option.reason;
        return true;
    }

    const int direction = (key == RoutedKey::Left) ? -1 : 1;

    if (option.kind == OptionKind::Edit) {
        if (key != RoutedKey::Enter) return true;
        if (option.field == OptionField::Server) {
            open_text_prompt(shell, TextInputKind::ServerUrl, "Audiobookshelf URL",
                             shell->settings.server);
        } else if (option.field == OptionField::Token) {
            open_text_prompt(shell, TextInputKind::ApiToken, "API Bearer Token",
                             shell->settings.token);
        }
        return true;
    }

    if (option.kind == OptionKind::Action) {
        if (key != RoutedKey::Enter) return true;
        switch (option.action) {
            case OptionAction::Reload:
                shell->reload_requested = true;
                shell->overlay = Overlay::None;
                shell->settings_options.clear();
                shell->status = "Reloading library";
                break;
            case OptionAction::ClearQueue:
                shell->clear_queue_requested = true;
                shell->status = "Queue cleared";
                break;
            case OptionAction::ClearDownloads:
                shell->clear_downloads_requested = true;
                shell->status = "Downloads cleared";
                break;
            case OptionAction::OpenDownloads:
                open_downloads(shell);
                break;
            case OptionAction::OpenServerInfo:
                open_server_info(shell);
                break;
            case OptionAction::OpenKeyboardMap:
                open_keyboard_map(shell);
                break;
            case OptionAction::None:
                break;
        }
        return true;
    }

    if (option.kind == OptionKind::Toggle) {
        const bool on = option_value(option, shell->settings) != "on";
        option_set_value(option, on ? "on" : "off", &shell->settings);
    } else if (option.kind == OptionKind::Choice) {
        const auto choices = choice_values(*shell, option);
        if (choices.empty()) {
            shell->status = "Nothing to choose";
            return true;
        }
        const std::string next =
            cycle_value(choices, option_value(option, shell->settings), direction);
        option_set_value(option, next, &shell->settings);
        if (option.field == OptionField::LibraryId) {
            shell->reload_requested = true;
            shell->status = "Loading library";
        }
    }

    // Apply live settings immediately.
    if (option.field == OptionField::Dark && shell->on_dark_mode) {
        shell->on_dark_mode(shell->settings.dark);
    } else if (option.field == OptionField::SortKey ||
        option.field == OptionField::SortDescending ||
        option.field == OptionField::ShowFinished) {
        shell->filter_requested = true;
    } else if (option.field == OptionField::Speed) {
        shell->player.set_speed(shell->settings.speed);
    } else if (option.field == OptionField::AudioDevice) {
        shell->player.set_audio_device(shell->settings.audio_device);
    } else if (option.field == OptionField::SleepEndAction) {
        if (shell->settings.sleep_end_action == "chapter") {
            shell->player.set_sleep_end_action(az::audio::SleepEndAction::FinishChapter);
        } else if (shell->settings.sleep_end_action == "stop") {
            shell->player.set_sleep_end_action(az::audio::SleepEndAction::Stop);
        } else {
            shell->player.set_sleep_end_action(az::audio::SleepEndAction::Pause);
        }
    }

    SettingsStore{}.save(shell->settings, nullptr);
    shell->settings_options[static_cast<size_t>(row)].value =
        display_value(*shell, options[static_cast<size_t>(row)]);
    return true;
}

}  // namespace az::app
