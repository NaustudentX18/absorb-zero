#pragma once

// The tables behind the Absorb settings screen.
//
// Absorb shows 29 groups of settings. This header holds that table and the
// pure logic behind it: which option reads and writes which setting, and
// how a value moves to the next one.
//
// The header is deliberately free of LVGL and of the shell, so a host test
// can check the table without a display. The screen itself lives in
// settings_screen.cpp.

#include "settings_store.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

namespace az::app {

// What an option holds.
enum class OptionKind {
    Toggle,  // on or off
    Choice,  // one of a fixed list of values
    Value,   // shown, but not changeable here
    Action,  // asks the shell to do something
    Edit,    // opens an inline text prompt to edit the value
};

// The setting an option reads and writes.
enum class OptionField {
    None,
    AutoDownload,
    AutoDownloadWifiOnly,
    ShowFinished,
    SortDescending,
    Dark,
    LogToFile,
    Theme,
    SortKey,
    CoverCacheMb,
    SkipBack,
    SkipForward,
    Speed,
    RewindSeconds,
    SleepEndAction,
    DailyGoalMinutes,
    LibraryId,
    Server,
    Token,
    AudioDevice,
    Version,
    FreeSpace,
};

// What an action asks the shell to do.
enum class OptionAction {
    None,
    Reload,          // load the library from the server again
    ClearQueue,      // empty the queue
    ClearDownloads,  // delete every downloaded file
    OpenDownloads,   // show the downloads list
    OpenServerInfo,  // show live server and device diagnostics
    OpenKeyboardMap, // show the Cardputer Zero keymap reference
};

// One option of a settings group.
struct OptionSpec {
    const char* label = "";
    OptionKind kind = OptionKind::Value;
    OptionField field = OptionField::None;
    OptionAction action = OptionAction::None;
    bool enabled = true;
    const char* reason = "";
    // The values a choice moves through, in order. A toggle moves through
    // "off" and "on".
    std::vector<std::string> values;
};

// One group of the settings screen.
struct GroupSpec {
    const char* name = "";
    std::vector<OptionSpec> options;
};

// The playback speeds the player offers.
inline const std::vector<std::string>& speed_values() {
    static const std::vector<std::string> values = {"0.8x", "1x", "1.25x", "1.5x", "1.75x", "2x"};
    return values;
}

// The cache sizes the storage offers, in megabytes.
inline const std::vector<std::string>& cache_values() {
    static const std::vector<std::string> values = {"16 MB", "64 MB", "256 MB"};
    return values;
}

// The theme ids the colour choice moves through. The ids are the ones the
// theme layer knows, so the setting always names a theme that exists.
inline const std::vector<std::string>& theme_values() {
    static const std::vector<std::string> values = {
        "cover",      "wavelength", "soak",         "inkwell",  "tincture",
        "saturate",   "steeped",    "eventHorizon", "redshift", "osmosis",
        "chlorophyll", "adsorb"};
    return values;
}

// The 29 groups of Absorb's settings screen, in Absorb's order.
inline const std::vector<GroupSpec>& settings_groups() {
    static const std::vector<GroupSpec> table = {
        {"App",
         {{"Version", OptionKind::Value, OptionField::Version, OptionAction::None, false,
           "read only", {}},
          {"About", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "no browser on this device", {}}}},
        {"Automatic downloads",
         {{"Auto-download started books", OptionKind::Toggle, OptionField::AutoDownload,
           OptionAction::None, true, "", {"off", "on"}},
          {"Wi-Fi only", OptionKind::Toggle, OptionField::AutoDownloadWifiOnly,
           OptionAction::None, true, "", {"off", "on"}}}},
        {"Badges and buttons",
         {{"Show badges", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "badges are always shown on the home screen", {}},
          {"Button labels", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "the keypad has no labels", {}}}},
        {"Browsing",
         {{"Default library", OptionKind::Choice, OptionField::LibraryId, OptionAction::None,
           true, "", {}},
          {"Show finished", OptionKind::Toggle, OptionField::ShowFinished, OptionAction::None,
           true, "", {"off", "on"}},
          {"Sort by", OptionKind::Choice, OptionField::SortKey, OptionAction::None, true, "",
           {"title", "author", "duration"}},
          {"Descending", OptionKind::Toggle, OptionField::SortDescending, OptionAction::None,
           true, "", {"off", "on"}}}},
        {"Casting",
         {{"Cast target", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "no cast target on this device", {}},
          {"Auto-cast", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "no cast target on this device", {}}}},
        {"Charts",
         {{"Listening chart", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "the screen is too small for a chart", {}},
          {"Weekly summary", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "not available offline", {}}}},
        {"Color",
         {{"Theme", OptionKind::Choice, OptionField::Theme, OptionAction::None, true, "",
           theme_values()},
          {"Dark", OptionKind::Toggle, OptionField::Dark, OptionAction::None, true, "",
           {"off", "on"}}}},
        {"Connection",
         {{"Server", OptionKind::Edit, OptionField::Server, OptionAction::None, true, "", {}},
          {"Token", OptionKind::Edit, OptionField::Token, OptionAction::None, true, "", {}},
          {"Reconnect", OptionKind::Action, OptionField::None, OptionAction::Reload, true, "",
           {}}}},
        {"Covers and text",
         {{"Cover size", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "fixed at 48px on this panel", {}},
          {"Text size", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "fixed at 12px on this panel", {}}}},
        {"Downloading",
         {{"Downloads", OptionKind::Action, OptionField::None, OptionAction::OpenDownloads,
           true, "", {}},
          {"Auto-download", OptionKind::Toggle, OptionField::AutoDownload, OptionAction::None,
           true, "", {"off", "on"}},
          {"Cover cache", OptionKind::Choice, OptionField::CoverCacheMb, OptionAction::None,
           true, "", cache_values()}}},
        {"Get in touch",
         {{"Send feedback", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "no mail app on this device", {}}}},
        {"Glow",
         {{"Glow", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "the panel has no backlight glow", {}}}},
        {"Goals",
         {{"Daily goal", OptionKind::Choice, OptionField::DailyGoalMinutes,
           OptionAction::None, true, "", {"30 min", "60 min", "120 min"}},
          {"Show progress", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "the stats screen is always shown", {}}}},
        {"Help",
         {{"Documentation", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "no browser on this device", {}},
          {"Keyboard map", OptionKind::Action, OptionField::None, OptionAction::OpenKeyboardMap,
           true, "", {}}}},
        {"Libraries",
         {{"Library", OptionKind::Choice, OptionField::LibraryId, OptionAction::None, true,
           "", {}}}},
        {"Logs",
         {{"Write a log file", OptionKind::Toggle, OptionField::LogToFile,
           OptionAction::None, true, "", {"off", "on"}},
          {"Log level", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "only errors are logged", {}}}},
        {"Look",
         {{"Layout", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "the layout is fixed for 320x170", {}}}},
        {"Notification and lock screen",
         {{"Lock screen", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "the device has its own lock screen", {}},
          {"Notification", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "the device shows its own notifications", {}}}},
        {"Player",
         {{"Skip back", OptionKind::Choice, OptionField::SkipBack, OptionAction::None, true,
           "", {"5s", "10s", "15s", "30s"}},
          {"Skip forward", OptionKind::Choice, OptionField::SkipForward, OptionAction::None,
           true, "", {"15s", "30s", "45s", "60s"}},
          {"Speed", OptionKind::Choice, OptionField::Speed, OptionAction::None, true, "",
           speed_values()},
          {"Rewind on resume", OptionKind::Choice, OptionField::RewindSeconds,
           OptionAction::None, true, "", {"0s", "5s", "10s", "15s", "30s"}},
          {"Audio output", OptionKind::Choice, OptionField::AudioDevice, OptionAction::None, true,
           "", {"codec", "default"}}}},
        {"Queue",
         {{"Auto-queue next book", OptionKind::Value, OptionField::None, OptionAction::None,
           false, "the queue is manual on this device", {}},
          {"Clear queue", OptionKind::Action, OptionField::None, OptionAction::ClearQueue,
           true, "", {}}}},
        {"Rewind on resume",
         {{"Rewind seconds", OptionKind::Choice, OptionField::RewindSeconds,
           OptionAction::None, true, "", {"0s", "5s", "10s", "15s", "30s"}}}},
        {"Schedule",
         {{"Sleep schedule", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "no clock alarm on this device", {}}}},
        {"Shake and buttons",
         {{"Shake to skip", OptionKind::Value, OptionField::None, OptionAction::None, false,
           "the device has no accelerometer", {}}}},
        {"Skipping",
         {{"Skip back", OptionKind::Choice, OptionField::SkipBack, OptionAction::None, true,
           "", {"5s", "10s", "15s", "30s"}},
          {"Skip forward", OptionKind::Choice, OptionField::SkipForward, OptionAction::None,
           true, "", {"15s", "30s", "45s", "60s"}}}},
        {"Sorting",
         {{"Sort by", OptionKind::Choice, OptionField::SortKey, OptionAction::None, true, "",
           {"title", "author", "duration"}},
          {"Descending", OptionKind::Toggle, OptionField::SortDescending, OptionAction::None,
           true, "", {"off", "on"}}}},
        {"Speed",
         {{"Default speed", OptionKind::Choice, OptionField::Speed, OptionAction::None, true,
           "", speed_values()}}},
        {"Storage",
         {{"Cover cache", OptionKind::Choice, OptionField::CoverCacheMb, OptionAction::None,
           true, "", cache_values()},
          {"Free space", OptionKind::Value, OptionField::FreeSpace, OptionAction::None, false,
           "read only", {}},
          {"Clear downloads", OptionKind::Action, OptionField::None,
           OptionAction::ClearDownloads, true, "", {}}}},
        {"Tools",
         {{"Reload library", OptionKind::Action, OptionField::None, OptionAction::Reload,
           true, "", {}},
          {"Server info", OptionKind::Action, OptionField::None, OptionAction::OpenServerInfo,
           true, "", {}}}},
        {"When the timer ends",
         {{"Sleep timer ends", OptionKind::Choice, OptionField::SleepEndAction,
           OptionAction::None, true, "", {"pause", "stop", "chapter"}}}},
    };
    return table;
}

// The name of a group, by index.
inline const char* group_name(int index) {
    const auto& table = settings_groups();
    if (index < 0 || index >= static_cast<int>(table.size())) return "";
    return table[static_cast<size_t>(index)].name;
}

// The options of a group, by index.
inline const std::vector<OptionSpec>& group_options(int index) {
    static const std::vector<OptionSpec> empty;
    const auto& table = settings_groups();
    if (index < 0 || index >= static_cast<int>(table.size())) return empty;
    return table[static_cast<size_t>(index)].options;
}

// The next value in a list, wrapping around at both ends. A direction of
// minus one moves back, a direction of one moves forward.
inline std::string cycle_value(const std::vector<std::string>& values, const std::string& current,
                               int direction) {
    if (values.empty()) return current;
    int index = 0;
    for (size_t i = 0; i < values.size(); ++i) {
        if (values[i] == current) {
            index = static_cast<int>(i);
            break;
        }
    }
    const int count = static_cast<int>(values.size());
    index += direction;
    while (index < 0) index += count;
    index %= count;
    return values[static_cast<size_t>(index)];
}

// A library id shown in a narrow column.
inline std::string shorten_id(const std::string& id, size_t max = 12) {
    if (id.size() <= max) return id;
    return id.substr(0, max) + "...";
}

// The value an option holds right now, as it is stored.
inline std::string option_value(const OptionSpec& option, const Settings& settings) {
    switch (option.field) {
        case OptionField::AutoDownload: return settings.auto_download ? "on" : "off";
        case OptionField::AutoDownloadWifiOnly:
            return settings.auto_download_wifi_only ? "on" : "off";
        case OptionField::ShowFinished: return settings.show_finished ? "on" : "off";
        case OptionField::SortDescending: return settings.sort_descending ? "on" : "off";
        case OptionField::Dark: return settings.dark ? "on" : "off";
        case OptionField::LogToFile: return settings.log_to_file ? "on" : "off";
        case OptionField::Theme: return settings.theme;
        case OptionField::SortKey: return settings.sort_key;
        case OptionField::CoverCacheMb: return std::to_string(settings.cover_cache_mb) + " MB";
        case OptionField::SkipBack: return std::to_string(settings.skip_back) + "s";
        case OptionField::SkipForward: return std::to_string(settings.skip_forward) + "s";
        case OptionField::Speed: {
            for (const auto& value : speed_values()) {
                if (std::atof(value.c_str()) == settings.speed) return value;
            }
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%.2fx", settings.speed);
            return buf;
        }
        case OptionField::RewindSeconds: return std::to_string(settings.rewind_seconds) + "s";
        case OptionField::SleepEndAction: return settings.sleep_end_action;
        case OptionField::DailyGoalMinutes:
            return std::to_string(settings.daily_goal_minutes) + " min";
        case OptionField::LibraryId: return settings.library_id;
        case OptionField::Server: return settings.server;
        case OptionField::Token: return settings.token.empty() ? "not set" : "set";
        case OptionField::AudioDevice:
            return settings.audio_device == "default" ? "default" : "codec";
        case OptionField::Version: return "0.1.0";
        case OptionField::FreeSpace:
        case OptionField::None: return "";
    }
    return "";
}

// Writes a value into the settings. Returns false when the value does not
// belong to the option.
inline bool option_set_value(const OptionSpec& option, const std::string& value,
                              Settings* settings) {
    if (!settings) return false;
    switch (option.field) {
        case OptionField::AutoDownload:
            settings->auto_download = value == "on";
            return true;
        case OptionField::AutoDownloadWifiOnly:
            settings->auto_download_wifi_only = value == "on";
            return true;
        case OptionField::ShowFinished:
            settings->show_finished = value == "on";
            return true;
        case OptionField::SortDescending:
            settings->sort_descending = value == "on";
            return true;
        case OptionField::Dark:
            settings->dark = value == "on";
            return true;
        case OptionField::LogToFile:
            settings->log_to_file = value == "on";
            return true;
        case OptionField::Theme:
            settings->theme = value;
            return true;
        case OptionField::SortKey:
            settings->sort_key = value;
            return true;
        case OptionField::CoverCacheMb:
            settings->cover_cache_mb = std::atoi(value.c_str());
            return true;
        case OptionField::SkipBack:
            settings->skip_back = std::atoi(value.c_str());
            return true;
        case OptionField::SkipForward:
            settings->skip_forward = std::atoi(value.c_str());
            return true;
        case OptionField::Speed:
            settings->speed = std::atof(value.c_str());
            return true;
        case OptionField::RewindSeconds:
            settings->rewind_seconds = std::atoi(value.c_str());
            return true;
        case OptionField::SleepEndAction:
            settings->sleep_end_action = value;
            return true;
        case OptionField::DailyGoalMinutes:
            settings->daily_goal_minutes = std::atoi(value.c_str());
            return true;
        case OptionField::LibraryId:
            settings->library_id = value;
            return true;
        case OptionField::AudioDevice:
            settings->audio_device = (value == "default") ? "default" : "";
            return true;
        case OptionField::None:
        case OptionField::Server:
        case OptionField::Token:
        case OptionField::Version:
        case OptionField::FreeSpace:
            return false;
    }
    return false;
}

}  // namespace az::app
