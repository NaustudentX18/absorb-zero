/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "fbdev.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#if defined(__linux__)
#include <dirent.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace az {
namespace platform {
namespace {

constexpr const char* kFallbackFbdev = "/dev/fb0";
constexpr const char* kEnvFbdevDevice = "LV_LINUX_FBDEV_DEVICE";
constexpr const char* kProcFb = "/proc/fb";
constexpr const char* kBacklightRoot = "/sys/class/backlight";
// The device names the panel framebuffer with this symlink.
constexpr const char* kPanelLink = "/dev/fb_lcd";

std::string to_lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

// Extracts a framebuffer index from a /proc/fb token. The kernel prints
// either "<n> : <id>" or "fb<n> : <id>" depending on version.
bool parse_fb_index(const std::string& token, int& index) {
    std::string work = token;
    while (!work.empty() && (work.back() == ':' || work.back() == ',')) {
        work.pop_back();
    }
    if (work.empty()) {
        return false;
    }
    std::string digits = work;
    if (digits.size() > 2 && (digits.compare(0, 2, "fb") == 0 || digits.compare(0, 2, "FB") == 0)) {
        digits = digits.substr(2);
    }
    if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    index = std::atoi(digits.c_str());
    return true;
}

// Last resort: find an "fb<n>" sequence anywhere in the line.
bool find_fb_index_in_line(const std::string& line, int& index) {
    for (size_t i = 0; i + 2 < line.size(); ++i) {
        if (line.compare(i, 2, "fb") != 0 && line.compare(i, 2, "FB") != 0) {
            continue;
        }
        size_t j = i + 2;
        while (j < line.size() && line[j] >= '0' && line[j] <= '9') {
            ++j;
        }
        if (j > i + 2) {
            index = std::atoi(line.substr(i + 2, j - i - 2).c_str());
            return true;
        }
    }
    return false;
}

std::string read_first_line(const std::string& path) {
    std::ifstream stream(path);
    if (!stream) {
        return {};
    }
    std::string line;
    std::getline(stream, line);
    return line;
}

#if defined(__linux__)

// The backlight node name differs between kernel revisions
// ("pwm_bl_m5stack" vs "backlight"), so probe for a directory that actually
// exposes brightness/max_brightness.
std::string find_backlight_dir() {
    const std::string preferred = std::string(kBacklightRoot) + "/pwm_bl_m5stack";
    if (std::ifstream(preferred + "/max_brightness").good()) {
        return preferred;
    }

    std::string fallback;
    DIR* dir = ::opendir(kBacklightRoot);
    if (dir != nullptr) {
        while (const struct dirent* entry = ::readdir(dir)) {
            const std::string name = entry->d_name;
            if (name == "." || name == "..") {
                continue;
            }
            const std::string candidate = std::string(kBacklightRoot) + "/" + name;
            if (!std::ifstream(candidate + "/max_brightness").good()) {
                continue;
            }
            if (name == "backlight") {
                fallback = candidate;
            } else if (fallback.empty()) {
                fallback = candidate;
            }
        }
        ::closedir(dir);
    }
    if (fallback.empty()) {
        fallback = std::string(kBacklightRoot) + "/backlight";
    }
    return fallback;
}

#endif  // defined(__linux__)

}  // namespace

// The names a panel framebuffer can carry. The Cardputer Zero ships more
// than one: the small ST7789V panel, and on the FogoPuter a MIPI DSI panel.
// A framebuffer that names HDMI is a different display and is never the one.
bool names_the_panel(const std::string& lowered_line) {
    if (lowered_line.find("hdmi") != std::string::npos) {
        return false;
    }
    static const char* kPanelNames[] = {"st7789v", "mipi", "lcd", "panel"};
    for (const char* name : kPanelNames) {
        if (lowered_line.find(name) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::string select_panel_fbdev(const std::string& proc_fb_text) {
    std::istringstream stream(proc_fb_text);
    std::string line;
    while (std::getline(stream, line)) {
        const std::string lowered = to_lower(line);
        if (!names_the_panel(lowered)) {
            continue;
        }
        // The usual layout is "<n> : <id>" or "fb<n> : <id>"; the leading
        // token carries the framebuffer number.
        std::istringstream tokens(line);
        std::string token;
        int index = -1;
        while (tokens >> token) {
            if (parse_fb_index(token, index)) {
                break;
            }
        }
        if (index < 0) {
            find_fb_index_in_line(line, index);
        }
        if (index >= 0) {
            return "/dev/fb" + std::to_string(index);
        }
    }
    return {};
}

std::string resolve_fbdev_device(const char* explicit_path) {
    if (explicit_path != nullptr && explicit_path[0] != '\0') {
        return explicit_path;
    }
    const char* env = std::getenv(kEnvFbdevDevice);
    if (env != nullptr && env[0] != '\0') {
        return env;
    }
    // The device ships a symlink that names the panel, so it is the surest
    // answer when it is there.
    if (std::ifstream(kPanelLink).good()) {
        return kPanelLink;
    }
    std::ifstream proc_fb(kProcFb);
    if (proc_fb) {
        std::stringstream buffer;
        buffer << proc_fb.rdbuf();
        const std::string selected = select_panel_fbdev(buffer.str());
        if (!selected.empty()) {
            return selected;
        }
    }
    return kFallbackFbdev;
}

int scale_backlight(int percent, int max_brightness) {
    if (max_brightness <= 0) {
        return 0;
    }
    const int clamped = std::max(0, std::min(100, percent));
    return static_cast<int>((static_cast<long>(clamped) * max_brightness) / 100);
}

Fbdev::~Fbdev() {
    close();
}

#if defined(__linux__)

bool Fbdev::open(const char* path, std::string* error) {
    close();

    const std::string device = resolve_fbdev_device(path);
    fd_ = ::open(device.c_str(), O_RDWR);
    if (fd_ < 0) {
        if (error) {
            *error = "open " + device + ": " + std::strerror(errno);
        }
        return false;
    }

    struct fb_var_screeninfo var{};
    struct fb_fix_screeninfo fix{};
    if (::ioctl(fd_, FBIOGET_VSCREENINFO, &var) != 0 ||
        ::ioctl(fd_, FBIOGET_FSCREENINFO, &fix) != 0) {
        if (error) {
            *error = "ioctl fbdev failed on " + device + ": " + std::strerror(errno);
        }
        close();
        return false;
    }

    info_ = FramebufferInfo{static_cast<int>(var.xres), static_cast<int>(var.yres),
                             static_cast<int>(var.bits_per_pixel), var.red.offset,
                             var.green.offset, var.blue.offset};

    // The panel is fixed at 320x170 RGB565; anything else means we opened the
    // wrong framebuffer (e.g. an HDMI or console framebuffer).
    if (info_.width != kPanelWidth || info_.height != kPanelHeight) {
        if (error) {
            *error = "unexpected fb geometry on " + device + ": " +
                     std::to_string(info_.width) + "x" + std::to_string(info_.height);
        }
        close();
        return false;
    }
    if (info_.bpp != 16 || info_.r_off != kExpectedROffset ||
        info_.g_off != kExpectedGO || info_.b_off != kExpectedBOffset) {
        if (error) {
            *error = "unexpected fb layout on " + device + ": bpp=" +
                     std::to_string(info_.bpp) + " offsets=" +
                     std::to_string(info_.r_off) + "/" + std::to_string(info_.g_off) + "/" +
                     std::to_string(info_.b_off);
        }
        close();
        return false;
    }

    staging_.assign(kFrameBytes, 0);
    return true;
}

bool Fbdev::open(std::string* error) {
    return open(nullptr, error);
}

void Fbdev::close() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    info_ = FramebufferInfo{};
    staging_.clear();
}

bool Fbdev::write_frame(const uint16_t* rgb565, size_t pixel_count) {
    if (fd_ < 0 || rgb565 == nullptr || staging_.empty()) {
        return false;
    }
    const size_t bytes = pixel_count * 2;
    if (bytes > staging_.size()) {
        return false;
    }
    std::memcpy(staging_.data(), rgb565, bytes);
    if (bytes < staging_.size()) {
        std::memset(staging_.data() + bytes, 0, staging_.size() - bytes);
    }
    // One pwrite per frame at offset 0. A plain write() succeeds once and
    // then fails with ENOSPC; an mmap store is never used.
    const ssize_t written = ::pwrite(fd_, staging_.data(), staging_.size(), 0);
    return written == static_cast<ssize_t>(staging_.size());
}

bool Fbdev::set_backlight(int percent) {
    const std::string dir = find_backlight_dir();
    const std::string max_line = read_first_line(dir + "/max_brightness");
    if (max_line.empty()) {
        return false;
    }
    const int max_brightness = std::atoi(max_line.c_str());
    if (max_brightness <= 0) {
        return false;
    }
    const int value = scale_backlight(percent, max_brightness);

    const int fd = ::open((dir + "/brightness").c_str(), O_WRONLY | O_TRUNC);
    if (fd < 0) {
        return false;
    }
    const std::string payload = std::to_string(value) + "\n";
    const ssize_t written = ::write(fd, payload.data(), payload.size());
    ::close(fd);
    return written == static_cast<ssize_t>(payload.size());
}

#else  // !defined(__linux__)

bool Fbdev::open(const char* path, std::string* error) {
    if (error) {
        *error = "fbdev is only available on Linux";
    }
    return false;
}

bool Fbdev::open(std::string* error) {
    return open(nullptr, error);
}

void Fbdev::close() {
    fd_ = -1;
    info_ = FramebufferInfo{};
    staging_.clear();
}

bool Fbdev::write_frame(const uint16_t* rgb565, size_t pixel_count) {
    return false;
}

bool Fbdev::set_backlight(int percent) {
    return false;
}

#endif  // defined(__linux__)

}  // namespace platform
}  // namespace az
