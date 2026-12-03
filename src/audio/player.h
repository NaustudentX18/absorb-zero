#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace az::audio {

class Player {
public:
    using ProgressFn = std::function<void(double seconds, double duration)>;

    Player();
    ~Player();

    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    bool open_stream(const std::string& url, const std::string& token, double duration_seconds);
    bool open_file(const std::string& path, double duration_seconds);
    void start();
    void pause();
    void stop();
    void seek(double seconds);
    void set_speed(double factor);
    double speed() const { return speed_.load(); }
    void set_sleep_timer(int minutes);
    void clear_sleep_timer() { set_sleep_timer(0); }
    bool sleep_timer_active() const { return sleep_deadline_s_.load() > 0; }

    double position() const;
    double duration() const { return duration_.load(); }
    bool is_playing() const { return playing_.load(); }
    bool is_buffering() const { return buffering_.load(); }
    int audio_priority() const { return rtprio_.load(); }
    const std::string& last_error() const { return error_; }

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

    std::string url_;
    std::string token_;
    std::string file_path_;
    std::string error_;
    std::string audio_device_;
    ProgressFn progress_fn_;
    std::thread worker_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> playing_{false};
    std::atomic<bool> buffering_{false};
    std::atomic<double> speed_{1.0};
    std::atomic<double> duration_{0};
    std::atomic<double> seek_to_{-1};
    std::atomic<double> position_{0};
    std::atomic<int> sleep_deadline_s_{0};
    std::atomic<int> rtprio_{0};
    std::atomic<uint64_t> base_frames_{0};
};

}  // namespace az::audio
