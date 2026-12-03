#include "player.h"

#include "mp3_decoder.h"
#include "alsa_sink.h"
#include "http.h"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <vector>

namespace az::audio {
namespace {
constexpr int kUpsample = 2;  // 24 kHz mono -> 48 kHz by repeating each sample
}

Player::Player() = default;

Player::~Player() { stop(); }

bool Player::open_stream(const std::string& url, const std::string& token, double duration_seconds) {
    stop();
    url_ = url;
    token_ = token;
    file_path_.clear();
    duration_ = duration_seconds;
    position_ = 0;
    error_.clear();
    return !url_.empty();
}

bool Player::open_file(const std::string& path, double duration_seconds) {
    stop();
    file_path_ = path;
    url_.clear();
    token_.clear();
    duration_ = duration_seconds;
    position_ = 0;
    error_.clear();
    return !file_path_.empty();
}

void Player::start() {
    if (playing_) return;
    stop_ = false;
    playing_ = true;
    if (!worker_.joinable()) worker_ = std::thread([this] { worker(); });
}

void Player::pause() { playing_ = false; }

void Player::stop() {
    stop_ = true;
    playing_ = false;
    if (worker_.joinable()) worker_.join();
    stop_ = false;
}

void Player::seek(double seconds) {
    if (seconds < 0) seconds = 0;
    seek_to_ = seconds;
}

void Player::set_speed(double factor) {
    if (factor < 0.5) factor = 0.5;
    if (factor > 3.0) factor = 3.0;
    speed_ = factor;
}

void Player::set_sleep_timer(int minutes) {
    if (minutes <= 0) {
        sleep_deadline_s_ = 0;
        return;
    }
    sleep_deadline_s_ = static_cast<int>(position_.load()) + minutes * 60;
}

double Player::position() const { return position_.load(); }

void Player::report_progress(bool force) {
    if (!progress_fn_) return;
    static double last = -1000;
    const double now = position_.load();
    if (!force && now - last < 30) return;
    last = now;
    progress_fn_(now, duration_.load());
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
    else error_ = sink_error.empty() ? "no audio device" : sink_error;

    Mp3Decoder decoder;
    std::vector<int16_t> pcm(Mp3Decoder::kMaxFrameSamples);
    std::vector<uint8_t> pending;
    double clock = 0;
    auto last_report = std::chrono::steady_clock::now();

    auto feed = [&](const char* data, size_t len) {
        pending.insert(pending.end(), reinterpret_cast<const uint8_t*>(data),
                       reinterpret_cast<const uint8_t*>(data) + len);
        size_t off = 0;
        while (off + 4 < pending.size() && !stop_) {
            while (!playing_ && !stop_) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (stop_) return false;
            const double seek = seek_to_.exchange(-1);
            if (seek >= 0) {
                clock = seek;
                position_ = seek;
                pending.clear();
                return false;  // reopen at the new offset
            }
            if (sleep_deadline_s_.load() > 0 && clock >= sleep_deadline_s_.load()) {
                playing_ = false;
                sleep_deadline_s_ = 0;
                continue;
            }
            const size_t samples =
                decoder.decode_frame(pending.data() + off, pending.size() - off, pcm.data(), pcm.size());
            const size_t consumed = decoder.last_frame_bytes();
            if (consumed == 0) break;
            off += consumed;
            if (samples == 0) continue;
            const int ch = decoder.channels() > 0 ? decoder.channels() : 1;
            const int rate = decoder.sample_rate() > 0 ? decoder.sample_rate() : 24000;
            const size_t frames = samples / static_cast<size_t>(ch);
            const double factor = speed_.load();
            // Linear resample toward 48 kHz, then duplicate to stereo if needed.
            const double ratio = (48000.0 / static_cast<double>(rate)) / factor;
            std::vector<int16_t> stereo;
            stereo.reserve(static_cast<size_t>(frames * ratio) * 2 + 8);
            double src = 0;
            while (src + 1 < frames) {
                const size_t i0 = static_cast<size_t>(src);
                const size_t i1 = i0 + 1 < frames ? i0 + 1 : i0;
                const double frac = src - static_cast<double>(i0);
                auto sample_at = [&](size_t i) -> int16_t {
                    if (ch == 1) return pcm[i];
                    return static_cast<int16_t>((pcm[i * 2] + pcm[i * 2 + 1]) / 2);
                };
                const int mixed = static_cast<int>(sample_at(i0) * (1.0 - frac) + sample_at(i1) * frac);
                const int16_t s = static_cast<int16_t>(mixed);
                stereo.push_back(s);
                stereo.push_back(s);
                src += 1.0 / ratio;
            }
            if (have_audio && !stereo.empty()) {
                sink.write_frames(stereo.data(), stereo.size() / 2);
                position_ = static_cast<double>(sink.frames_written()) / 48000.0 + base_frames_.load() / 48000.0;
            } else {
                clock += static_cast<double>(frames) / static_cast<double>(rate);
                position_ = clock;
            }
            buffering_ = false;
            const auto now = std::chrono::steady_clock::now();
            if (now - last_report > std::chrono::seconds(30)) {
                report_progress(false);
                last_report = now;
            }
        }
        if (off > 0) pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(off));
        return !stop_;
    };

    while (!stop_) {
        while (!playing_ && !stop_) std::this_thread::sleep_for(std::chrono::milliseconds(30));
        if (stop_) break;
        buffering_ = true;
        pending.clear();
        const double start_at = position_.load();
        base_frames_ = static_cast<uint64_t>(start_at * 48000.0);
        if (!file_path_.empty()) {
            std::ifstream in(file_path_, std::ios::binary);
            if (!in) {
                error_ = "cannot open local file";
                playing_ = false;
                break;
            }
            // Local files are the full transcode from offset 0; skip by decoding
            // until the clock reaches start_at. Cheap enough at 100x realtime.
            std::vector<char> chunk(16 * 1024);
            while (in && !stop_ && playing_) {
                in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
                const auto n = in.gcount();
                if (n <= 0) break;
                if (!feed(chunk.data(), static_cast<size_t>(n))) break;
            }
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
            const bool ok = http.get_streaming(
                url, token_,
                [&](const char* data, size_t len) { return feed(data, len); }, &status, &err);
            if (!ok && !stop_) {
                error_ = err.empty() ? "stream failed" : err;
                if (status == 401) playing_ = false;
            }
        } else {
            playing_ = false;
        }
        if (seek_to_.load() < 0 && playing_) {
            // Stream ended.
            report_progress(true);
            playing_ = false;
        }
    }
    report_progress(true);
    sink.close();
    playing_ = false;
    buffering_ = false;
}

}  // namespace az::audio
