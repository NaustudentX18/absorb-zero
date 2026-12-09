// The drawing primitives and Material 3 theme bridge shared by every screen.

#include "shell_state.h"

#include "asset_manager.h"
#include "cover_accent.h"
#include "cover_cache.h"
#include "presets.h"

#include "src/draw/lv_image_decoder_private.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace sc::app {

Shell* g = nullptr;

namespace {

lv_color_t hex(uint32_t v) { return lv_color_hex(v); }

bool is_dark() { return !g || g->settings.dark; }

uint32_t pack_rgb(const sc::theme::Rgb& c) {
    return (static_cast<uint32_t>(c.r) << 16) | (static_cast<uint32_t>(c.g) << 8) |
           static_cast<uint32_t>(c.b);
}

bool has_non_latin_utf8(const std::string& text) {
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char b = static_cast<unsigned char>(text[i]);
        if (b >= 0xE0) return true;  // 3+ byte UTF-8 (CJK, symbols, etc.)
    }
    return false;
}

const lv_font_t* cjk_fallback_font() {
#if !USE_DESKTOP
    static const lv_font_t* cached = nullptr;
    static bool tried = false;
    if (!tried && g && g->assets) {
        tried = true;
        cached = g->assets->load_standard_font(12, ::app::StandardFontWeight::Regular);
    }
    return cached;
#else
    return nullptr;
#endif
}

std::string sanitize_single_line(const char* text) {
    std::string flat = text ? text : "";
    for (char& c : flat) {
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    }
    return flat;
}

sc::theme::Rgb preset_seed_rgb() {
    if (g) {
        for (const auto& preset : sc::theme::presets()) {
            if (g->settings.theme == preset.id) {
                return preset.color;
            }
        }
    }
    return sc::theme::Rgb{0x4D, 0xB6, 0xAC};
}

// Extracts and caches the raw dominant accent RGB from a book's cached cover art.
bool extract_book_seed(const std::string& item_id, sc::theme::Rgb* out_rgb) {
    if (!g || item_id.empty() || g->settings.token.empty()) return false;

    static std::unordered_map<std::string, sc::theme::Rgb> cache_map;
    static std::unordered_map<std::string, bool> miss_map;

    if (const auto it = cache_map.find(item_id); it != cache_map.end()) {
        *out_rgb = it->second;
        return true;
    }

    sc::data::CoverCache cache(g->settings.stream, g->settings.token);
    std::string path = cache.cached(item_id, kCoverPlayer);
    if (path.empty()) path = cache.cached(item_id, kCoverLarge);
    if (path.empty()) path = cache.cached(item_id, kCoverGrid);
    if (path.empty()) path = cache.cached(item_id, kCoverWidth);
    if (path.empty()) return false;

    // Avoid repeatedly failing on corrupt files, but allow retrying once a file appears.
    if (miss_map.count(item_id)) return false;

    lv_image_decoder_dsc_t dsc{};
    const std::string src = "A:" + path;
    if (lv_image_decoder_open(&dsc, src.c_str(), nullptr) != LV_RESULT_OK) {
        miss_map[item_id] = true;
        return false;
    }

    bool ok = false;
    sc::theme::Rgb extracted{};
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
        if (converted && sc::theme::extract_cover_accent(rgb.data(), w, h, &extracted)) {
            ok = true;
        }
    }
    lv_image_decoder_close(&dsc);

    if (ok) {
        if (cache_map.size() > 64) cache_map.clear();
        cache_map[item_id] = extracted;
        *out_rgb = extracted;
        return true;
    }
    miss_map[item_id] = true;
    return false;
}

// The LVGL file-system driver that serves cached cover images.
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

const lv_font_t* font_10() {
#if LV_FONT_MONTSERRAT_10
    return &lv_font_montserrat_10;
#else
    return LV_FONT_DEFAULT;
#endif
}

const lv_font_t* font_12() {
#if LV_FONT_MONTSERRAT_12
    return &lv_font_montserrat_12;
#else
    return LV_FONT_DEFAULT;
#endif
}

const lv_font_t* font_14() {
#if LV_FONT_MONTSERRAT_14
    return &lv_font_montserrat_14;
#else
    return LV_FONT_DEFAULT;
#endif
}

const lv_font_t* icon_font_12() {
    static lv_font_t* cached = nullptr;
    static bool tried = false;
    if (!tried && g && g->assets) {
        tried = true;
        cached = g->assets->load_font("Phosphor-Fill.ttf", 12);
    }
    return cached ? cached : font_12();
}

lv_obj_t* label_sized(lv_obj_t* parent, int x, int y, int w, int h, const char* text,
                      uint32_t color, const lv_font_t* f, bool wrap) {
    auto* l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, h);
    lv_obj_set_style_pad_all(l, 0, 0);
    lv_obj_set_style_text_line_space(l, 1, 0);
    lv_label_set_long_mode(l, wrap ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
    const std::string flat = sanitize_single_line(text);
    lv_label_set_text(l, flat.c_str());
    lv_obj_set_style_text_color(l, hex(color), 0);
    const lv_font_t* chosen = f ? f : font_12();
    if (has_non_latin_utf8(flat)) {
        if (const lv_font_t* cjk = cjk_fallback_font()) {
            chosen = cjk;
        }
    }
    lv_obj_set_style_text_font(l, chosen, 0);
    return l;
}

lv_obj_t* label(lv_obj_t* parent, int x, int y, int w, const char* text, uint32_t color) {
    return label_sized(parent, x, y, w, 16, text, color, font_12(), false);
}

lv_obj_t* icon_label(lv_obj_t* parent, int x, int y, const char* glyph, uint32_t color) {
    auto* l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_pad_all(l, 0, 0);
    lv_label_set_text(l, glyph ? glyph : "");
    lv_obj_set_style_text_color(l, hex(color), 0);
    lv_obj_set_style_text_font(l, icon_font_12(), 0);
    return l;
}

lv_obj_t* fill(lv_obj_t* parent, int x, int y, int w, int h, uint32_t color) {
    auto* o = lv_obj_create(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

lv_obj_t* round_rect(lv_obj_t* parent, int x, int y, int w, int h, int radius, uint32_t bg,
                     int border_w, uint32_t border_col) {
    auto* o = lv_obj_create(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, border_w, 0);
    if (border_w > 0) {
        lv_obj_set_style_border_color(o, hex(border_col), 0);
    }
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

lv_obj_t* pill(lv_obj_t* parent, int x, int y, int h, const char* text, uint32_t bg,
               uint32_t fg, const lv_font_t* f, int pad_x) {
    const lv_font_t* used = f ? f : font_10();
    const std::string flat = sanitize_single_line(text);
    lv_point_t sz{};
    lv_text_get_size(&sz, flat.c_str(), used, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const int w = std::max(16, static_cast<int>(sz.x) + pad_x * 2);
    auto* box = round_rect(parent, x, y, w, h, h / 2, bg);
    const int text_y = std::max(0, (h - static_cast<int>(sz.y)) / 2);
    label_sized(box, pad_x, text_y, w - pad_x * 2, h - text_y, flat.c_str(), fg, used, false);
    return box;
}

lv_obj_t* progress_bar(lv_obj_t* parent, int x, int y, int w, int h, float frac,
                       uint32_t track_color, uint32_t fill_color, lv_obj_t** out_fill) {
    const int rad = std::max(1, h / 2);
    auto* track = round_rect(parent, x, y, w, h, rad, track_color);
    const float clamped = std::clamp(frac, 0.0f, 1.0f);
    const int fw = clamped <= 0.0f ? 0 : std::max(h, static_cast<int>(w * clamped));
    auto* bar = round_rect(track, 0, 0, std::min(w, fw), h, rad, fill_color);
    if (fw == 0) lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
    if (out_fill) *out_fill = bar;
    return track;
}

uint32_t blend_rgb(uint32_t a, uint32_t b, int pct_b) {
    const int p = std::clamp(pct_b, 0, 100);
    const int q = 100 - p;
    const uint32_t r = (((a >> 16) & 0xFF) * q + ((b >> 16) & 0xFF) * p) / 100;
    const uint32_t gr = (((a >> 8) & 0xFF) * q + ((b >> 8) & 0xFF) * p) / 100;
    const uint32_t bl = ((a & 0xFF) * q + (b & 0xFF) * p) / 100;
    return (r << 16) | (gr << 8) | bl;
}

sc::theme::ColorScheme active_scheme() {
    const bool dark = is_dark();
    if (g && g->settings.theme == "cover" && !g->current.id.empty()) {
        sc::theme::Rgb seed{};
        if (extract_book_seed(g->current.id, &seed)) {
            return sc::theme::scheme_from_cover(seed, dark);
        }
    }
    return sc::theme::scheme_from_seed(preset_seed_rgb(), dark);
}

sc::theme::ColorScheme book_scheme(const std::string& item_id) {
    const bool dark = is_dark();
    if (!item_id.empty()) {
        sc::theme::Rgb seed{};
        if (extract_book_seed(item_id, &seed)) {
            return sc::theme::scheme_from_cover(seed, dark);
        }
    }
    return active_scheme();
}

uint32_t accent_color() { return pack_rgb(active_scheme().primary); }

uint32_t on_accent_color() { return pack_rgb(active_scheme().on_primary); }

uint32_t bg_color() { return pack_rgb(active_scheme().surface); }

uint32_t card_color() { return pack_rgb(active_scheme().surface_container_low); }

uint32_t card_high_color() { return pack_rgb(active_scheme().surface_container_high); }

uint32_t border_color() {
    if (is_dark()) {
        return blend_rgb(bg_color(), pack_rgb(active_scheme().outline), 30);
    }
    return blend_rgb(bg_color(), pack_rgb(active_scheme().outline), 40);
}

uint32_t text_primary() { return is_dark() ? 0xFFFFFF : pack_rgb(active_scheme().on_surface); }

uint32_t text_secondary() { return pack_rgb(active_scheme().on_surface_variant); }

uint32_t text_muted() {
    return is_dark() ? blend_rgb(bg_color(), pack_rgb(active_scheme().on_surface_variant), 58)
                     : blend_rgb(bg_color(), pack_rgb(active_scheme().on_surface_variant), 65);
}

uint32_t error_color() { return is_dark() ? 0xF28B82 : pack_rgb(active_scheme().error); }

uint32_t sel_color() {
    const auto s = active_scheme();
    if (is_dark()) {
        return blend_rgb(pack_rgb(s.surface_container_low), pack_rgb(s.primary), 22);
    }
    return blend_rgb(pack_rgb(s.surface), pack_rgb(s.primary), 18);
}

uint32_t tonal_wash_color(const std::string& item_id) {
    if (!g || g->settings.glow == "off") return card_color();
    const auto s = book_scheme(item_id);
    const int pct = (g->settings.glow == "vivid") ? 40 : 18;
    return blend_rgb(pack_rgb(s.surface_container_low), pack_rgb(s.primary_container), pct);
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

void draw_cover(lv_obj_t* scr, int x, int y, int size, const std::string& path, bool selected,
                int radius) {
    if (path.empty()) {
        round_rect(scr, x, y, size, size, radius, selected ? sel_color() : card_high_color(), 1,
                   selected ? accent_color() : border_color());
        if (size >= 24) {
            label_sized(scr, x + (size - 12) / 2, y + (size - 12) / 2, 14, 14, LV_SYMBOL_AUDIO,
                        selected ? accent_color() : text_muted(), font_12(), false);
        }
        return;
    }
    auto* img = lv_image_create(scr);
    lv_obj_set_pos(img, x, y);
    lv_obj_set_size(img, size, size);
    lv_obj_set_style_radius(img, radius, 0);
    lv_obj_set_style_clip_corner(img, true, 0);
    const std::string src = "A:" + path;
    lv_image_set_src(img, src.c_str());
    if (selected) {
        lv_obj_set_style_border_width(img, 1, 0);
        lv_obj_set_style_border_color(img, hex(accent_color()), 0);
    }
}

std::string cover_path(const sc::data::Book& book, int width) {
    if (!g || book.id.empty() || g->settings.token.empty()) return {};
    sc::data::CoverCache cache(g->settings.stream, g->settings.token);
    std::string p = cache.cached(book.id, width);
    if (!p.empty()) return p;
    // Fallback to any already-cached size so covers appear immediately while
    // the exact size downloads in the background.
    if (width != kCoverGrid) {
        p = cache.cached(book.id, kCoverGrid);
        if (!p.empty()) return p;
    }
    if (width != kCoverWidth) {
        p = cache.cached(book.id, kCoverWidth);
        if (!p.empty()) return p;
    }
    return {};
}

}  // namespace sc::app
