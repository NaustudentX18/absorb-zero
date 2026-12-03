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

    // Library browsing.
    std::string sort_key = "title";     // title | author | duration
    bool sort_descending = false;
    bool show_finished = true;

    // Downloads.
    bool auto_download = false;         // download a book when it is opened
    bool auto_download_wifi_only = true; // only while on Wi-Fi
    int cover_cache_mb = 64;            // cover cache budget in megabytes

    // Player.
    int rewind_seconds = 15;            // rewind when playback resumes
    std::string sleep_end_action = "pause";  // pause | stop | chapter
    int daily_goal_minutes = 60;        // listening goal per day

    // Diagnostics.
    bool log_to_file = false;

    // Where the sound goes. Empty means the codec on the board first and the
    // system default after it. "default" sends the sound through PipeWire,
    // which is how it reaches a Bluetooth speaker.
    std::string audio_device;
};

class SettingsStore {
public:
    static std::string path();
    bool load(Settings* out, std::string* error);
    bool save(const Settings& settings, std::string* error);
};

}  // namespace az::app
