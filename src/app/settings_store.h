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
    std::string library_view = "grid";  // grid | list

    // Visual & charts.
    std::string glow = "subtle";        // off | subtle | vivid
    bool show_badges = true;
    bool show_listening_chart = true;
    bool show_weekly_summary = true;
    int cover_size_px = 38;             // 38 | 44
    int text_size_px = 10;              // 10 | 12

    // Downloads & offline.
    bool auto_download = false;         // download a book when it is opened
    bool auto_download_wifi_only = true; // only while on Wi-Fi
    bool offline_mode = false;          // browse/play local downloads only
    int cover_cache_mb = 64;            // cover cache budget in megabytes

    // Player.
    int rewind_seconds = 15;            // rewind when playback resumes
    std::string sleep_end_action = "pause";  // pause | stop | chapter
    int daily_goal_minutes = 60;        // listening goal per day
    bool per_book_speed = true;         // remember playback speed per book
    bool auto_queue_next = true;        // auto-play next book in series when done
    std::string eq_preset = "flat";     // flat | voice | bass | treble
    int volume_boost_db = 0;            // 0 | 3 | 6 | 9

    // Diagnostics.
    bool log_to_file = false;
    std::string log_level = "info";     // error | warn | info | debug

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
