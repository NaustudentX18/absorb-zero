// The settings screen: ShelfCast's 29 groups, and the options of the open group.

#include "screens.h"

#include "audio_dsp.h"
#include "logger.h"
#include "presets.h"
#include "settings_options.h"
#include "settings_store.h"
#include "shell_state.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace sc::app {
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

std::string group_status(const Shell& shell, int index) {
    const Settings& s = shell.settings;
    switch (index) {
        case 2:  // Badges and buttons
            return s.show_badges ? "badges on" : "badges off";
        case 3:  // Browsing
            return s.library_view + " / " + s.sort_key;
        case 5:  // Charts
            return s.show_listening_chart ? "chart on" : "chart off";
        case 6: {  // Color
            if (s.theme == "cover") return "Cover";
            for (const auto& preset : sc::theme::presets()) {
                if (preset.id == s.theme) return preset.name;
            }
            return s.theme;
        }
        case 7:  // Connection
            if (s.offline_mode) return "offline";
            return s.token.empty() ? "no token" : "connected";
        case 8:  // Covers and text
            return s.library_view + " " + std::to_string(s.cover_size_px) + "px";
        case 9:  // Downloading
            return s.offline_mode ? "offline" : (s.auto_download ? "auto" : "manual");
        case 11:  // Glow
            return s.glow;
        case 12:  // Goals
            return std::to_string(s.daily_goal_minutes) + "m";
        case 14:  // Libraries
            for (const auto& lib : shell.libraries) {
                if (lib.id == s.library_id) return lib.name;
            }
            return "";
        case 15:  // Logs
            return s.log_to_file ? s.log_level : "off";
        case 16:  // Look
            return s.library_view;
        case 18:  // Player
            return s.eq_preset + " " + std::to_string(s.skip_back) + "/" +
                   std::to_string(s.skip_forward) + "s";
        case 19:  // Queue
            return s.auto_queue_next ? "auto-next" : "manual";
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
    const int row_h = 15;
    const int visible = std::max(1, body / row_h);
    const int start = std::max(0, shell->settings_row - (visible - 1));
    int y = y0;
    for (int i = start; i < 29 && y + 14 <= y0 + body; ++i) {
        const bool sel = i == shell->settings_row && !shell->bar_focus;
        if (sel) {
            round_rect(scr, 3, y, kScreenW - 6, 14, 4, sel_color(), 1, accent_color());
        }
        const bool disabled = group_disabled(i);
        label_sized(scr, 8, y + 1, 198, 12, group_name(i),
                    sel ? text_primary() : (disabled ? text_muted() : text_secondary()),
                    font_10(), false);
        const std::string status = group_status(*shell, i);
        if (!status.empty()) {
            auto* st = label_sized(scr, 208, y + 1, 104, 12, status.c_str(),
                                   sel ? accent_color() : text_muted(), font_10(), false);
            lv_obj_set_style_text_align(st, LV_TEXT_ALIGN_RIGHT, 0);
        }
        y += row_h;
    }
}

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
        } else if (option.field == OptionField::Stream) {
            open_text_prompt(shell, TextInputKind::StreamUrl, "Stream Proxy URL",
                             shell->settings.stream);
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
                shell->status = "Reloading library...";
                break;
            case OptionAction::LoginPrompt:
                shell->pending_login_user.clear();
                open_text_prompt(shell, TextInputKind::LoginUser, "ABS Username", "");
                break;
            case OptionAction::TestConnection: {
                shell->status = "Testing connection...";
                auto client_copy = shell->client;
                client_copy.set_server(shell->settings.server, shell->settings.token);
                const uint64_t gen = shell->load_generation;
                shell->async_worker.post([shell, client_copy, gen]() mutable {
                    std::string uname;
                    std::string err;
                    const bool ok = client_copy.test_connection(&uname, &err);
                    shell->async_worker.post_ui([shell, gen, ok, uname, err]() {
                        if (gen != shell->load_generation) return;
                        shell->status = ok ? ("Connected as " + (uname.empty() ? "user" : uname))
                                           : ("Test failed: " + (err.empty() ? "error" : err));
                        shell->redraw_requested = true;
                    });
                });
                break;
            }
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
            case OptionAction::ViewLog:
                open_log_viewer(shell);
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
        if (option.field == OptionField::LibraryId || option.field == OptionField::OfflineMode) {
            shell->reload_requested = true;
            shell->status = "Updating library...";
        }
    }

    // Apply live settings immediately.
    if (option.field == OptionField::Dark && shell->on_dark_mode) {
        shell->on_dark_mode(shell->settings.dark);
    } else if (option.field == OptionField::OfflineMode) {
        shell->reload_requested = true;
    } else if (option.field == OptionField::SortKey ||
               option.field == OptionField::SortDescending ||
               option.field == OptionField::ShowFinished) {
        shell->filter_requested = true;
    } else if (option.field == OptionField::Speed) {
        shell->player.set_speed(shell->settings.speed);
    } else if (option.field == OptionField::EqPreset) {
        shell->player.set_eq_preset(sc::audio::parse_eq_preset(shell->settings.eq_preset));
    } else if (option.field == OptionField::VolumeBoostDb) {
        shell->player.set_volume_boost_db(shell->settings.volume_boost_db);
    } else if (option.field == OptionField::AudioDevice) {
        shell->player.set_audio_device(shell->settings.audio_device);
    } else if (option.field == OptionField::LogToFile) {
        ::logger::Logger::set_file_logging(shell->settings.log_to_file);
        if (shell->settings.log_to_file) {
            LOG_INFO("file logging enabled");
        }
    } else if (option.field == OptionField::LogLevel) {
        ::logger::Logger::set_level_by_name(shell->settings.log_level);
    } else if (option.field == OptionField::SleepEndAction) {
        if (shell->settings.sleep_end_action == "chapter") {
            shell->player.set_sleep_end_action(sc::audio::SleepEndAction::FinishChapter);
        } else if (shell->settings.sleep_end_action == "stop") {
            shell->player.set_sleep_end_action(sc::audio::SleepEndAction::Stop);
        } else {
            shell->player.set_sleep_end_action(sc::audio::SleepEndAction::Pause);
        }
    }

    SettingsStore{}.save(shell->settings, nullptr);
    shell->settings_options[static_cast<size_t>(row)].value =
        display_value(*shell, options[static_cast<size_t>(row)]);
    return true;
}

}  // namespace sc::app
