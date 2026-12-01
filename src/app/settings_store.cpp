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
    if (const auto* m = v.member("dark")) out->dark = m->as_bool(out->dark);
    if (const auto* m = v.member("speed")) out->speed = m->as_double(out->speed);
    if (const auto* m = v.member("skip_back")) out->skip_back = static_cast<int>(m->as_double(out->skip_back));
    if (const auto* m = v.member("skip_forward"))
        out->skip_forward = static_cast<int>(m->as_double(out->skip_forward));
    if (out->token.empty()) {
        if (const char* env = std::getenv("ABS_TOKEN")) out->token = env;
    }
    return true;
}

bool SettingsStore::save(const Settings& settings, std::string* error) {
    mkdir((home_dir() + "/.config").c_str(), 0755);
    mkdir((home_dir() + "/.config/absorb-zero").c_str(), 0755);
    az::data::JsonValue obj = az::data::JsonValue::make_object();
    obj.set("server", az::data::JsonValue::make_string(settings.server));
    obj.set("stream", az::data::JsonValue::make_string(settings.stream));
    obj.set("token", az::data::JsonValue::make_string(settings.token));
    obj.set("library_id", az::data::JsonValue::make_string(settings.library_id));
    obj.set("theme", az::data::JsonValue::make_string(settings.theme));
    obj.set("dark", az::data::JsonValue::make_bool(settings.dark));
    obj.set("speed", az::data::JsonValue::make_number(settings.speed));
    obj.set("skip_back", az::data::JsonValue::make_number(settings.skip_back));
    obj.set("skip_forward", az::data::JsonValue::make_number(settings.skip_forward));
    // Writer only serializes string or number maps. Build JSON by hand so the
    // token is stored but never logged.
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
    if (std::rename(tmp.c_str(), path().c_str()) != 0) {
        if (error) *error = "cannot replace settings";
        return false;
    }
    (void)obj;
    return true;
}

}  // namespace az::app
