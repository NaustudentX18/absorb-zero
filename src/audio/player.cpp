#include "player.h"

#include "alsa_sink.h"
#include "audio_dsp.h"
#include "http.h"
#include "mp3_decoder.h"
#include "time_stretch.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <vector>

namespace az::audio {

Player::Player() = default;

Player::~Player() { stop(); }

void Player::set_error(const std::string& msg) {
    std::lock_guard<std::mutex> lock(error_mutex_);
    error_ = msg;
}

std::string Player::last_error() const {
    std::lock_guard<std::mutex> lock(error_mutex_);
    return error_;
}

bool Player::open_stream(const std::string& url, const std::string& token,
                         double duration_seconds, double start_seconds) {
    stop();
    url_ = url;
    token_ = token;
    file_path_.clear();
    duration_ = std::max(0.0, duration_seconds);
    if (start_seconds < 0.0) start_seconds = 0.0;
    if (duration_seconds > 0.0 && start_seconds >= duration_seconds) {
        start_seconds = std::max(0.0, duration_seconds - 5.0);
    }
    position_ = start_seconds;
    seek_to_ = -1.0;
    last_reported_pos_ = start_seconds;
    pending_progress_dirty_ = false;
    finished_ = false;
    sleep_expired_ = false;
    wait_chapter_end_ = false;
    set_error("");
    return !url_.empty();
}

bool Player::open_file(const std::string& path, double duration_seconds,
                       double start_seconds) {
    stop();
    file_path_ = path;
    url_.clear();
    token_.clear();
    duration_ = std::max(0.0, duration_seconds);
    if (start_seconds < 0.0) start_seconds = 0.0;
    if (duration_seconds > 0.0 && start_seconds >= duration_seconds) {
        start_seconds = std::max(0.0, duration_seconds - 5.0);
    }
    position_ = start_seconds;
    seek_to_ = -1.0;
    last_reported_pos_ = start_seconds;
    pending_progress_dirty_ = false;
    finished_ = false;
    sleep_expired_ = false;
    wait_chapter_end_ = false;
    set_error("");
    return !file_path_.empty();
}

void Player::start() {
    if (playing_) return;
    if (url_.empty() && file_path_.empty()) return;
    finished_ = false;
    set_error("");
    stop_ = false;
    playing_ = true;
    if (!worker_.joinable()) worker_ = std::thread([this] { worker(); });
}

void Player::pause() {
    if (playing_) {
        playing_ = false;
        report_progress(true);
    }
}

void Player::stop() {
    if (playing_ || worker_.joinable()) {
        report_progress(true);
    }
    stop_ = true;
    playing_ = false;
    if (worker_.joinable()) worker_.join();
    stop_ = false;
    buffering_ = false;
}

void Player::seek(double seconds) {
    if (seconds < 0.0) seconds = 0.0;
    const double dur = duration_.load();
    if (dur > 0.0 && seconds > dur) seconds = dur;
    seek_to_ = seconds;
    position_ = seconds;
}

void Player::set_speed(double factor) {
    if (factor < 0.5) factor = 0.5;
    if (factor > 3.0) factor = 3.0;
    speed_ = factor;
}

void Player::set_sleep_timer(int minutes) {
    wait_chapter_end_ = false;
    sleep_expired_ = false;
    if (minutes <= 0) {
        sleep_remaining_ms_ = 0;
        return;
    }
    sleep_remaining_ms_ = minutes * 60 * 1000;
}

bool Player::take_sleep_expired() { return sleep_expired_.exchange(false); }

bool Player::take_playback_finished() { return finished_.exchange(false); }

bool Player::take_pending_progress(double* out_seconds, double* out_duration) {
    if (!pending_progress_dirty_.exchange(false)) return false;
    if (out_seconds) *out_seconds = pending_progress_seconds_.load();
    if (out_duration) *out_duration = duration_.load();
    return true;
}

double Player::position() const { return position_.load(); }

void Player::report_progress(bool force) {
    const double now = position_.load();
    if (!force && std::fabs(now - last_reported_pos_) < 30.0) return;
    last_reported_pos_ = now;
    pending_progress_seconds_ = now;
    pending_progress_dirty_ = true;
    if (progress_fn_) {
        progress_fn_(now, duration_.load());
    }
}

void Player::worker() {
    az::platform::AlsaSink sink;
    std::string sink_error;

    // Where the sound goes. The setting names the device; empty means the
    // codec on the board first and the system default after it, which is
    // what a device with a headphone jack wants. "default" on its own sends
    // the sound through PipeWire, so it can be carried to a Bluetooth
    // speaker instead.
    const char* env_device = std::getenv("ABS_ALSA_DEVICE");
    std::string device = audio_device_;
    if (device.empty() && env_device != nullptr && env_device[0] != '\0') {
        device = env_device;
    }

    bool have_audio = false;
    if (device.empty()) {
        have_audio = sink.open("plughw:CARD=ES8389Audio,DEV=0", &sink_error) ||
                     sink.open("default", &sink_error);
    } else {
        have_audio = sink.open(device.c_str(), &sink_error) ||
                     sink.open("default", &sink_error);
    }
    if (have_audio) rtprio_ = sink.request_realtime_scheduling();
    else set_error(sink_error.empty() ? "no audio device" : sink_error);

    Mp3Decoder decoder;
    TimeStretch time_stretch;
    AudioDsp dsp;
    int configured_rate = 0;
    std::vector<int16_t> pcm(Mp3Decoder::kMaxFrameSamples);
    std::vector<int16_t> mono_in;
    mono_in.reserve(Mp3Decoder::kMaxFrameSamples);
    std::vector<int16_t> stretched;
    stretched.reserve(8192);
    std::vector<int16_t> stereo;
    stereo.reserve(16384);
    std::vector<uint8_t> pending;

    auto emit_mono_to_sink = [&](int rate, double factor) {
        if (stretched.empty()) return;
        const int rem_ms = sleep_remaining_ms_.load();
        float fade_gain = 1.0f;
        if (!wait_chapter_end_.load() && rem_ms > 0 && rem_ms <= 5000) {
            fade_gain = std::clamp(static_cast<float>(rem_ms) / 5000.0f, 0.0f, 1.0f);
        }
        dsp.configure(rate, eq_preset_.load(), boost_db_.load());
        dsp.process_mono(stretched.data(), stretched.size(), fade_gain);

        // Resample mono to 48 kHz WITHOUT dividing by speed factor (WSOLA already
        // changed the duration while keeping pitch intact), then duplicate to stereo.
        const double ratio = 48000.0 / static_cast<double>(rate);
        const size_t frames = stretched.size();
        stereo.clear();
        if (rate == 48000) {
            stereo.reserve(frames * 2);
            for (size_t i = 0; i < frames; ++i) {
                const int16_t s = stretched[i];
                stereo.push_back(s);
                stereo.push_back(s);
            }
        } else if (rate == 24000) {
            stereo.reserve(frames * 4);
            for (size_t i = 0; i < frames; ++i) {
                const int16_t s0 = stretched[i];
                const int16_t s1 = (i + 1 < frames)
                                       ? static_cast<int16_t>((static_cast<int32_t>(s0) + stretched[i + 1]) / 2)
                                       : s0;
                stereo.push_back(s0);
                stereo.push_back(s0);
                stereo.push_back(s1);
                stereo.push_back(s1);
            }
        } else {
            double src = 0.0;
            const double step = 1.0 / ratio;
            while (src < static_cast<double>(frames)) {
                const size_t i0 = static_cast<size_t>(src);
                const size_t i1 = i0 + 1 < frames ? i0 + 1 : i0;
                const double frac = src - static_cast<double>(i0);
                const int mixed = static_cast<int>(stretched[i0] * (1.0 - frac) + stretched[i1] * frac);
                const int16_t s = static_cast<int16_t>(std::clamp(mixed, -32768, 32767));
                stereo.push_back(s);
                stereo.push_back(s);
                src += step;
            }
        }
        if (have_audio && !stereo.empty()) {
            if (!sink.write_frames(stereo.data(), stereo.size() / 2)) {
                set_error("audio write failed");
            }
        } else {
            const double play_sec = static_cast<double>(frames) / static_cast<double>(rate);
            const auto sleep_us = static_cast<int>(play_sec * 1000000.0);
            if (sleep_us > 0) {
                std::this_thread::sleep_for(std::chrono::microseconds(sleep_us));
            }
        }
    };

    auto last_report = std::chrono::steady_clock::now();
    auto last_sleep_tick = std::chrono::steady_clock::now();

    auto update_sleep = [&]() -> bool {
        const auto now = std::chrono::steady_clock::now();
        const int elapsed_ms = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now - last_sleep_tick).count());
        last_sleep_tick = now;

        const int rem = sleep_remaining_ms_.load();
        if (rem > 0 && playing_) {
            const int next = rem - elapsed_ms;
            if (next <= 0) {
                sleep_remaining_ms_ = 0;
                if (sleep_end_action_.load() == SleepEndAction::FinishChapter &&
                    chapter_end_s_.load() > position_.load() + 0.5) {
                    wait_chapter_end_ = true;
                } else {
                    playing_ = false;
                    sleep_expired_ = true;
                    report_progress(true);
                    return true;
                }
            } else {
                sleep_remaining_ms_ = next;
            }
        }
        if (wait_chapter_end_.load() && chapter_end_s_.load() > 0.0 &&
            position_.load() >= chapter_end_s_.load()) {
            wait_chapter_end_ = false;
            playing_ = false;
            sleep_expired_ = true;
            report_progress(true);
            return true;
        }
        return false;
    };

    double segment_start = 0.0;
    double book_seconds_fed = 0.0;
    double skip_target = 0.0;
    double skip_clock = 0.0;

    auto feed = [&](const char* data, size_t len) -> bool {
        pending.insert(pending.end(), reinterpret_cast<const uint8_t*>(data),
                       reinterpret_cast<const uint8_t*>(data) + len);
        size_t off = 0;
        while (off + 4 < pending.size() && !stop_) {
            while (!playing_ && !stop_) {
                if (seek_to_.load() >= 0.0) {
                    pending.clear();
                    return false;
                }
                last_sleep_tick = std::chrono::steady_clock::now();
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            if (stop_) return false;
            const double req_seek = seek_to_.exchange(-1.0);
            if (req_seek >= 0.0) {
                position_ = req_seek;
                pending.clear();
                return false;  // reopen at the new offset
            }
            if (update_sleep()) {
                continue;
            }

            const size_t samples = decoder.decode_frame(
                pending.data() + off, pending.size() - off, pcm.data(), pcm.size());
            const size_t consumed = decoder.last_frame_bytes();
            if (consumed == 0) break;
            off += consumed;
            if (samples == 0) continue;

            const int ch = decoder.channels() > 0 ? decoder.channels() : 1;
            const int rate = decoder.sample_rate() > 0 ? decoder.sample_rate() : 24000;
            const size_t frames = samples / static_cast<size_t>(ch);
            const double frame_book_sec = static_cast<double>(frames) / static_cast<double>(rate);

            // Fast-skip decoded frames for offline file seek/resume without writing to ALSA.
            if (skip_target > 0.0 && skip_clock + frame_book_sec <= skip_target) {
                skip_clock += frame_book_sec;
                continue;
            }
            if (skip_target > 0.0) {
                segment_start = skip_clock;
                book_seconds_fed = 0.0;
                skip_target = 0.0;
            }

            const double factor = speed_.load();
            if (rate != configured_rate) {
                configured_rate = rate;
                time_stretch.reset(rate);
                dsp.reset();
            }
            time_stretch.set_speed(factor);

            const int16_t* mono_ptr = pcm.data();
            if (ch > 1) {
                mono_in.resize(frames);
                for (size_t i = 0; i < frames; ++i) {
                    mono_in[i] = static_cast<int16_t>(
                        (static_cast<int32_t>(pcm[i * 2]) + static_cast<int32_t>(pcm[i * 2 + 1])) / 2);
                }
                mono_ptr = mono_in.data();
            }

            stretched.clear();
            time_stretch.push_mono(mono_ptr, frames, &stretched);
            emit_mono_to_sink(rate, factor);

            book_seconds_fed += frame_book_sec;
            position_ = segment_start + book_seconds_fed;
            buffering_ = false;
            const auto now = std::chrono::steady_clock::now();
            if (now - last_report >= std::chrono::seconds(30)) {
                report_progress(false);
                last_report = now;
            }
        }
        if (off > 0) {
            pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(off));
        }
        return !stop_;
    };

    while (!stop_) {
        while (!playing_ && !stop_) {
            last_sleep_tick = std::chrono::steady_clock::now();
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        if (stop_) break;

        buffering_ = true;
        pending.clear();
        configured_rate = 0;
        dsp.reset();
        const double req_seek = seek_to_.exchange(-1.0);
        const double start_at = (req_seek >= 0.0) ? req_seek : position_.load();
        position_ = start_at;
        segment_start = start_at;
        book_seconds_fed = 0.0;
        skip_target = 0.0;
        skip_clock = 0.0;
        last_sleep_tick = std::chrono::steady_clock::now();

        bool stream_ok = false;
        if (!file_path_.empty()) {
            std::ifstream in(file_path_, std::ios::binary);
            if (!in) {
                set_error("cannot open local file");
                playing_ = false;
                buffering_ = false;
                continue;
            }
            if (start_at > 0.0) {
                skip_target = start_at;
            }
            std::vector<char> chunk(16 * 1024);
            bool aborted_by_seek = false;
            while (in && !stop_) {
                while (!playing_ && !stop_) {
                    if (seek_to_.load() >= 0.0) {
                        aborted_by_seek = true;
                        break;
                    }
                    last_sleep_tick = std::chrono::steady_clock::now();
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                }
                if (stop_ || aborted_by_seek) break;
                in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
                const auto n = in.gcount();
                if (n <= 0) break;
                if (!feed(chunk.data(), static_cast<size_t>(n))) {
                    aborted_by_seek = true;
                    break;
                }
            }
            stream_ok = !aborted_by_seek && in.eof();
        } else if (!url_.empty()) {
            az::data::Http http;
            std::string url = url_;
            const auto q = url.find("offset=");
            if (q != std::string::npos) {
                const auto amp = url.find('&', q);
                url.replace(q, amp == std::string::npos ? std::string::npos : amp - q,
                            "offset=" + std::to_string(static_cast<int>(start_at)));
            }
            int status = 0;
            std::string err;
            stream_ok = http.get_streaming(
                url, token_,
                [&](const char* data, size_t len) { return feed(data, len); }, &status, &err);
            if (!stream_ok && !stop_ && seek_to_.load() < 0.0) {
                set_error(err.empty() ? "stream failed" : err);
                if (status == 401 || status == 404 || status == 0) playing_ = false;
            }
        } else {
            playing_ = false;
        }
        if (stream_ok && seek_to_.load() < 0.0 && playing_ && !stop_) {
            // Flush any tail buffered inside WSOLA before marking EOF.
            if (configured_rate > 0) {
                stretched.clear();
                time_stretch.flush(&stretched);
                emit_mono_to_sink(configured_rate, speed_.load());
            }
            // Stream reached natural EOF.
            const double dur = duration_.load();
            if (dur > 0.0) position_ = dur;
            report_progress(true);
            finished_ = true;
            playing_ = false;
        }
        buffering_ = false;
    }
    report_progress(true);
    sink.close();
    playing_ = false;
    buffering_ = false;
}

}  // namespace az::audio
