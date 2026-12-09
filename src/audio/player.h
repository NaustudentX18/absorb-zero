#pragma once

#include "audio_dsp.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace az::audio {

enum class SleepEndAction { Pause, Stop, FinishChapter };

class Player {
public:
    using ProgressFn = std::function<void(double seconds, double duration)>;

    Player();
    ~Player();

    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    bool open_stream(const std::string& url, const std::string& token,
                     double duration_seconds, double start_seconds = 0.0);
    bool open_file(const std::string& path, double duration_seconds,
                   double start_seconds = 0.0);
    void start();
    void pause();
    void stop();
    void seek(double seconds);
    void set_speed(double factor);
    double speed() const { return speed_.load(); }
    void set_eq_preset(EqPreset preset) { eq_preset_ = preset; }
    EqPreset eq_preset() const { return eq_preset_.load(); }
    void set_volume_boost_db(int db) { boost_db_ = db; }
    int volume_boost_db() const { return boost_db_.load(); }
    void set_sleep_timer(int minutes);
    void clear_sleep_timer() { set_sleep_timer(0); }
    bool sleep_timer_active() const {
        return sleep_remaining_ms_.load() > 0 || wait_chapter_end_.load();
    }
    int sleep_remaining_seconds() const {
        const int ms = sleep_remaining_ms_.load();
        return ms > 0 ? (ms + 999) / 1000 : 0;
    }
    void set_sleep_end_action(SleepEndAction action) { sleep_end_action_ = action; }
    void set_chapter_end(double seconds) { chapter_end_s_ = seconds; }
    bool take_sleep_expired();
    bool take_playback_finished();
    bool take_pending_progress(double* out_seconds, double* out_duration);

    double position() const;
    double duration() const { return duration_.load(); }
    bool is_playing() const { return playing_.load(); }
    bool is_buffering() const { return buffering_.load(); }
    int audio_priority() const { return rtprio_.load(); }
    std::string last_error() const;

    void set_progress_callback(ProgressFn fn) { progress_fn_ = std::move(fn); }

    // The ALSA device the audio goes to.
    //
    // Empty means the default chain: the codec on the board first, and the
    // system default after it. A name is used as given, so "default" sends
    // the audio through PipeWire, which is what a Bluetooth speaker needs.
    void set_audio_device(const std::string& device) { audio_device_ = device; }

private:
    void worker();
    void report_progress(bool force);
    void set_error(const std::string& msg);

    std::string url_;
    std::string token_;
    std::string file_path_;
    mutable std::mutex error_mutex_;
    std::string error_;
    std::string audio_device_;
    ProgressFn progress_fn_;
    std::thread worker_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> playing_{false};
    std::atomic<bool> buffering_{false};
    std::atomic<double> speed_{1.0};
    std::atomic<EqPreset> eq_preset_{EqPreset::Flat};
    std::atomic<int> boost_db_{0};
    std::atomic<double> duration_{0};
    std::atomic<double> seek_to_{-1};
    std::atomic<double> position_{0};
    std::atomic<int> sleep_remaining_ms_{0};
    std::atomic<SleepEndAction> sleep_end_action_{SleepEndAction::Pause};
    std::atomic<double> chapter_end_s_{0};
    std::atomic<bool> wait_chapter_end_{false};
    std::atomic<bool> sleep_expired_{false};
    std::atomic<bool> finished_{false};
    std::atomic<bool> pending_progress_dirty_{false};
    std::atomic<double> pending_progress_seconds_{0};
    double last_reported_pos_{-1000.0};
    std::atomic<int> rtprio_{0};
};

}  // namespace az::audio
