#include "settings_store.h"

#include "json.h"

#include <cstdlib>
#include <fstream>
#include <sys/stat.h>

namespace az::app {
namespace {

std::string home_dir() {
    if (const char* home = std::getenv("HOME")) return home;
    return "/tmp";
}

}  // namespace

std::string SettingsStore::path() {
    return home_dir() + "/.config/absorb-zero/settings.json";
}

bool SettingsStore::load(Settings* out, std::string* error) {
    std::ifstream in(path());
    if (!in) {
        if (const char* env = std::getenv("ABS_TOKEN")) out->token = env;
        return true;
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    az::data::JsonValue v;
    if (!az::data::json_parse(text, &v, error)) return false;
    auto take = [&](const char* key, std::string* dest) {
        if (const auto* m = v.member(key)) *dest = m->as_string(*dest);
    };
    take("server", &out->server);
    take("stream", &out->stream);
    take("token", &out->token);
    take("library_id", &out->library_id);
    take("theme", &out->theme);
    take("sort_key", &out->sort_key);
    take("library_view", &out->library_view);
    take("glow", &out->glow);
    take("eq_preset", &out->eq_preset);
    take("sleep_end_action", &out->sleep_end_action);
    take("audio_device", &out->audio_device);
    take("log_level", &out->log_level);
    if (const auto* m = v.member("dark")) out->dark = m->as_bool(out->dark);
    if (const auto* m = v.member("speed")) out->speed = m->as_double(out->speed);
    if (const auto* m = v.member("skip_back")) out->skip_back = static_cast<int>(m->as_double(out->skip_back));
    if (const auto* m = v.member("skip_forward"))
        out->skip_forward = static_cast<int>(m->as_double(out->skip_forward));
    if (const auto* m = v.member("show_finished")) out->show_finished = m->as_bool(out->show_finished);
    if (const auto* m = v.member("sort_descending"))
        out->sort_descending = m->as_bool(out->sort_descending);
    if (const auto* m = v.member("show_badges")) out->show_badges = m->as_bool(out->show_badges);
    if (const auto* m = v.member("show_listening_chart"))
        out->show_listening_chart = m->as_bool(out->show_listening_chart);
    if (const auto* m = v.member("show_weekly_summary"))
        out->show_weekly_summary = m->as_bool(out->show_weekly_summary);
    if (const auto* m = v.member("cover_size_px"))
        out->cover_size_px = static_cast<int>(m->as_double(out->cover_size_px));
    if (const auto* m = v.member("text_size_px"))
        out->text_size_px = static_cast<int>(m->as_double(out->text_size_px));
    if (const auto* m = v.member("auto_download")) out->auto_download = m->as_bool(out->auto_download);
    if (const auto* m = v.member("auto_download_wifi_only"))
        out->auto_download_wifi_only = m->as_bool(out->auto_download_wifi_only);
    if (const auto* m = v.member("offline_mode")) out->offline_mode = m->as_bool(out->offline_mode);
    if (const auto* m = v.member("cover_cache_mb"))
        out->cover_cache_mb = static_cast<int>(m->as_double(out->cover_cache_mb));
    if (const auto* m = v.member("rewind_seconds"))
        out->rewind_seconds = static_cast<int>(m->as_double(out->rewind_seconds));
    if (const auto* m = v.member("daily_goal_minutes"))
        out->daily_goal_minutes = static_cast<int>(m->as_double(out->daily_goal_minutes));
    if (const auto* m = v.member("per_book_speed")) out->per_book_speed = m->as_bool(out->per_book_speed);
    if (const auto* m = v.member("auto_queue_next")) out->auto_queue_next = m->as_bool(out->auto_queue_next);
    if (const auto* m = v.member("volume_boost_db"))
        out->volume_boost_db = static_cast<int>(m->as_double(out->volume_boost_db));
    if (const auto* m = v.member("log_to_file")) out->log_to_file = m->as_bool(out->log_to_file);
    if (out->token.empty()) {
        if (const char* env = std::getenv("ABS_TOKEN")) out->token = env;
    }
    return true;
}

bool SettingsStore::save(const Settings& settings, std::string* error) {
    mkdir((home_dir() + "/.config").c_str(), 0755);
    mkdir((home_dir() + "/.config/absorb-zero").c_str(), 0755);
    // Build JSON by hand so the token is stored but never logged.
    std::string json = "{";
    auto field = [&](const char* k, const std::string& v, bool comma) {
        if (comma) json += ",";
        json += az::data::json_write_string(k);
        json += ":";
        json += az::data::json_write_string(v);
    };
    field("server", settings.server, false);
    field("stream", settings.stream, true);
    field("token", settings.token, true);
    field("library_id", settings.library_id, true);
    field("theme", settings.theme, true);
    field("sort_key", settings.sort_key, true);
    field("library_view", settings.library_view, true);
    field("glow", settings.glow, true);
    field("eq_preset", settings.eq_preset, true);
    field("sleep_end_action", settings.sleep_end_action, true);
    field("audio_device", settings.audio_device, true);
    field("log_level", settings.log_level, true);
    json += ",\"show_finished\":";
    json += settings.show_finished ? "true" : "false";
    json += ",\"sort_descending\":";
    json += settings.sort_descending ? "true" : "false";
    json += ",\"show_badges\":";
    json += settings.show_badges ? "true" : "false";
    json += ",\"show_listening_chart\":";
    json += settings.show_listening_chart ? "true" : "false";
    json += ",\"show_weekly_summary\":";
    json += settings.show_weekly_summary ? "true" : "false";
    json += ",\"cover_size_px\":";
    json += std::to_string(settings.cover_size_px);
    json += ",\"text_size_px\":";
    json += std::to_string(settings.text_size_px);
    json += ",\"auto_download\":";
    json += settings.auto_download ? "true" : "false";
    json += ",\"auto_download_wifi_only\":";
    json += settings.auto_download_wifi_only ? "true" : "false";
    json += ",\"offline_mode\":";
    json += settings.offline_mode ? "true" : "false";
    json += ",\"cover_cache_mb\":";
    json += std::to_string(settings.cover_cache_mb);
    json += ",\"rewind_seconds\":";
    json += std::to_string(settings.rewind_seconds);
    json += ",\"daily_goal_minutes\":";
    json += std::to_string(settings.daily_goal_minutes);
    json += ",\"per_book_speed\":";
    json += settings.per_book_speed ? "true" : "false";
    json += ",\"auto_queue_next\":";
    json += settings.auto_queue_next ? "true" : "false";
    json += ",\"volume_boost_db\":";
    json += std::to_string(settings.volume_boost_db);
    json += ",\"log_to_file\":";
    json += settings.log_to_file ? "true" : "false";
    json += ",\"dark\":";
    json += settings.dark ? "true" : "false";
    json += ",\"speed\":";
    json += az::data::json_write_number(settings.speed);
    json += ",\"skip_back\":";
    json += std::to_string(settings.skip_back);
    json += ",\"skip_forward\":";
    json += std::to_string(settings.skip_forward);
    json += "}";
    const std::string tmp = path() + ".tmp";
    std::ofstream out(tmp);
    if (!out) {
        if (error) *error = "cannot write settings";
        return false;
    }
    out << json;
    out.close();
    // The file holds the server token, so it belongs to its owner alone. The
    // umask of the session is not trusted for that.
    ::chmod(tmp.c_str(), S_IRUSR | S_IWUSR);
    if (std::rename(tmp.c_str(), path().c_str()) != 0) {
        if (error) *error = "cannot replace settings";
        return false;
    }
    return true;
}

}  // namespace az::app
