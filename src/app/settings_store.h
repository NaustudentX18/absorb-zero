#pragma once

#include <string>

namespace az::app {

struct Settings {
    std::string server = "http://192.168.4.219:13378";
    std::string stream = "http://192.168.4.219:13380";
    std::string token;
    std::string library_id;
    std::string theme = "wavelength";
    bool dark = true;
    double speed = 1.0;
    int skip_back = 15;
    int skip_forward = 30;
    int sleep_minutes = 0;
};

class SettingsStore {
public:
    static std::string path();
    bool load(Settings* out, std::string* error);
    bool save(const Settings& settings, std::string* error);
};

}  // namespace az::app
