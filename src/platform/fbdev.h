/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sc {
namespace platform {

// The Cardputer Zero panel is a 1.9" ST7789V driving 320x170 pixels in
// RGB565 (R@11, G@5, B@0). One full frame is therefore 320 * 170 * 2 bytes.
constexpr int kPanelWidth = 320;
constexpr int kPanelHeight = 170;
constexpr std::size_t kFrameBytes = 108800;

// Bit offsets the driver must report, verified at open() time.
constexpr std::uint32_t kExpectedROffset = 11;
constexpr std::uint32_t kExpectedGO = 5;
constexpr std::uint32_t kExpectedBOffset = 0;

// Number of RGB565 pixels in one frame.
constexpr std::size_t kFramePixels =
    static_cast<std::size_t>(kPanelWidth) * static_cast<std::size_t>(kPanelHeight);

static_assert(kFramePixels * 2 == kFrameBytes, "frame size must match 320x170 RGB565");

struct FramebufferInfo {
    int width{0};
    int height{0};
    int bpp{0};
    std::uint32_t r_off{0};
    std::uint32_t g_off{0};
    std::uint32_t b_off{0};
};

// Chooses the framebuffer device to drive.
//
// Resolution order:
//   1. `explicit_path` when it is non-null and non-empty.
//   2. $LV_LINUX_FBDEV_DEVICE when set and non-empty.
//   3. A /proc/fb scan for the ST7789V panel, yielding /dev/fbN.
//   4. /dev/fb0 as the last resort.
//
// Step 3 matters because /dev/fb0 is not guaranteed to be the small display:
// on the Cardputer Zero the panel is usually /dev/fb1 while /dev/fb0 belongs
// to another framebuffer.
std::string resolve_fbdev_device(const char* explicit_path = nullptr);

// Pure helper: picks the /dev/fbN that belongs to the ST7789V panel out of
// the contents of /proc/fb. Returns an empty string when no such entry
// exists. Kept separate from the file system so it stays unit-testable.
std::string select_panel_fbdev(const std::string& proc_fb_text);

// Pure helper: maps a 0..100 percent request onto the panel's brightness
// range, clamping both ends.
int scale_backlight(int percent, int max_brightness);

class Fbdev {
public:
    Fbdev() = default;
    ~Fbdev();

    Fbdev(const Fbdev&) = delete;
    Fbdev& operator=(const Fbdev&) = delete;

    // Opens `path` and asserts the panel geometry/layout. On failure the
    // device is left closed and `error` (when given) describes why.
    bool open(const char* path, std::string* error);

    // Opens the device chosen by resolve_fbdev_device().
    bool open(std::string* error);

    void close();

    const FramebufferInfo& info() const { return info_; }

    bool is_open() const { return fd_ >= 0; }

    // Pushes one frame. Exactly one pwrite(fd, buf, 108800, 0) is issued per
    // call: the framebuffer rejects plain write() after the first frame and
    // must never be poked through an mmap store.
    bool write_frame(const std::uint16_t* rgb565, std::size_t pixel_count);

    // Sets the backlight to `percent` (0..100) of the panel's maximum.
    bool set_backlight(int percent);

private:
    int fd_ = -1;
    FramebufferInfo info_{};
    std::vector<std::uint8_t> staging_;  // one frame, kFrameBytes bytes
};

}  // namespace platform
}  // namespace sc
