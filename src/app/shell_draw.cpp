// The drawing primitives every screen shares.
//
// The shell draws straight into the LVGL screen instead of building a widget
// tree: the panel is 320x170 and a flat list of labels is both simpler and
// faster than nested containers at that size.

#include "shell_state.h"

#include "cover_cache.h"
#include "presets.h"

#include <cstdio>
#include <string>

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
    // The colour the theme setting names. A theme that does not exist falls
    // back to the default, so the screen never draws an undefined colour.
    if (g) {
        for (const auto& preset : az::theme::presets()) {
            if (g->settings.theme == preset.id) {
                return (static_cast<uint32_t>(preset.color.r) << 16) |
                       (static_cast<uint32_t>(preset.color.g) << 8) |
                       static_cast<uint32_t>(preset.color.b);
            }
        }
    }
    return 0x4DB6AC;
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
        fill(scr, x, y, size, size, selected ? 0x24302E : 0x1A1A1A);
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
