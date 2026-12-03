#include "absorb_shell.h"

#include "key_router.h"
#include "settings_store.h"
#include "abs_client.h"
#include "http.h"
#include "json.h"
#include "player.h"
#include "linux_input.h"
#include "presets.h"
#include "screenshot_service.h"
#include "lvgl.h"

#include "cover_cache.h"
#include "download_manager.h"
#include "filter.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace az::app {
namespace {

constexpr int kW = 320;
constexpr int kH = 170;
constexpr int kTabH = 18;

enum class Tab { Home, Library, Player, Stats, Settings, Detail };
constexpr const char* kTabName[] = {"Home", "Library", "Play", "Stats", "Set"};

struct Shell {
    Settings settings;
    az::data::AbsClient client;
    az::audio::Player player;
    std::vector<az::data::Shelf> shelves;
    std::vector<az::data::Book> books;
    std::vector<az::data::Book> all_books;
    az::data::Book current;
    std::string status = "Connecting";
    std::string search;
    bool search_focus = false;
    bool chapters_open = false;
    int chapter_row = 0;
    int sleep_minutes = 0;
    std::vector<az::data::Book> queue;
    Tab tab = Tab::Home;
    int row = 0;
    int tab_index = 0;
    int settings_row = 0;
    double stats_total = 0;
    bool loaded = false;
};

Shell* g = nullptr;

lv_color_t hex(uint32_t v) { return lv_color_hex(v); }

const lv_font_t* font() {
#if LV_FONT_MONTSERRAT_12
    return &lv_font_montserrat_12;
#else
    return LV_FONT_DEFAULT;
#endif
}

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
    const int origin = whence == LV_FS_SEEK_END ? SEEK_END : whence == LV_FS_SEEK_CUR ? SEEK_CUR : SEEK_SET;
    return std::fseek(static_cast<FILE*>(file), static_cast<long>(pos), origin) == 0 ? LV_FS_RES_OK
                                                                                     : LV_FS_RES_UNKNOWN;
}
lv_fs_res_t fs_tell(lv_fs_drv_t*, void* file, uint32_t* pos) {
    const long at = std::ftell(static_cast<FILE*>(file));
    *pos = at < 0 ? 0 : static_cast<uint32_t>(at);
    return LV_FS_RES_OK;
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
std::string cover_path(const az::data::Book& book) {
    if (!g || book.id.empty() || g->settings.token.empty()) return {};
    az::data::CoverCache cache(g->settings.stream, g->settings.token);
    std::string path;
    if (!cache.ensure(book.id, 48, &path, nullptr)) return {};
    return path;
}

void label(lv_obj_t* parent, int x, int y, int w, const char* text, uint32_t color) {
    auto* l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, 16);
    lv_obj_set_style_pad_all(l, 0, 0);
    lv_obj_set_style_text_line_space(l, 0, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_label_set_text(l, text ? text : "");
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

int flat_count() {
    int n = 0;
    for (const auto& s : g->shelves) n += static_cast<int>(s.books.size());
    return n;
}

az::data::Book* flat_book(int index) {
    int n = 0;
    for (auto& s : g->shelves) {
        for (auto& b : s.books) {
            if (n == index) return &b;
            ++n;
        }
    }
    return nullptr;
}

void load_library() {
    std::string err;
    if (!g->client.set_server(g->settings.server, g->settings.token)) {
        g->status = "Set server and API token in Settings";
        return;
    }
    g->client.set_stream_base(g->settings.stream);
    if (!g->client.ping(&err)) {
        g->status = err.empty() ? "Server unreachable" : err;
        return;
    }
    std::vector<az::data::Library> libs;
    if (!g->client.list_libraries(&libs, &err) || libs.empty()) {
        g->status = err.empty() ? "No libraries" : err;
        return;
    }
    if (g->settings.library_id.empty()) {
        for (const auto& lib : libs) {
            if (lib.media_type != "podcast") {
                g->settings.library_id = lib.id;
                break;
            }
        }
        if (g->settings.library_id.empty()) g->settings.library_id = libs[0].id;
    }
    g->client.list_shelves(g->settings.library_id, &g->shelves, &err);
    g->client.list_books(g->settings.library_id, &g->books, &err);
    g->all_books = g->books;
    std::vector<az::data::Book> progress;
    if (g->client.get_progress(&progress, &err)) {
        for (auto& book : g->books) {
            for (const auto& p : progress) {
                if (p.id == book.id) {
                    book.progress = p.progress;
                    book.progress_seconds = p.progress_seconds;
                    book.finished = p.finished;
                }
            }
        }
    }
    std::vector<az::data::ListeningSession> sessions;
    g->client.year_stats(2026, &sessions, &g->stats_total, nullptr);
    g->loaded = true;
    g->status = std::to_string(g->books.size()) + " books";
}

void fill_chapters(az::data::Book* book) {
    if (!book || book->id.empty() || !book->chapters.empty() || g->settings.token.empty()) return;
    az::data::Http http;
    const auto res = http.get(g->settings.stream + "/items/" + book->id + "/meta?token=" +
                              az::data::Http::url_encode(g->settings.token));
    az::data::JsonValue v;
    std::string err;
    if (res.status != 200 || !az::data::json_parse(res.body, &v, &err)) return;
    if (const auto* chapters = v.member("chapters"); chapters && chapters->is_array()) {
        for (size_t i = 0; i < chapters->size(); ++i) {
            az::data::Chapter ch;
            if (const auto* s = chapters->at(i).member("start")) ch.start = s->as_double();
            if (const auto* t = chapters->at(i).member("title")) ch.title = t->as_string();
            book->chapters.push_back(std::move(ch));
        }
    }
}

void play_current() {
    if (g->current.id.empty()) return;
    fill_chapters(&g->current);
    g->player.set_speed(g->settings.speed);
    g->player.set_progress_callback([](double seconds, double duration) {
        g->current.progress_seconds = seconds;
        g->current.duration = duration;
        std::string err;
        g->client.set_progress(g->current, seconds, seconds + 2 >= duration && duration > 0, &err);
    });
    const int offset = static_cast<int>(g->current.progress_seconds);
    az::data::DownloadManager downloads;
    if (downloads.is_downloaded(g->current.id)) {
        g->player.open_file(downloads.local_path(g->current.id), g->current.duration);
        g->status = "Playing offline";
    } else {
        g->player.open_stream(g->client.stream_url(g->current.id, offset), g->settings.token,
                              g->current.duration);
        g->status = "Playing";
    }
    g->player.start();
    g->tab = Tab::Player;
    g->tab_index = 2;
}

void draw() {
    auto* scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, hex(0x0E0E0E), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(scr, LV_LAYOUT_NONE);

    for (int i = 0; i < 5; ++i) {
        const bool on = g->tab_index == i && g->tab != Tab::Detail;
        fill(scr, i * 64, 0, 63, kTabH, on ? 0x1A3A36 : 0x161616);
        label(scr, i * 64 + 4, 2, 56, kTabName[i], on ? 0x4DB6AC : 0xC4C4C4);
    }
    fill(scr, 0, kTabH, kW, 1, 0x2A2A2A);
    label(scr, 2, kH - 12, kW - 4, g->status.c_str(), 0x8A8A8A);

    const int y0 = kTabH + 2;
    const int body = kH - y0 - 14;

    if (g->tab == Tab::Home) {
        int y = y0;
        int index = 0;
        for (const auto& shelf : g->shelves) {
            if (y > 148) break;
            label(scr, 4, y, 312, shelf.title.c_str(), 0x4DB6AC);
            y += 20;
            for (const auto& book : shelf.books) {
                if (y > 148) break;
                const bool sel = index == g->row;
                if (sel) fill(scr, 2, y, 316, 18, 0x24302E);
                if (sel) {
                    const std::string path = cover_path(book);
                    if (!path.empty()) {
                        auto* img = lv_image_create(scr);
                        lv_obj_set_pos(img, 4, y);
                        lv_obj_set_size(img, 16, 16);
                        const std::string src = "A:" + path;
                        lv_image_set_src(img, src.c_str());
                    }
                }
                label(scr, sel ? 24 : 6, y + 2, sel ? 290 : 308, book.title.c_str(),
                      sel ? 0xFFFFFF : 0xE6E6E6);
                y += 20;
                ++index;
            }
        }
        if (g->shelves.empty()) label(scr, 8, y0 + 8, 300, g->status.c_str(), 0xE6E6E6);
    } else if (g->tab == Tab::Library) {
        char head[80];
        std::snprintf(head, sizeof(head), g->search_focus ? "Search: %s_" : "Search: %s",
                      g->search.c_str());
        label(scr, 4, y0, 312, head, 0x4DB6AC);
        int y = y0 + 14;
        const int start = std::max(0, g->row - 8);
        for (int i = start; i < static_cast<int>(g->books.size()) && y < y0 + body; ++i) {
            const bool sel = i == g->row;
            if (sel) fill(scr, 2, y, 316, 18, 0x24302E);
            label(scr, 6, y + 2, 308, g->books[static_cast<size_t>(i)].title.c_str(),
                  sel ? 0xFFFFFF : 0xE6E6E6);
            y += 20;
        }
    } else if (g->tab == Tab::Detail) {
        label(scr, 4, y0, 312, g->current.title.c_str(), 0xFFFFFF);
        label(scr, 4, y0 + 14, 312, g->current.author.c_str(), 0x4DB6AC);
        char meta[160];
        std::snprintf(meta, sizeof(meta), "%d  %.0f min  %d ch  %s", g->current.year,
                      g->current.duration / 60.0, g->current.chapter_count,
                      g->current.narrator.c_str());
        label(scr, 4, y0 + 28, 312, meta, 0xC4C4C4);
        label(scr, 4, y0 + 44, 312, g->current.description.c_str(), 0xE6E6E6);
        label(scr, 4, y0 + body - 14, 312, "Enter play   Z/C queue later", 0x8A8A8A);
    } else if (g->tab == Tab::Player) {
        label(scr, 4, y0, 312, g->current.title.empty() ? "Nothing absorbing yet" : g->current.title.c_str(),
              0xFFFFFF);
        label(scr, 4, y0 + 16, 312, g->current.author.c_str(), 0x4DB6AC);
        const double pos = g->player.position();
        const double dur = g->current.duration > 0 ? g->current.duration : g->player.duration();
        const int pct = dur > 0 ? static_cast<int>(pos / dur * 100.0) : 0;
        fill(scr, 8, y0 + 40, 304, 6, 0x2A2A2A);
        fill(scr, 8, y0 + 40, std::max(2, 304 * pct / 100), 6, 0x4DB6AC);
        char times[80];
        std::snprintf(times, sizeof(times), "%d:%02d / %d:%02d   %s   %.1fx",
                      static_cast<int>(pos) / 60, static_cast<int>(pos) % 60,
                      static_cast<int>(dur) / 60, static_cast<int>(dur) % 60,
                      g->player.is_playing() ? "playing" : "paused", g->settings.speed);
        label(scr, 4, y0 + 52, 312, times, 0xE6E6E6);
        char extra[80];
        std::snprintf(extra, sizeof(extra), "sleep %s   queue %zu   chapters %zu",
                      g->sleep_minutes ? (std::to_string(g->sleep_minutes) + "m").c_str() : "off",
                      g->queue.size(), g->current.chapters.size());
        label(scr, 4, y0 + 68, 312, extra, 0xC4C4C4);
        label(scr, 4, y0 + 84, 312, "Up chapters  Down sleep  Space play", 0x8A8A8A);
        if (!g->player.last_error().empty())
            label(scr, 4, y0 + 86, 312, g->player.last_error().c_str(), 0xCC4436);
    } else if (g->tab == Tab::Stats) {
        char line[80];
        std::snprintf(line, sizeof(line), "Listened %.1f h in 2026", g->stats_total / 3600.0);
        label(scr, 4, y0 + 4, 312, line, 0xFFFFFF);
        label(scr, 4, y0 + 22, 312, "From Audiobookshelf listening sessions", 0xC4C4C4);
        int in_progress = 0;
        int finished = 0;
        for (const auto& b : g->books) {
            if (b.finished) ++finished;
            else if (b.progress_seconds > 0) ++in_progress;
        }
        std::snprintf(line, sizeof(line), "%d in progress   %d finished", in_progress, finished);
        label(scr, 4, y0 + 40, 312, line, 0x4DB6AC);
    } else if (g->tab == Tab::Settings) {
        static const char* groups[] = {
            "App", "Automatic downloads", "Badges and buttons", "Browsing", "Casting",
            "Charts", "Color", "Connection", "Covers and text", "Downloading",
            "Get in touch", "Glow", "Goals", "Help", "Libraries", "Logs", "Look",
            "Notification and lock screen", "Player", "Queue", "Rewind on resume",
            "Schedule", "Shake and buttons", "Skipping", "Sorting", "Speed",
            "Storage", "Tools", "When the timer ends"};
        constexpr int n = 29;
        const int start = std::max(0, g->settings_row - 7);
        int y = y0;
        for (int i = start; i < n && y < y0 + body; ++i) {
            const bool sel = i == g->settings_row;
            if (sel) fill(scr, 2, y - 1, 316, 13, 0x24302E);
            label(scr, 6, y, 200, groups[i], sel ? 0xFFFFFF : 0xE6E6E6);
            const char* note = "";
            if (i == 2 || i == 4 || i == 10 || i == 17 || i == 22)
                note = "no hardware";
            else if (i == 6) note = g->settings.theme.c_str();
            else if (i == 7) note = g->settings.token.empty() ? "no token" : "connected";
            else if (i == 25) note = "speed";
            label(scr, 210, y, 100, note, 0x8A8A8A);
            y += 13;
        }
        // settings list ends
    }
    if (g->chapters_open) {
        fill(scr, 0, kTabH, kW, kH - kTabH, 0x0E0E0E);
        label(scr, 4, kTabH + 2, 312, "Chapters", 0x4DB6AC);
        int y = kTabH + 18;
        const int start = std::max(0, g->chapter_row - 5);
        for (int i = start; i < static_cast<int>(g->current.chapters.size()) && y < 150; ++i) {
            const auto& ch = g->current.chapters[static_cast<size_t>(i)];
            if (i == g->chapter_row) fill(scr, 2, y, 316, 16, 0x24302E);
            char line[96];
            std::snprintf(line, sizeof(line), "%d:%02d  %s", static_cast<int>(ch.start) / 60,
                          static_cast<int>(ch.start) % 60, ch.title.c_str());
            label(scr, 6, y, 308, line, 0xE6E6E6);
            y += 18;
        }
        if (g->current.chapters.empty()) label(scr, 6, kTabH + 20, 300, "No chapters", 0xC4C4C4);
    }
}

void clamp_row() {
    int n = 0;
    if (g->tab == Tab::Home) n = flat_count();
    else if (g->tab == Tab::Library) n = static_cast<int>(g->books.size());
    else if (g->tab == Tab::Settings) n = 29;
    if (n <= 0) {
        g->row = 0;
        return;
    }
    if (g->row < 0) g->row = 0;
    if (g->row >= n) g->row = n - 1;
}

void activate() {
    if (g->tab == Tab::Home) {
        if (auto* b = flat_book(g->row)) {
            g->current = *b;
            fill_chapters(&g->current);
            g->tab = Tab::Detail;
        }
    } else if (g->tab == Tab::Library && g->row >= 0 &&
               g->row < static_cast<int>(g->books.size())) {
        g->current = g->books[static_cast<size_t>(g->row)];
        fill_chapters(&g->current);
        g->tab = Tab::Detail;
    } else if (g->tab == Tab::Detail) {
        play_current();
    } else if (g->tab == Tab::Player) {
        std::string err;
        g->client.add_bookmark(g->current.id, g->player.position(), "Bookmark", &err);
        g->status = err.empty() ? "Bookmark added" : err;
    } else if (g->tab == Tab::Settings) {
        if (g->settings_row == 6) {
            const auto& p = az::theme::presets();
            auto it = std::find_if(p.begin(), p.end(), [&](const az::theme::ThemePreset& preset) {
                return g->settings.theme == preset.id;
            });
            if (it == p.end() || ++it == p.end()) it = p.begin();
            g->settings.theme = it->id;
            SettingsStore{}.save(g->settings, nullptr);
        } else if (g->settings_row == 23) {
            g->settings.skip_forward = g->settings.skip_forward >= 45 ? 15 : g->settings.skip_forward + 15;
            g->settings.skip_back = std::max(5, g->settings.skip_forward / 2);
            g->status = "Skip " + std::to_string(g->settings.skip_forward) + "s";
            SettingsStore{}.save(g->settings, nullptr);
        } else if (g->settings_row == 25) {
            const double steps[] = {0.8, 1.0, 1.25, 1.5, 1.75, 2.0};
            double next = steps[0];
            for (double step : steps) if (step > g->settings.speed + 0.01) { next = step; break; }
            g->settings.speed = next;
            g->player.set_speed(next);
            g->status = "Speed changed";
            SettingsStore{}.save(g->settings, nullptr);
        } else if (g->settings_row == 7) {
            g->status = g->settings.token.empty() ? "Export ABS_TOKEN and restart" : "Token saved";
        }
    }
}

void on_routed(RoutedKey key, char ch) {
    if (g->search_focus && g->tab == Tab::Library) {
        if (key == RoutedKey::Back) {
            if (!g->search.empty()) g->search.pop_back();
            else g->search_focus = false;
        } else if (key == RoutedKey::Enter) {
            g->search_focus = false;
            std::string err;
            g->client.search_books(g->settings.library_id, g->search, &g->books, &err);
            g->row = 0;
            g->status = std::to_string(g->books.size()) + " matches";
        } else if (key == RoutedKey::Char && ch) {
            g->search.push_back(ch);
        } else if (key == RoutedKey::Tab) {
            g->search_focus = false;
        }
        draw();
        return;
    }
    if (g->chapters_open) {
        if (key == RoutedKey::Up) --g->chapter_row;
        else if (key == RoutedKey::Down) ++g->chapter_row;
        else if (key == RoutedKey::Back) g->chapters_open = false;
        else if (key == RoutedKey::Enter && !g->current.chapters.empty()) {
            if (g->chapter_row < 0) g->chapter_row = 0;
            if (g->chapter_row >= static_cast<int>(g->current.chapters.size()))
                g->chapter_row = static_cast<int>(g->current.chapters.size()) - 1;
            g->player.seek(g->current.chapters[static_cast<size_t>(g->chapter_row)].start);
            g->chapters_open = false;
            g->status = "Seek chapter";
        }
        if (g->chapter_row < 0) g->chapter_row = 0;
        draw();
        return;
    }
    switch (key) {
        case RoutedKey::Tab:
            if (g->tab == Tab::Library) g->search_focus = true;
            else {
                g->tab_index = (g->tab_index + 1) % 5;
                g->tab = static_cast<Tab>(g->tab_index);
                g->row = 0;
            }
            break;
        case RoutedKey::Left:
            if (g->tab == Tab::Player) {
                g->player.seek(std::max(0.0, g->player.position() - g->settings.skip_back));
            } else if (g->tab != Tab::Detail) {
                g->tab_index = (g->tab_index + 4) % 5;
                g->tab = static_cast<Tab>(g->tab_index);
                g->row = 0;
            }
            break;
        case RoutedKey::Right:
            if (g->tab == Tab::Player) g->player.seek(g->player.position() + g->settings.skip_forward);
            else if (g->tab != Tab::Detail) {
                g->tab_index = (g->tab_index + 1) % 5;
                g->tab = static_cast<Tab>(g->tab_index);
                g->row = 0;
            }
            break;
        case RoutedKey::Up:
            if (g->tab == Tab::Player) g->chapters_open = true;
            else if (g->tab == Tab::Settings) --g->settings_row;
            else --g->row;
            break;
        case RoutedKey::Down:
            if (g->tab == Tab::Player) {
                static const int kSleep[] = {0, 5, 15, 30, 45, 60};
                int next = 0;
                for (int value : kSleep) if (value > g->sleep_minutes) { next = value; break; }
                g->sleep_minutes = next;
                g->player.set_sleep_timer(g->sleep_minutes);
                g->status = g->sleep_minutes ? "Sleep timer set" : "Sleep timer off";
            } else if (g->tab == Tab::Settings) ++g->settings_row;
            else ++g->row;
            break;
        case RoutedKey::Enter:
            activate();
            break;
        case RoutedKey::Back:
            if (g->tab == Tab::Detail || g->tab == Tab::Player) {
                g->tab = static_cast<Tab>(g->tab_index);
            }
            break;
        case RoutedKey::Space:
            if (g->player.is_playing()) g->player.pause();
            else if (!g->current.id.empty()) {
                if (g->tab != Tab::Player) play_current();
                else g->player.start();
            }
            break;
        default:
            if (ch == 'q' && !g->current.id.empty()) {
                g->queue.push_back(g->current);
                g->status = "Queued";
            } else if ((ch == 'a' || ch == 's') && !g->current.id.empty()) {
                az::data::FilterState filter;
                if (ch == 'a') filter.author = g->current.author;
                else filter.series = g->current.series;
                g->books = az::data::apply_filter(g->all_books, filter);
                g->row = 0;
                g->tab = Tab::Library;
                g->tab_index = 1;
                g->status = ch == 'a' ? "Author" : "Series";
            }
            break;
    }
    if (g->settings_row < 0) g->settings_row = 0;
    if (g->settings_row > 28) g->settings_row = 28;
    clamp_row();
    if (g->tab == Tab::Player) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%s  %d:%02d", g->player.is_playing() ? "Playing" : "Paused",
                      static_cast<int>(g->player.position()) / 60,
                      static_cast<int>(g->player.position()) % 60);
        g->status = buf;
    }
    draw();
}

bool on_lvgl_key(uint32_t key, const char*, bool long_pressed, void*) {
    if (long_pressed && key == LV_KEY_ESC) {
        g->player.stop();
        SettingsStore{}.save(g->settings, nullptr);
        return true;
    }
    RoutedKey routed = RoutedKey::None;
    char ch = 0;
    switch (key) {
        case LV_KEY_UP: routed = RoutedKey::Up; break;
        case LV_KEY_DOWN: routed = RoutedKey::Down; break;
        case LV_KEY_LEFT: routed = RoutedKey::Left; break;
        case LV_KEY_RIGHT: routed = RoutedKey::Right; break;
        case LV_KEY_ENTER: routed = RoutedKey::Enter; break;
        case LV_KEY_ESC: routed = RoutedKey::Back; break;
        case LV_KEY_NEXT: routed = RoutedKey::Tab; break;
        case ' ': routed = RoutedKey::Space; break;
        default:
            if (key >= 32 && key < 127) {
                ch = static_cast<char>(key);
                routed = route_key(az::platform::Action::Char, ch, g->search_focus);
            }
            break;
    }
    if (routed == RoutedKey::None) return false;
    on_routed(routed, ch);
    return true;
}

void tick(lv_timer_t*) {
    if (g && g->tab == Tab::Player && g->player.is_playing()) draw();
}

}  // namespace

int start_absorb_shell() {
    static Shell shell;
    g = &shell;
    SettingsStore store;
    store.load(&g->settings, nullptr);
    if (g->settings.token.empty()) g->status = "No API token — set ABS_TOKEN";
    else load_library();
    g->player.set_speed(g->settings.speed);
    ::platform::set_global_key_listener(on_lvgl_key, nullptr);
    ::platform::set_nav_shortcut_mode(false);
    ensure_fs();
    draw();
    if (std::getenv("AZ_SCREENSHOT")) {
        lv_refr_now(nullptr);
        const auto shot = ::platform::screenshot::capture_active_screen();
        if (!shot.path.empty()) std::fprintf(stderr, "screenshot %s\n", shot.path.c_str());
    }
    lv_timer_create(tick, 1000, nullptr);
    return 0;
}

}  // namespace az::app
