/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

// Host test for the framebuffer geometry and the device resolver. It touches
// no hardware: only the pure helpers are exercised.

#include "platform/fbdev.h"

#include <cassert>
#include <cstdlib>
#include <string>

namespace {

// Realistic /proc/fb snippets: the kernel prints "<index> : <id>" or
// "fb<index> : <id>" depending on version.
const char* kProcFbPanel = "fb1 : st7789v\n";

const char* kProcFbNoPanel = "fb0 : drmfb\nfb1 : st7789v_m5stack\n";

// The FogoPuter names its panel "panel-mipi-dbid".
const char* kProcFbMipi = "0 panel-mipi-dbid\n";

// A machine with an HDMI output as well must still pick the panel.
const char* kProcFbHdmiAndPanel = "0 : drmfb\n1 : st7789v\n";

}  // namespace

int main() {
    // The device panel is exactly 320x170 at 16 bpp.
    assert(az::platform::kPanelWidth == 320);
    assert(az::platform::kPanelHeight == 170);
    assert(az::platform::kFrameBytes == 108800);
    // RGB565 offsets are asserted at open time, but the expected values are constants.
    assert(az::platform::kExpectedROffset == 11);
    assert(az::platform::kExpectedGO == 5);
    assert(az::platform::kExpectedBOffset == 0);

    // One frame is exactly 320 * 170 RGB565 pixels.
    assert(az::platform::kFramePixels == 54400);
    assert(az::platform::kFramePixels * 2 == az::platform::kFrameBytes);

    // The panel is not necessarily /dev/fb0: the resolver must pick the
    // framebuffer whose id names the ST7789V.
    assert(az::platform::select_panel_fbdev(kProcFbPanel) == "/dev/fb1");
    assert(az::platform::select_panel_fbdev(kProcFbNoPanel) == "/dev/fb1");
    assert(az::platform::select_panel_fbdev(kProcFbMipi) == "/dev/fb0");
    assert(az::platform::select_panel_fbdev(kProcFbHdmiAndPanel) == "/dev/fb1");
    assert(az::platform::select_panel_fbdev("fb0 : drmfb\n").empty());
    assert(az::platform::select_panel_fbdev("").empty());

    // An explicit path always wins over the environment and /proc/fb.
    assert(az::platform::resolve_fbdev_device("/dev/fb7") == "/dev/fb7");

    // Without an explicit path the environment variable is honoured.
    ::setenv("LV_LINUX_FBDEV_DEVICE", "/dev/fb5", 1);
    assert(az::platform::resolve_fbdev_device(nullptr) == "/dev/fb5");
    assert(az::platform::resolve_fbdev_device("") == "/dev/fb5");
    ::unsetenv("LV_LINUX_FBDEV_DEVICE");

    // Backlight scaling is clamped at both ends and honours the panel range.
    assert(az::platform::scale_backlight(0, 255) == 0);
    assert(az::platform::scale_backlight(100, 255) == 255);
    assert(az::platform::scale_backlight(50, 255) == 127);
    assert(az::platform::scale_backlight(-10, 255) == 0);
    assert(az::platform::scale_backlight(200, 255) == 255);
    assert(az::platform::scale_backlight(50, 0) == 0);

    return 0;
}
