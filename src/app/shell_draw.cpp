// The drawing primitives every screen shares.
//
// The shell draws straight into the LVGL screen instead of building a widget
// tree: the panel is 320x170 and a flat list of labels is both simpler and
// faster than nested containers at that size.

#include "shell_state.h"

#include "cover_accent.h"
#include "cover_cache.h"
#include "presets.h"

#include "src/draw/lv_image_decoder_private.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace az::app {

Shell* g = nullptr;

namespace {

lv_color_t hex(uint32_t v) { return lv_color_hex(v); }

const lv_font_t* font() {
#if LV_FONT_MONTSERRAT_12
    return &lv_font_montserrat_12;
#else
    return LV_FONT_DEFAULT;
#endif
}

bool is_dark() { return !g || g->settings.dark; }

uint32_t pack_rgb(const az::theme::Rgb& c) {
    return (static_cast<uint32_t>(c.r) << 16) | (static_cast<uint32_t>(c.g) << 8) |
           static_cast<uint32_t>(c.b);
}

// Extracts an accent colour from a cached cover file via LVGL's JPEG decoder.
// Cached per (book_id, dark) so redraws never re-decode.
uint32_t cover_accent_color() {
    static std::string cached_id;
    static bool cached_dark = true;
    static uint32_t cached_rgb = 0x4DB6AC;

    if (!g || g->current.id.empty() || g->settings.token.empty()) {
        return 0x4DB6AC;
    }
    if (cached_id == g->current.id && cached_dark == g->settings.dark) {
        return cached_rgb;
    }

    az::data::CoverCache cache(g->settings.stream, g->settings.token);
    std::string path = cache.cached(g->current.id, kCoverPlayer);
    if (path.empty()) path = cache.cached(g->current.id, kCoverLarge);
    if (path.empty()) path = cache.cached(g->current.id, kCoverWidth);
    if (path.empty()) {
        return 0x4DB6AC;
    }

    lv_image_decoder_dsc_t dsc{};
    const std::string src = "A:" + path;
    if (lv_image_decoder_open(&dsc, src.c_str(), nullptr) != LV_RESULT_OK) {
        return 0x4DB6AC;
    }

    uint32_t result = 0x4DB6AC;
    const lv_draw_buf_t* buf = dsc.decoded;
    if (buf && buf->data && buf->header.w > 0 && buf->header.h > 0) {
        const int w = static_cast<int>(buf->header.w);
        const int h = static_cast<int>(buf->header.h);
        const uint32_t stride = buf->header.stride;
        const auto cf = static_cast<lv_color_format_t>(buf->header.cf);
        std::vector<uint8_t> rgb(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
        bool converted = true;
        for (int y = 0; y < h && converted; ++y) {
            const uint8_t* row = buf->data + static_cast<size_t>(y) * stride;
            uint8_t* dst = rgb.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3;
            for (int x = 0; x < w; ++x) {
                if (cf == LV_COLOR_FORMAT_RGB888) {
                    // LVGL RGB888 is BGR in memory.
                    dst[x * 3 + 0] = row[x * 3 + 2];
                    dst[x * 3 + 1] = row[x * 3 + 1];
                    dst[x * 3 + 2] = row[x * 3 + 0];
                } else if (cf == LV_COLOR_FORMAT_XRGB8888 || cf == LV_COLOR_FORMAT_ARGB8888) {
                    dst[x * 3 + 0] = row[x * 4 + 2];
                    dst[x * 3 + 1] = row[x * 4 + 1];
                    dst[x * 3 + 2] = row[x * 4 + 0];
                } else if (cf == LV_COLOR_FORMAT_RGB565) {
                    const uint16_t px = static_cast<uint16_t>(row[x * 2]) |
                                        (static_cast<uint16_t>(row[x * 2 + 1]) << 8);
                    dst[x * 3 + 0] = static_cast<uint8_t>(((px >> 11) & 0x1F) * 255 / 31);
                    dst[x * 3 + 1] = static_cast<uint8_t>(((px >> 5) & 0x3F) * 255 / 63);
                    dst[x * 3 + 2] = static_cast<uint8_t>((px & 0x1F) * 255 / 31);
                } else {
                    converted = false;
                    break;
                }
            }
        }
        az::theme::Rgb extracted{};
        if (converted && az::theme::extract_cover_accent(rgb.data(), w, h, &extracted)) {
            if (g->settings.dark) {
                extracted = az::theme::vivid_in_dark(extracted);
            }
            result = pack_rgb(extracted);
        }
    }
    lv_image_decoder_close(&dsc);

    cached_id = g->current.id;
    cached_dark = g->settings.dark;
    cached_rgb = result;
    return cached_rgb;
}

// The LVGL file-system driver that serves cached cover images. LVGL opens a
// path with a driver letter; "A:/path" reaches the real file.
void* fs_open(lv_fs_drv_t*, const char* path, lv_fs_mode_t) {
    std::string full = path ? path : "";
    if (!full.empty() && full[0] != '/') full.insert(full.begin(), '/');
    return std::fopen(full.c_str(), "rb");
}

lv_fs_res_t fs_close(lv_fs_drv_t*, void* file) {
    if (file) std::fclose(static_cast<FILE*>(file));
    return LV_FS_RES_OK;
}

lv_fs_res_t fs_read(lv_fs_drv_t*, void* file, void* buf, uint32_t btr, uint32_t* br) {
    *br = static_cast<uint32_t>(std::fread(buf, 1, btr, static_cast<FILE*>(file)));
    return LV_FS_RES_OK;
}

lv_fs_res_t fs_seek(lv_fs_drv_t*, void* file, uint32_t pos, lv_fs_whence_t whence) {
    const int origin =
        whence == LV_FS_SEEK_END ? SEEK_END : whence == LV_FS_SEEK_CUR ? SEEK_CUR : SEEK_SET;
    return std::fseek(static_cast<FILE*>(file), static_cast<long>(pos), origin) == 0
               ? LV_FS_RES_OK
               : LV_FS_RES_UNKNOWN;
}

lv_fs_res_t fs_tell(lv_fs_drv_t*, void* file, uint32_t* pos) {
    const long at = std::ftell(static_cast<FILE*>(file));
    *pos = at < 0 ? 0 : static_cast<uint32_t>(at);
    return LV_FS_RES_OK;
}

}  // namespace

void label(lv_obj_t* parent, int x, int y, int w, const char* text, uint32_t color) {
    auto* l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, 16);
    lv_obj_set_style_pad_all(l, 0, 0);
    lv_obj_set_style_text_line_space(l, 0, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    // A title from the server can hold a newline, which would push a second
    // line over the row below. A row is one line tall, so the newline
    // becomes a space.
    std::string flat = text ? text : "";
    for (char& c : flat) {
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    }
    lv_label_set_text(l, flat.c_str());
    lv_obj_set_style_text_color(l, hex(color), 0);
    lv_obj_set_style_text_font(l, font(), 0);
}

void fill(lv_obj_t* parent, int x, int y, int w, int h, uint32_t color) {
    auto* o = lv_obj_create(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}

uint32_t accent_color() {
    if (g) {
        if (g->settings.theme == "cover") {
            return cover_accent_color();
        }
        for (const auto& preset : az::theme::presets()) {
            if (g->settings.theme == preset.id) {
                return pack_rgb(preset.color);
            }
        }
    }
    return 0x4DB6AC;
}

uint32_t bg_color() { return is_dark() ? 0x0E0E0E : 0xF5F5F5; }

uint32_t card_color() { return is_dark() ? 0x161616 : 0xE6E6E6; }

uint32_t border_color() { return is_dark() ? 0x2A2A2A : 0xCCCCCC; }

uint32_t text_primary() { return is_dark() ? 0xFFFFFF : 0x121212; }

uint32_t text_secondary() { return is_dark() ? 0xE6E6E6 : 0x2B2B2B; }

uint32_t text_muted() { return is_dark() ? 0x8A8A8A : 0x666666; }

uint32_t sel_color() {
    const uint32_t ac = accent_color();
    const uint32_t ar = (ac >> 16) & 0xFF;
    const uint32_t ag = (ac >> 8) & 0xFF;
    const uint32_t ab = ac & 0xFF;
    if (is_dark()) {
        // 22% accent over dark surface 0x161616
        const uint32_t r = (ar * 22 + 0x16 * 78) / 100;
        const uint32_t gr = (ag * 22 + 0x16 * 78) / 100;
        const uint32_t b = (ab * 22 + 0x16 * 78) / 100;
        return (r << 16) | (gr << 8) | b;
    }
    // 20% accent over light surface 0xF5F5F5
    const uint32_t r = (ar * 20 + 0xF5 * 80) / 100;
    const uint32_t gr = (ag * 20 + 0xF5 * 80) / 100;
    const uint32_t b = (ab * 20 + 0xF5 * 80) / 100;
    return (r << 16) | (gr << 8) | b;
}

void ensure_fs() {
    static bool ready = false;
    if (ready) return;
    ready = true;
    static lv_fs_drv_t drv;
    lv_fs_drv_init(&drv);
    drv.letter = 'A';
    drv.open_cb = fs_open;
    drv.close_cb = fs_close;
    drv.read_cb = fs_read;
    drv.seek_cb = fs_seek;
    drv.tell_cb = fs_tell;
    lv_fs_drv_register(&drv);
}

void draw_cover(lv_obj_t* scr, int x, int y, int size, const std::string& path, bool selected) {
    if (path.empty()) {
        // The art has not arrived yet. A dim square keeps the row the same
        // shape, so nothing jumps when it does.
        fill(scr, x, y, size, size, selected ? sel_color() : card_color());
        return;
    }
    auto* img = lv_image_create(scr);
    lv_obj_set_pos(img, x, y);
    lv_obj_set_size(img, size, size);
    const std::string src = "A:" + path;
    lv_image_set_src(img, src.c_str());
}

std::string cover_path(const az::data::Book& book) {
    if (!g || book.id.empty() || g->settings.token.empty()) return {};
    az::data::CoverCache cache(g->settings.stream, g->settings.token);
    // Only a cover that is already on the device. Fetching one belongs in
    // the background pass, because a draw must never wait for the network.
    return cache.cached(book.id, kCoverWidth);
}

}  // namespace az::app
