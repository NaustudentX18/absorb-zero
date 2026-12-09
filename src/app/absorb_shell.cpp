// The Absorb shell.
//
// The Cardputer Zero panel is 320x170, so the app is a single screen with a
// tab strip at the top and a status line at the bottom. The shell owns the
// state and the key routing; the screens themselves live in their own files
// (browse_screen.cpp, library_screens.cpp, settings_screen.cpp).

#include "absorb_shell.h"

#include "action_bar.h"
#include "key_router.h"
#include "screens.h"
#include "settings_store.h"
#include "shell_state.h"

#include "abs_client.h"
#include "cover_cache.h"
#include "download_manager.h"
#include "filter.h"
#include "http.h"
#include "json.h"
#include "linux_input.h"
#include "player.h"
#include "presets.h"
#include "screenshot_service.h"
#include "special_keys.h"

#include <lvgl.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <memory>

namespace az::app {
namespace {

std::function<void()> g_on_quit;

void draw(Shell* shell);
bool run_action(Shell* shell, Action action);
void switch_tab(Shell* shell, Tab tab);
void refresh_action_bar(Shell* shell);
std::vector<const az::data::Book*> visible_books(const Shell& shell);

int current_year() {
    const std::time_t now = std::time(nullptr);
    std::tm tm_now{};
    localtime_r(&now, &tm_now);
    return tm_now.tm_year + 1900;
}

std::string format_clock(double seconds) {
    if (seconds < 0) seconds = 0;
    const int total = static_cast<int>(seconds);
    const int h = total / 3600;
    const int m = (total % 3600) / 60;
    const int s = total % 60;
    char buf[32];
    if (h > 0) {
        std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", h, m, s);
    } else {
        std::snprintf(buf, sizeof(buf), "%d:%02d", m, s);
    }
    return buf;
}

int flat_count(const Shell& shell) {
    int n = 0;
    for (const auto& shelf : shell.shelves) n += static_cast<int>(shelf.books.size());
    return n;
}

az::data::Book* flat_book(Shell& shell, int index) {
    int n = 0;
    for (auto& shelf : shell.shelves) {
        for (auto& book : shelf.books) {
            if (n == index) return &book;
            ++n;
        }
    }
    return nullptr;
}

bool wifi_connected() {
#if defined(__linux__)
    DIR* dir = ::opendir("/sys/class/net");
    if (!dir) return true;
    bool found_wlan = false;
    bool wlan_up = false;
    while (const struct dirent* ent = ::readdir(dir)) {
        if (std::strncmp(ent->d_name, "wlan", 4) != 0) continue;
        found_wlan = true;
        std::ifstream state(std::string("/sys/class/net/") + ent->d_name + "/operstate");
        std::string s;
        if (std::getline(state, s) && s == "up") {
            wlan_up = true;
            break;
        }
    }
    ::closedir(dir);
    return !found_wlan || wlan_up;
#else
    return true;
#endif
}

void apply_sleep_end_action(Shell* shell) {
    if (!shell) return;
    if (shell->settings.sleep_end_action == "chapter") {
        shell->player.set_sleep_end_action(az::audio::SleepEndAction::FinishChapter);
    } else if (shell->settings.sleep_end_action == "stop") {
        shell->player.set_sleep_end_action(az::audio::SleepEndAction::Stop);
    } else {
        shell->player.set_sleep_end_action(az::audio::SleepEndAction::Pause);
    }
}

void update_current_chapter_end(Shell* shell) {
    if (!shell || shell->current.chapters.empty()) return;
    const double pos = shell->player.position();
    for (const auto& ch : shell->current.chapters) {
        if (pos >= ch.start - 0.5 && pos < ch.end) {
            shell->player.set_chapter_end(ch.end);
            return;
        }
    }
}

std::string current_chapter_title(const Shell& shell) {
    if (shell.current.chapters.empty()) return "";
    const double pos = shell.player.position();
    const az::data::Chapter* match = &shell.current.chapters.front();
    for (const auto& ch : shell.current.chapters) {
        if (ch.start <= pos + 1.0) match = &ch;
    }
    return match->title;
}

int current_chapter_index(const Shell& shell) {
    if (shell.current.chapters.empty()) return 0;
    const double pos = shell.player.position();
    int idx = 0;
    for (size_t i = 0; i < shell.current.chapters.size(); ++i) {
        if (shell.current.chapters[i].start <= pos + 1.0) idx = static_cast<int>(i);
    }
    return idx;
}

// Fetches full metadata (chapters, author_id, series_id, plain description)
// from Audiobookshelf or the stream proxy when missing.
void ensure_book_details(az::data::Book* book, Shell* shell) {
    if (!book || !shell || book->id.empty() || shell->settings.token.empty()) return;
    if (book->chapters.empty() || book->author_id.empty() || book->description.empty()) {
        az::data::Book full;
        std::string err;
        if (shell->client.get_book(book->id, &full, &err)) {
            if (!full.chapters.empty()) book->chapters = std::move(full.chapters);
            if (book->chapter_count == 0) book->chapter_count = full.chapter_count;
            if (!full.author_id.empty()) book->author_id = full.author_id;
            if (!full.series_id.empty()) book->series_id = full.series_id;
            if (!full.description.empty()) book->description = full.description;
            if (!full.narrator.empty()) book->narrator = full.narrator;
            if (!full.publisher.empty()) book->publisher = full.publisher;
            if (full.year > 0) book->year = full.year;
            if (full.duration > 0) book->duration = full.duration;
            if (full.progress_seconds > 0 && book->progress_seconds == 0) {
                book->progress_seconds = full.progress_seconds;
                book->progress = full.progress;
                book->finished = full.finished;
            }
        }
    }
    if (book->chapters.empty()) {
        az::data::Http http;
        const auto res = http.get(shell->settings.stream + "/items/" + book->id + "/meta?token=" +
                                  az::data::Http::url_encode(shell->settings.token));
        az::data::JsonValue v;
        std::string err;
        if (res.status == 200 && az::data::json_parse(res.body, &v, &err)) {
            if (const auto* chapters = v.member("chapters"); chapters && chapters->is_array()) {
                for (size_t i = 0; i < chapters->size(); ++i) {
                    az::data::Chapter ch;
                    if (const auto* s = chapters->at(i).member("start")) ch.start = s->as_double();
                    if (const auto* e = chapters->at(i).member("end")) ch.end = e->as_double();
                    if (const auto* t = chapters->at(i).member("title")) ch.title = t->as_string();
                    book->chapters.push_back(std::move(ch));
                }
                if (book->chapter_count == 0) {
                    book->chapter_count = static_cast<int>(book->chapters.size());
                }
            }
        }
    }
}

void merge_progress_into(std::vector<az::data::Book>& list, const std::vector<az::data::Book>& progress) {
    for (auto& book : list) {
        for (const auto& p : progress) {
            if (p.id == book.id) {
                book.progress = p.progress;
                book.progress_seconds = p.progress_seconds;
                book.finished = p.finished;
                if (book.duration <= 0 && p.duration > 0) book.duration = p.duration;
                break;
            }
        }
    }
}

void update_book_progress_everywhere(Shell* shell, const std::string& item_id, double seconds,
                                     double duration, bool finished) {
    if (!shell || item_id.empty()) return;
    const float pct = duration > 0 ? static_cast<float>(seconds / duration) : 0.0f;
    auto patch = [&](az::data::Book& b) {
        if (b.id == item_id) {
            b.progress_seconds = seconds;
            b.progress = pct;
            b.finished = finished;
        }
    };
    patch(shell->current);
    for (auto& b : shell->all_books) patch(b);
    for (auto& b : shell->books) patch(b);
    for (auto& s : shell->shelves) {
        for (auto& b : s.books) patch(b);
    }
}

void compute_earned_badges(Shell* shell) {
    if (!shell) return;
    az::data::AchievementInputs inputs;
    inputs.books_finished = 0;
    inputs.books_added = static_cast<int>(shell->all_books.size());
    inputs.hours_listened = shell->stats_total / 3600.0;
    inputs.notes = static_cast<int>(shell->notes.size());
    for (const auto& book : shell->all_books) {
        if (book.finished) ++inputs.books_finished;
        if (book.duration >= 10 * 3600.0) ++inputs.long_books;
        for (const auto& genre : book.genres) inputs.genres.push_back(genre);
        if (!book.language.empty()) inputs.languages.push_back(book.language);
    }
    shell->achievements = az::data::compute_achievements(inputs);
    shell->achievements_earned = az::data::achievements_earned(shell->achievements);
}

void apply_filter(Shell* shell) {
    az::data::FilterState filter;
    filter.show_finished = shell->settings.show_finished;
    filter.sort_key = shell->settings.sort_key;
    filter.sort_descending = shell->settings.sort_descending;
    shell->books = az::data::apply_filter(shell->all_books, filter);
}

void load_library(Shell* shell, bool reload = false) {
    std::string err;
    if (!shell->client.set_server(shell->settings.server, shell->settings.token)) {
        shell->status = "Set server and API token in Settings";
        return;
    }
    shell->client.set_stream_base(shell->settings.stream);
    if (!shell->client.ping(&err)) {
        shell->status = err.empty() ? "Server unreachable" : err;
        return;
    }
    std::vector<az::data::Library> libs;
    if (!shell->client.list_libraries(&libs, &err) || libs.empty()) {
        shell->status = err.empty() ? "No libraries" : err;
        return;
    }
    shell->libraries = libs;
    if (shell->settings.library_id.empty()) {
        for (const auto& lib : libs) {
            if (lib.media_type != "podcast") {
                shell->settings.library_id = lib.id;
                break;
            }
        }
        if (shell->settings.library_id.empty()) shell->settings.library_id = libs[0].id;
    }
    shell->client.list_shelves(shell->settings.library_id, &shell->shelves, &err);
    shell->client.list_books(shell->settings.library_id, &shell->all_books, &err);

    std::vector<az::data::Book> progress;
    if (shell->client.get_progress(&progress, &err)) {
        merge_progress_into(shell->all_books, progress);
        for (auto& shelf : shell->shelves) {
            merge_progress_into(shelf.books, progress);
        }
    }
    apply_filter(shell);

    az::data::NoteStore{}.load(&shell->notes, nullptr);
    shell->client.year_stats(current_year(), nullptr, &shell->stats_total, nullptr,
                             &shell->year_stats);
    compute_earned_badges(shell);

    if (shell->current.id.empty() || reload) {
        if (!shell->shelves.empty() && !shell->shelves.front().books.empty()) {
            shell->current = shell->shelves.front().books.front();
        } else if (!shell->books.empty()) {
            shell->current = shell->books.front();
        }
    }
    shell->loaded = true;
    shell->status = std::to_string(shell->books.size()) + " books";
}

void start_download(Shell* shell) {
    if (!shell->downloader || shell->current.id.empty()) {
        shell->status = "No downloader";
        return;
    }
    shell->downloader->start(shell->current.id, shell->current.title, shell->current.author);
    shell->status = "Downloading " + shell->current.title;
}

void play_current(Shell* shell) {
    if (shell->current.id.empty()) return;
    ensure_book_details(&shell->current, shell);
    shell->player.set_speed(shell->settings.speed);
    shell->player.set_audio_device(shell->settings.audio_device);
    apply_sleep_end_action(shell);

    double start_at = 0.0;
    if (!shell->current.finished && shell->current.progress_seconds > 0.0) {
        start_at = std::max(0.0, shell->current.progress_seconds - shell->settings.rewind_seconds);
    }

    if (shell->settings.auto_download && shell->downloader &&
        !shell->downloader->is_downloaded(shell->current.id) &&
        (!shell->settings.auto_download_wifi_only || wifi_connected())) {
        shell->downloader->start(shell->current.id, shell->current.title, shell->current.author);
    }

    if (shell->downloader && shell->downloader->is_downloaded(shell->current.id)) {
        shell->player.open_file(shell->downloader->local_path(shell->current.id),
                                shell->current.duration, start_at);
        shell->status = "Playing offline";
    } else {
        shell->player.open_stream(
            shell->client.stream_url(shell->current.id, static_cast<int>(start_at)),
            shell->settings.token, shell->current.duration, start_at);
        shell->status = "Playing";
    }
    update_current_chapter_end(shell);
    shell->player.start();
    shell->tab_index = 2;
    switch_tab(shell, Tab::Player);
}

void flush_pending_progress(Shell* shell) {
    if (!shell || shell->current.id.empty()) return;
    double sec = 0;
    double dur = 0;
    if (shell->player.take_pending_progress(&sec, &dur)) {
        const bool fin = dur > 0.0 && sec + 2.0 >= dur;
        std::string err;
        shell->client.set_progress(shell->current, sec, fin, &err);
        update_book_progress_everywhere(shell, shell->current.id, sec, dur, fin);
    }
}

void close_overlay(Shell* shell) {
    shell->overlay = Overlay::None;
    shell->overlay_parent = Overlay::None;
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    shell->overlay_books.clear();
    shell->overlay_row = 0;
}

std::string length_text(const az::data::Book& book) {
    const int minutes = static_cast<int>(book.duration / 60.0);
    if (minutes <= 0) return "";
    if (minutes < 60) return std::to_string(minutes) + "m";
    const int hours = minutes / 60;
    const int rest = minutes % 60;
    return std::to_string(hours) + "h" + (rest ? std::to_string(rest) : "");
}

void draw_book_row(Shell* shell, lv_obj_t* scr, int y, const az::data::Book& book, bool selected) {
    if (selected) fill(scr, 2, y, 316, 22, sel_color());
    const std::string path = cover_path(book);
    draw_cover(scr, 4, y + 1, kCoverWidth, path, selected);

    std::string right = length_text(book);
    if (book.finished) {
        right = right.empty() ? "Done" : ("Done " + right);
    } else if (book.progress > 0.01f) {
        char pbuf[16];
        std::snprintf(pbuf, sizeof(pbuf), "%d%%", static_cast<int>(book.progress * 100.0f));
        right = right.empty() ? pbuf : (std::string(pbuf) + " " + right);
    }

    const int right_w = right.empty() ? 0 : 68;
    const int title_x = 4 + kCoverWidth + 4;
    const int title_w = kScreenW - title_x - right_w - 6;

    if (selected && !book.author.empty()) {
        label(scr, title_x, y + 1, title_w, book.title.c_str(), text_primary());
        label(scr, title_x, y + 12, title_w, book.author.c_str(), text_muted());
        if (!right.empty()) label(scr, kScreenW - right_w - 4, y + 1, right_w, right.c_str(), accent_color());
    } else {
        label(scr, title_x, y + 5, title_w, book.title.c_str(),
              selected ? text_primary() : text_secondary());
        if (!right.empty()) label(scr, kScreenW - right_w - 4, y + 5, right_w, right.c_str(), text_muted());
    }
}

void draw_home(Shell* shell, lv_obj_t* scr, int y0, int body) {
    if (shell->shelves.empty()) {
        label(scr, 8, y0 + 8, 300, shell->status.c_str(), text_secondary());
        return;
    }

    struct HomeItem {
        bool is_header;
        std::string title;
        const az::data::Book* book;
        int book_index;
        int y_off;
        int height;
    };

    std::vector<HomeItem> items;
    int total_y = 0;
    int book_idx = 0;
    int sel_y_top = 0;
    int sel_y_bot = 0;
    for (const auto& shelf : shell->shelves) {
        if (shelf.books.empty()) continue;
        items.push_back({true, shelf.title, nullptr, -1, total_y, 18});
        total_y += 18;
        for (const auto& book : shelf.books) {
            if (book_idx == shell->row) {
                sel_y_top = total_y;
                sel_y_bot = total_y + 24;
            }
            items.push_back({false, "", &book, book_idx, total_y, 24});
            total_y += 24;
            ++book_idx;
        }
    }

    int scroll = 0;
    if (sel_y_bot > body) {
        scroll = sel_y_bot - body;
    }
    // Keep the shelf header visible when the first book of a shelf is selected.
    for (const auto& item : items) {
        if (!item.is_header && item.book_index == shell->row && item.y_off >= 18) {
            if (item.y_off - 18 < scroll) scroll = item.y_off - 18;
            break;
        }
    }

    for (const auto& item : items) {
        const int draw_y = y0 + item.y_off - scroll;
        if (draw_y + item.height <= y0) continue;
        if (draw_y + (item.is_header ? 14 : 22) > y0 + body) break;
        if (item.is_header) {
            label(scr, 4, draw_y + 2, 312, item.title.c_str(), accent_color());
        } else if (item.book) {
            draw_book_row(shell, scr, draw_y, *item.book,
                          item.book_index == shell->row && !shell->bar_focus);
        }
    }
}

void draw_library(Shell* shell, lv_obj_t* scr, int y0, int body) {
    char head[96];
    if (shell->search_focus) {
        std::snprintf(head, sizeof(head), "Search: %s_", shell->search.c_str());
    } else if (!shell->search.empty()) {
        std::snprintf(head, sizeof(head), "Search \"%s\": %zu", shell->search.c_str(),
                      shell->books.size());
    } else {
        std::snprintf(head, sizeof(head), "%zu books  %s%s", shell->books.size(),
                      shell->settings.sort_key.c_str(),
                      shell->settings.sort_descending ? " desc" : "");
    }
    label(scr, 4, y0, 312, head, accent_color());
    int y = y0 + 14;
    const int visible = std::max(1, (body - 14) / 24);
    const int start = std::max(0, shell->row - (visible - 1));
    for (int i = start; i < static_cast<int>(shell->books.size()) && y + 22 <= y0 + body; ++i) {
        draw_book_row(shell, scr, y, shell->books[static_cast<size_t>(i)],
                      i == shell->row && !shell->bar_focus);
        y += 24;
    }
    if (shell->books.empty()) label(scr, 6, y0 + 18, 308, "No books match", text_secondary());
}

void draw_wrapped_text(lv_obj_t* parent, int x, int y, int w, int h, const char* text,
                       uint32_t color) {
    if (!text || !*text || h < 12) return;
    auto* l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, h);
    lv_obj_set_style_pad_all(l, 0, 0);
    lv_obj_set_style_text_line_space(l, 1, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    std::string flat = text;
    for (char& c : flat) {
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    }
    lv_label_set_text(l, flat.c_str());
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
#if LV_FONT_MONTSERRAT_10
    lv_obj_set_style_text_font(l, &lv_font_montserrat_10, 0);
#elif LV_FONT_MONTSERRAT_12
    lv_obj_set_style_text_font(l, &lv_font_montserrat_12, 0);
#endif
}

void draw_detail(Shell* shell, lv_obj_t* scr, int y0, int body) {
    const int cover = kCoverLarge;
    az::data::CoverCache cache(shell->settings.stream, shell->settings.token);
    const std::string art = shell->current.id.empty()
                                ? std::string()
                                : cache.cached(shell->current.id, cover);
    draw_cover(scr, 4, y0, cover, art, false);

    const int text_x = 4 + cover + 8;
    const int text_w = kScreenW - text_x - 4;
    label(scr, text_x, y0, text_w, shell->current.title.c_str(), text_primary());
    label(scr, text_x, y0 + 13, text_w, shell->current.author.c_str(), accent_color());

    char meta[160];
    if (shell->current.year > 0) {
        std::snprintf(meta, sizeof(meta), "%d  %.0f min  %d ch", shell->current.year,
                      shell->current.duration / 60.0, shell->current.chapter_count);
    } else {
        std::snprintf(meta, sizeof(meta), "%.0f min  %d ch", shell->current.duration / 60.0,
                      shell->current.chapter_count);
    }
    label(scr, text_x, y0 + 26, text_w, meta, text_secondary());
    if (!shell->current.narrator.empty()) {
        label(scr, text_x, y0 + 39, text_w, shell->current.narrator.c_str(), text_muted());
    }
    if (!shell->current.publisher.empty()) {
        label(scr, text_x, y0 + 52, text_w, shell->current.publisher.c_str(), text_muted());
    }

    // Progress or download status line beside cover.
    std::string state_line;
    if (shell->downloader && !shell->current.id.empty()) {
        const auto state = shell->downloader->state_of(shell->current.id);
        if (state == az::data::DownloadState::Ready) state_line = "Offline ready";
        else if (state == az::data::DownloadState::Transferring) state_line = "Downloading...";
        else if (state == az::data::DownloadState::Transcoding) state_line = "Transcoding...";
        else if (state == az::data::DownloadState::Failed) state_line = "Download failed";
        else if (state == az::data::DownloadState::Queued) state_line = "Queued";
    }
    if (shell->current.finished) {
        state_line = state_line.empty() ? "Finished" : ("Finished  " + state_line);
    } else if (shell->current.progress_seconds > 0) {
        const int pct = static_cast<int>(shell->current.progress * 100.0f);
        const std::string left = format_clock(
            std::max(0.0, shell->current.duration - shell->current.progress_seconds));
        char pbuf[64];
        std::snprintf(pbuf, sizeof(pbuf), "%d%% (%s left)", pct, left.c_str());
        state_line = state_line.empty() ? pbuf : (std::string(pbuf) + " " + state_line);
    }
    if (!state_line.empty()) {
        label(scr, text_x, y0 + 65, text_w, state_line.c_str(), accent_color());
    }

    // Description wrapped below the cover.
    const int desc_y = y0 + std::max(cover + 4, state_line.empty() ? 68 : 80);
    const int desc_h = y0 + body - desc_y;
    if (desc_h >= 10) {
        draw_wrapped_text(scr, 4, desc_y, 312, desc_h, shell->current.description.c_str(),
                          text_secondary());
    }
}

void draw_player(Shell* shell, lv_obj_t* scr, int y0, int body) {
    const int cover = kCoverPlayer;
    az::data::CoverCache cache(shell->settings.stream, shell->settings.token);
    const std::string art = shell->current.id.empty()
                                ? std::string()
                                : cache.cached(shell->current.id, kCoverPlayer);
    const int text_w = kScreenW - cover - 12;

    label(scr, 4, y0, text_w,
          shell->current.title.empty() ? "Nothing absorbing yet" : shell->current.title.c_str(),
          text_primary());
    label(scr, 4, y0 + 14, text_w, shell->current.author.c_str(), accent_color());
    const std::string ch_title = current_chapter_title(*shell);
    if (!ch_title.empty()) {
        label(scr, 4, y0 + 28, text_w, ch_title.c_str(), text_muted());
    }
    draw_cover(scr, kScreenW - cover - 4, y0, cover, art, false);

    const double pos = shell->player.position() > 0.0 || shell->player.is_playing()
                           ? shell->player.position()
                           : shell->current.progress_seconds;
    const double dur =
        shell->current.duration > 0 ? shell->current.duration : shell->player.duration();
    const int pct = dur > 0 ? std::clamp(static_cast<int>(pos / dur * 100.0), 0, 100) : 0;
    fill(scr, 8, y0 + 48, 304, 6, border_color());
    fill(scr, 8, y0 + 48, std::max(2, 304 * pct / 100), 6, accent_color());

    const std::string pos_str = format_clock(pos);
    const std::string dur_str = format_clock(dur);
    const char* play_state = shell->player.is_buffering()
                                 ? "buffering"
                                 : (shell->player.is_playing() ? "playing" : "paused");
    char times[96];
    std::snprintf(times, sizeof(times), "%s / %s   %s   %.2fx", pos_str.c_str(), dur_str.c_str(),
                  play_state, shell->settings.speed);
    label(scr, 4, y0 + 60, 312, times, text_secondary());

    const int sleep_rem = shell->player.sleep_remaining_seconds();
    std::string sleep_str = "off";
    if (sleep_rem > 0) {
        sleep_str = format_clock(sleep_rem);
    } else if (shell->player.sleep_timer_active()) {
        sleep_str = "end of ch";
    }
    char extra[96];
    std::snprintf(extra, sizeof(extra), "sleep %s   queue %zu   ch %zu", sleep_str.c_str(),
                  shell->queue.size(), shell->current.chapters.size());
    label(scr, 4, y0 + 75, 312, extra, text_muted());

    const std::string err = shell->player.last_error();
    if (!err.empty()) {
        label(scr, 4, y0 + 91, 312, err.c_str(), 0xCC4436);
    } else if (y0 + 91 + 14 <= y0 + body) {
        label(scr, 4, y0 + 91, 312, "b bookmark  n note  ,/. scrub  Space play", text_muted());
    }
}

void draw_chapters(Shell* shell, lv_obj_t* scr) {
    std::vector<std::string> rows;
    std::vector<std::string> details;
    rows.reserve(shell->current.chapters.size());
    details.reserve(shell->current.chapters.size());
    for (const auto& ch : shell->current.chapters) {
        rows.push_back(ch.title.empty() ? "Chapter" : ch.title);
        details.push_back(format_clock(ch.start));
    }
    draw_list_screen(scr, "Chapters", rows, details, shell->chapter_row,
                     "Enter jump   Back close");
}

void draw_text_input(Shell* shell, lv_obj_t* scr) {
    fill(scr, 0, 0, kScreenW, kScreenH, bg_color());
    label(scr, 4, 2, kScreenW - 8, shell->text_input_title.c_str(), accent_color());
    fill(scr, 0, kTabH, kScreenW, 1, border_color());

    fill(scr, 6, 36, kScreenW - 12, 24, card_color());
    const std::string shown = shell->text_input_buf + "_";
    label(scr, 10, 41, kScreenW - 20, shown.c_str(), text_primary());

    label(scr, 6, 72, kScreenW - 12, "Type text on the keypad", text_muted());
    label(scr, 2, kScreenH - 12, kScreenW - 4, "Enter save   Back cancel", text_muted());
}

void draw_stats(Shell* shell, lv_obj_t* scr, int y0, int) {
    const double hours = (shell->year_stats.total_seconds > 0 ? shell->year_stats.total_seconds
                                                              : shell->stats_total) /
                         3600.0;
    char line[128];
    std::snprintf(line, sizeof(line), "Listened %.1f h in %d (%d sessions)", hours,
                  current_year(), shell->year_stats.total_sessions);
    label(scr, 4, y0 + 4, 312, line, text_primary());

    int in_progress = 0;
    int finished = 0;
    for (const auto& b : shell->all_books) {
        if (b.finished) ++finished;
        else if (b.progress_seconds > 0) ++in_progress;
    }
    std::snprintf(line, sizeof(line), "%d in progress   %d finished   %d total", in_progress,
                  finished, static_cast<int>(shell->all_books.size()));
    label(scr, 4, y0 + 22, 312, line, accent_color());

    if (!shell->year_stats.top_author.empty()) {
        std::snprintf(line, sizeof(line), "Top author: %s", shell->year_stats.top_author.c_str());
        label(scr, 4, y0 + 40, 312, line, text_secondary());
    } else if (!shell->year_stats.top_genre.empty()) {
        std::snprintf(line, sizeof(line), "Top genre: %s", shell->year_stats.top_genre.c_str());
        label(scr, 4, y0 + 40, 312, line, text_secondary());
    }
    std::snprintf(line, sizeof(line), "Daily goal: %d min   %d badges earned",
                  shell->settings.daily_goal_minutes, shell->achievements_earned);
    label(scr, 4, y0 + 58, 312, line, text_muted());
    if (!shell->year_stats.top_author.empty() && !shell->year_stats.top_genre.empty()) {
        std::snprintf(line, sizeof(line), "Top genre: %s", shell->year_stats.top_genre.c_str());
        label(scr, 4, y0 + 76, 312, line, text_muted());
    }
}

std::string overlay_footer(const Shell& shell) {
    switch (shell.overlay) {
        case Overlay::Authors: return "Enter books   Back close";
        case Overlay::Series: return "Enter books   Back close";
        case Overlay::Collections: return "Enter books   Back close";
        case Overlay::AuthorBooks:
        case Overlay::SeriesBooks:
        case Overlay::CollectionBooks: return "Enter open   Back return";
        case Overlay::Queue: return "Enter open   Del remove   Back close";
        case Overlay::Bookmarks: return "Enter seek   Del remove   Back close";
        case Overlay::Notes: return "Enter seek   Del remove   Back close";
        case Overlay::Achievements: return "Back close";
        case Overlay::Downloads: return "Enter download   Del remove   Back close";
        case Overlay::SettingsOption: return "Left Right change   Back close";
        case Overlay::ServerInfo: return "Back close";
        case Overlay::KeyboardMap: return "Back close";
        case Overlay::None: return "";
    }
    return "";
}

void draw_settings_option(Shell* shell, lv_obj_t* scr) {
    std::vector<std::string> labels;
    std::vector<std::string> values;
    for (const auto& option : shell->settings_options) {
        labels.push_back(option.label);
        values.push_back(option.enabled ? option.value : option.reason);
    }
    draw_list_screen(scr, shell->settings_option_title, labels, values, shell->overlay_row,
                     "Left Right change   Back close");
}

void switch_tab(Shell* shell, Tab tab) {
    if (!shell) return;
    shell->tab = tab;
    shell->row = 0;
    shell->action_index = 0;
    shell->bar_focus = (tab == Tab::Detail || tab == Tab::Stats);
    refresh_action_bar(shell);
}

void on_tab_clicked(lv_event_t* event) {
    if (!g) return;
    const int idx = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event)));
    if (idx < 0 || idx >= 5) return;
    g->tab_index = idx;
    switch_tab(g, static_cast<Tab>(idx));
    draw(g);
}

void refresh_action_bar(Shell* shell) {
    if (!shell) return;
    switch (shell->tab) {
        case Tab::Home:
            set_action_bar(shell, {{Action::Play, "Play"}, {Action::Author, "Authors"},
                                   {Action::Series, "Series"}, {Action::Collections, "Colls"},
                                   {Action::OpenQueue, "Queue"}});
            break;
        case Tab::Library:
            set_action_bar(shell, {{Action::Search, "Search"}, {Action::Sort, "Sort"},
                                   {Action::Bookmarks, "Marks"}, {Action::Notes, "Notes"},
                                   {Action::Downloads, "Files"}, {Action::OpenQueue, "Queue"}});
            break;
        case Tab::Detail:
            set_action_bar(shell, {{Action::Play, "Play"}, {Action::Download, "Get"},
                                   {Action::Queue, "Add"}, {Action::Author, "Author"},
                                   {Action::Series, "Series"}, {Action::Bookmarks, "Marks"}});
            break;
        case Tab::Player:
            set_action_bar(
                shell,
                {{Action::Play, shell->player.is_playing() ? "Pause" : "Play"},
                 {Action::SkipBack, "Back"}, {Action::SkipForward, "Fwd"},
                 {Action::Chapters, "Chaps"}, {Action::Speed, "Speed"},
                 {Action::SleepTimer, "Sleep"}});
            break;
        case Tab::Stats:
            set_action_bar(shell, {{Action::Achievements, "Badges"}, {Action::Notes, "Notes"},
                                   {Action::OpenQueue, "Queue"}});
            break;
        case Tab::Settings:
            set_action_bar(shell, {{Action::Reload, "Reload"}, {Action::Downloads, "Files"},
                                   {Action::ClearQueue, "Clear Q"}});
            break;
    }
}

void draw(Shell* shell) {
    auto* scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(bg_color()), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(scr, LV_LAYOUT_NONE);

    if (shell->text_input_open) {
        draw_text_input(shell, scr);
        return;
    }

    if (shell->chapters_open) {
        draw_chapters(shell, scr);
        return;
    }

    if (shell->overlay != Overlay::None) {
        if (shell->overlay == Overlay::SettingsOption) {
            draw_settings_option(shell, scr);
            return;
        }
        draw_list_screen(scr, shell->overlay_title, shell->overlay_lines, shell->overlay_details,
                         shell->overlay_row, overlay_footer(*shell));
        return;
    }

    if (shell->tab == Tab::Player) {
        refresh_action_bar(shell);
    }

    for (int i = 0; i < 5; ++i) {
        const bool on = shell->tab_index == i && shell->tab != Tab::Detail;
        auto* tab_obj = lv_obj_create(scr);
        lv_obj_set_pos(tab_obj, i * 64, 0);
        lv_obj_set_size(tab_obj, 63, kTabH);
        lv_obj_set_style_bg_color(tab_obj, lv_color_hex(on ? sel_color() : card_color()), 0);
        lv_obj_set_style_bg_opa(tab_obj, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(tab_obj, 0, 0);
        lv_obj_set_style_radius(tab_obj, 0, 0);
        lv_obj_set_style_pad_all(tab_obj, 0, 0);
        lv_obj_remove_flag(tab_obj, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(tab_obj, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(tab_obj, on_tab_clicked, LV_EVENT_CLICKED,
                            reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        label(scr, i * 64 + 4, 2, 56, kTabName[i], on ? accent_color() : text_secondary());
    }
    fill(scr, 0, kTabH, kScreenW, 1, border_color());
    label(scr, 2, kScreenH - 12, kScreenW - 4, shell->status.c_str(), text_muted());

    const int y0 = kTabH + 2;
    const int bar_h = shell->action_bar.empty() ? 0 : 17;
    const int body = kScreenH - y0 - 14 - bar_h;

    switch (shell->tab) {
        case Tab::Home: draw_home(shell, scr, y0, body); break;
        case Tab::Library: draw_library(shell, scr, y0, body); break;
        case Tab::Detail: draw_detail(shell, scr, y0, body); break;
        case Tab::Player: draw_player(shell, scr, y0, body); break;
        case Tab::Stats: draw_stats(shell, scr, y0, body); break;
        case Tab::Settings: draw_settings(shell, scr, y0, body); break;
    }

    if (bar_h) draw_action_bar(shell, scr, kScreenH - 14 - bar_h);
}

void clamp_row(Shell* shell) {
    int n = 0;
    if (shell->tab == Tab::Home) n = flat_count(*shell);
    else if (shell->tab == Tab::Library) n = static_cast<int>(shell->books.size());
    else {
        shell->row = 0;
        return;
    }
    if (n <= 0) {
        shell->row = 0;
        return;
    }
    if (shell->row < 0) shell->row = 0;
    if (shell->row >= n) shell->row = n - 1;
}

void open_entity(Shell* shell, const std::string& id, const std::string& name, Overlay kind) {
    if (kind == Overlay::AuthorBooks) open_books_of(shell, Overlay::AuthorBooks, id, name);
    else if (kind == Overlay::SeriesBooks) open_books_of(shell, Overlay::SeriesBooks, id, name);
    else if (kind == Overlay::CollectionBooks) open_books_of(shell, Overlay::CollectionBooks, id, name);
}

void open_book_by_id_if_needed(Shell* shell, const std::string& item_id, double seek_time,
                               const char* status_msg) {
    if (!shell) return;
    if (!item_id.empty() && item_id != shell->current.id) {
        for (const auto& b : shell->all_books) {
            if (b.id == item_id) {
                shell->current = b;
                shell->current.progress_seconds = seek_time;
                play_current(shell);
                shell->player.seek(seek_time);
                shell->status = status_msg;
                return;
            }
        }
    }
    shell->player.seek(seek_time);
    shell->status = status_msg;
}

void activate(Shell* shell) {
    if (shell->overlay != Overlay::None) {
        switch (shell->overlay) {
            case Overlay::Authors:
                if (shell->overlay_row < static_cast<int>(shell->authors.size())) {
                    const auto& author = shell->authors[static_cast<size_t>(shell->overlay_row)];
                    open_entity(shell, author.id, author.name, Overlay::AuthorBooks);
                }
                break;
            case Overlay::Series:
                if (shell->overlay_row < static_cast<int>(shell->series.size())) {
                    const auto& series = shell->series[static_cast<size_t>(shell->overlay_row)];
                    open_entity(shell, series.id, series.name, Overlay::SeriesBooks);
                }
                break;
            case Overlay::Collections:
                if (shell->overlay_row < static_cast<int>(shell->collections.size())) {
                    const auto& collection =
                        shell->collections[static_cast<size_t>(shell->overlay_row)];
                    open_entity(shell, collection.id, collection.name, Overlay::CollectionBooks);
                }
                break;
            case Overlay::AuthorBooks:
            case Overlay::SeriesBooks:
            case Overlay::CollectionBooks:
                if (shell->overlay_row < static_cast<int>(shell->overlay_books.size())) {
                    shell->current = shell->overlay_books[static_cast<size_t>(shell->overlay_row)];
                    ensure_book_details(&shell->current, shell);
                    close_overlay(shell);
                    switch_tab(shell, Tab::Detail);
                }
                break;
            case Overlay::Queue:
                if (shell->overlay_row < static_cast<int>(shell->queue.size())) {
                    shell->current = shell->queue[static_cast<size_t>(shell->overlay_row)];
                    ensure_book_details(&shell->current, shell);
                    close_overlay(shell);
                    switch_tab(shell, Tab::Detail);
                }
                break;
            case Overlay::Bookmarks:
                if (shell->overlay_row < static_cast<int>(shell->bookmarks.size())) {
                    const auto bm = shell->bookmarks[static_cast<size_t>(shell->overlay_row)];
                    close_overlay(shell);
                    open_book_by_id_if_needed(shell, bm.library_item_id, bm.time, "Seek to bookmark");
                }
                break;
            case Overlay::Notes:
                if (shell->overlay_row < static_cast<int>(shell->notes.size())) {
                    const auto note = shell->notes[static_cast<size_t>(shell->overlay_row)];
                    close_overlay(shell);
                    open_book_by_id_if_needed(shell, note.item_id, note.time,
                                              note.is_quote ? "Seek to quote" : "Seek to note");
                }
                break;
            case Overlay::Downloads:
                if (shell->overlay_row < static_cast<int>(shell->downloads.size())) {
                    const auto& entry = shell->downloads[static_cast<size_t>(shell->overlay_row)];
                    if (shell->downloader) {
                        if (shell->downloader->is_downloaded(entry.item_id)) {
                            for (const auto& b : shell->all_books) {
                                if (b.id == entry.item_id) {
                                    shell->current = b;
                                    close_overlay(shell);
                                    play_current(shell);
                                    return;
                                }
                            }
                        } else {
                            shell->downloader->start(entry.item_id, entry.title, entry.author);
                            shell->status = "Downloading " + entry.title;
                        }
                    }
                }
                break;
            case Overlay::Achievements:
            case Overlay::SettingsOption:
            case Overlay::ServerInfo:
            case Overlay::KeyboardMap:
            case Overlay::None:
                break;
        }
        return;
    }

    if (shell->bar_focus) {
        run_action(shell, current_action(*shell));
        return;
    }

    switch (shell->tab) {
        case Tab::Home:
            if (auto* book = flat_book(*shell, shell->row)) {
                shell->current = *book;
                ensure_book_details(&shell->current, shell);
                switch_tab(shell, Tab::Detail);
            }
            break;
        case Tab::Library:
            if (shell->row >= 0 && shell->row < static_cast<int>(shell->books.size())) {
                shell->current = shell->books[static_cast<size_t>(shell->row)];
                ensure_book_details(&shell->current, shell);
                switch_tab(shell, Tab::Detail);
            }
            break;
        case Tab::Detail:
            play_current(shell);
            break;
        case Tab::Player:
            if (shell->player.is_playing()) {
                shell->player.pause();
            } else if (!shell->current.id.empty()) {
                if (shell->player.duration() <= 0 && !shell->player.is_buffering()) {
                    play_current(shell);
                } else {
                    shell->player.start();
                }
            }
            break;
        case Tab::Stats:
            open_achievements(shell);
            break;
        case Tab::Settings:
            if (open_settings_option(shell)) {
                shell->overlay = Overlay::SettingsOption;
                shell->overlay_row = 0;
            }
            break;
    }
}

bool overlay_key(Shell* shell, RoutedKey key, char ch) {
    if (shell->overlay == Overlay::SettingsOption) {
        return settings_option_key(shell, key, ch);
    }
    switch (key) {
        case RoutedKey::Up:
            if (shell->overlay_row > 0) --shell->overlay_row;
            return true;
        case RoutedKey::Down:
            if (shell->overlay_row + 1 < static_cast<int>(shell->overlay_lines.size()))
                ++shell->overlay_row;
            return true;
        case RoutedKey::PageUp:
            shell->overlay_row = std::max(0, shell->overlay_row - 6);
            return true;
        case RoutedKey::PageDown:
            if (!shell->overlay_lines.empty()) {
                shell->overlay_row = std::min(static_cast<int>(shell->overlay_lines.size()) - 1,
                                              shell->overlay_row + 6);
            }
            return true;
        case RoutedKey::Home:
            shell->overlay_row = 0;
            return true;
        case RoutedKey::End:
            if (!shell->overlay_lines.empty()) {
                shell->overlay_row = static_cast<int>(shell->overlay_lines.size()) - 1;
            }
            return true;
        case RoutedKey::Enter:
            activate(shell);
            return true;
        case RoutedKey::Back:
            if (shell->overlay_parent == Overlay::Authors) {
                open_authors(shell);
                return true;
            }
            if (shell->overlay_parent == Overlay::Series) {
                open_series(shell);
                return true;
            }
            if (shell->overlay_parent == Overlay::Collections) {
                open_collections(shell);
                return true;
            }
            if (shell->overlay_parent == Overlay::SettingsOption) {
                shell->overlay_parent = Overlay::None;
                if (open_settings_option(shell)) {
                    shell->overlay = Overlay::SettingsOption;
                    shell->overlay_row = 0;
                    return true;
                }
            }
            close_overlay(shell);
            return true;
        case RoutedKey::Tab:
            close_overlay(shell);
            return true;
        default:
            break;
    }

    if (key == RoutedKey::Delete) {
        switch (shell->overlay) {
            case Overlay::Downloads:
                if (shell->overlay_row < static_cast<int>(shell->downloads.size())) {
                    const auto item_id =
                        shell->downloads[static_cast<size_t>(shell->overlay_row)].item_id;
                    if (shell->downloader) {
                        shell->downloader->remove(item_id);
                        open_downloads(shell);
                        shell->status = "Download removed";
                    }
                }
                return true;
            case Overlay::Bookmarks:
                if (shell->overlay_row < static_cast<int>(shell->bookmarks.size())) {
                    const auto bookmark =
                        shell->bookmarks[static_cast<size_t>(shell->overlay_row)];
                    std::string err;
                    if (shell->client.delete_bookmark(bookmark.library_item_id, bookmark.time,
                                                      &err)) {
                        open_bookmarks(shell);
                        shell->status = err.empty() ? "Bookmark deleted" : err;
                    }
                }
                return true;
            case Overlay::Notes:
                if (shell->overlay_row < static_cast<int>(shell->notes.size())) {
                    const auto note = shell->notes[static_cast<size_t>(shell->overlay_row)];
                    az::data::NoteStore store;
                    std::string err;
                    if (store.remove(note.id, &err)) {
                        open_notes(shell);
                        compute_earned_badges(shell);
                        shell->status = "Note deleted";
                    }
                }
                return true;
            case Overlay::Queue:
                if (shell->overlay_row >= 0 &&
                    shell->overlay_row < static_cast<int>(shell->queue.size())) {
                    shell->queue.erase(shell->queue.begin() + shell->overlay_row);
                    const int prev_row = shell->overlay_row;
                    open_queue(shell);
                    if (!shell->queue.empty()) {
                        shell->overlay_row =
                            std::min(prev_row, static_cast<int>(shell->queue.size()) - 1);
                    }
                    shell->status = "Removed from queue";
                }
                return true;
            default:
                break;
        }
    }
    // Consume all keys while an overlay is open so Left/Right/Space never
    // leak through to the tab underneath.
    return true;
}

void cycle_sleep_timer(Shell* shell) {
    static const int kStops[] = {0, 5, 15, 30, 45, 60};
    int next = 0;
    for (int value : kStops) {
        if (value > shell->sleep_minutes) {
            next = value;
            break;
        }
    }
    shell->sleep_minutes = next;
    apply_sleep_end_action(shell);
    update_current_chapter_end(shell);
    shell->player.set_sleep_timer(shell->sleep_minutes);
    shell->status = shell->sleep_minutes
                        ? ("Sleep " + std::to_string(shell->sleep_minutes) + "m")
                        : "Sleep timer off";
}

void cycle_sort(Shell* shell) {
    static const char* kKeys[] = {"title", "author", "duration"};
    int index = 0;
    for (int i = 0; i < 3; ++i) {
        if (shell->settings.sort_key == kKeys[i]) {
            index = i;
            break;
        }
    }
    index = (index + 1) % 3;
    shell->settings.sort_key = kKeys[index];
    SettingsStore{}.save(shell->settings, nullptr);
    apply_filter(shell);
    shell->status = std::string("Sorted by ") + shell->settings.sort_key;
}

void cycle_speed(Shell* shell) {
    static const double kSpeeds[] = {0.8, 1.0, 1.25, 1.5, 1.75, 2.0};
    int index = 0;
    for (int i = 0; i < 6; ++i) {
        if (std::fabs(kSpeeds[i] - shell->settings.speed) < 0.01) {
            index = i;
            break;
        }
    }
    index = (index + 1) % 6;
    shell->settings.speed = kSpeeds[index];
    shell->player.set_speed(shell->settings.speed);
    SettingsStore{}.save(shell->settings, nullptr);
    char buf[24];
    std::snprintf(buf, sizeof(buf), "Speed %.2fx", shell->settings.speed);
    shell->status = buf;
}

int list_rows(const Shell& shell) {
    if (shell.tab == Tab::Home) return flat_count(shell);
    if (shell.tab == Tab::Library) return static_cast<int>(shell.books.size());
    if (shell.tab == Tab::Settings) return 29;
    return 0;
}

void adjust_volume(Shell* shell, const char* amixer_arg, const char* label_text) {
#if !USE_DESKTOP
    std::string cmd = std::string("amixer -q sset Master ") + amixer_arg + " >/dev/null 2>&1";
    (void)std::system(cmd.c_str());
#else
    (void)amixer_arg;
#endif
    shell->status = label_text;
}

bool run_action(Shell* shell, Action action) {
    if (!shell) return false;
    switch (action) {
        case Action::Play:
            if (shell->tab == Tab::Player) {
                if (shell->player.is_playing()) {
                    shell->player.pause();
                } else if (!shell->current.id.empty()) {
                    if (shell->player.duration() <= 0 && !shell->player.is_buffering()) {
                        play_current(shell);
                    } else {
                        shell->player.start();
                    }
                } else {
                    shell->status = "Nothing to play";
                }
            } else if (shell->tab == Tab::Home) {
                if (auto* book = flat_book(*shell, shell->row)) {
                    shell->current = *book;
                    play_current(shell);
                } else {
                    shell->status = "Nothing to play";
                }
            } else if (shell->tab == Tab::Library) {
                if (shell->row >= 0 && shell->row < static_cast<int>(shell->books.size())) {
                    shell->current = shell->books[static_cast<size_t>(shell->row)];
                    play_current(shell);
                } else {
                    shell->status = "Nothing to play";
                }
            } else if (!shell->current.id.empty()) {
                play_current(shell);
            } else {
                shell->status = "Nothing to play";
            }
            return true;
        case Action::Download:
            start_download(shell);
            return true;
        case Action::Queue:
            if (shell->current.id.empty()) {
                shell->status = "No book selected";
            } else {
                shell->queue.push_back(shell->current);
                shell->status = "Queued (" + std::to_string(shell->queue.size()) + ")";
            }
            return true;
        case Action::OpenQueue:
            open_queue(shell);
            return true;
        case Action::Author:
            if (shell->tab == Tab::Detail && !shell->current.author_id.empty()) {
                open_books_of(shell, Overlay::AuthorBooks, shell->current.author_id,
                              shell->current.author);
            } else {
                open_authors(shell);
            }
            return true;
        case Action::Series:
            if (shell->tab == Tab::Detail && !shell->current.series_id.empty()) {
                open_books_of(shell, Overlay::SeriesBooks, shell->current.series_id,
                              shell->current.series);
            } else {
                open_series(shell);
            }
            return true;
        case Action::Collections:
            open_collections(shell);
            return true;
        case Action::Bookmarks:
            open_bookmarks(shell);
            return true;
        case Action::AddBookmark:
            if (shell->current.id.empty()) {
                shell->status = "No book selected";
            } else {
                const double pos = shell->player.position() > 0 ? shell->player.position()
                                                                : shell->current.progress_seconds;
                std::string def = current_chapter_title(*shell);
                if (def.empty()) def = "Mark " + format_clock(pos);
                open_text_prompt(shell, TextInputKind::Bookmark, "New bookmark", def);
            }
            return true;
        case Action::Notes:
            open_notes(shell);
            return true;
        case Action::AddNote:
            if (shell->current.id.empty()) {
                shell->status = "No book selected";
            } else {
                open_text_prompt(shell, TextInputKind::Note, "New note", "");
            }
            return true;
        case Action::AddQuote:
            if (shell->current.id.empty()) {
                shell->status = "No book selected";
            } else {
                open_text_prompt(shell, TextInputKind::Quote, "New quote", "");
            }
            return true;
        case Action::Downloads:
            open_downloads(shell);
            return true;
        case Action::Achievements:
            open_achievements(shell);
            return true;
        case Action::Search:
            shell->search_focus = true;
            shell->search.clear();
            shell->status = "Type to search";
            return true;
        case Action::Sort:
            cycle_sort(shell);
            return true;
        case Action::Chapters:
            if (shell->current.chapters.empty()) {
                ensure_book_details(&shell->current, shell);
            }
            if (shell->current.chapters.empty()) {
                shell->status = "No chapters";
            } else {
                shell->chapters_open = true;
                shell->chapter_row = current_chapter_index(*shell);
            }
            return true;
        case Action::NextChapter:
        case Action::PrevChapter: {
            const auto& chapters = shell->current.chapters;
            if (chapters.empty()) {
                shell->status = "No chapters";
                return true;
            }
            int index = current_chapter_index(*shell);
            index += (action == Action::NextChapter) ? 1 : -1;
            if (index < 0 || index >= static_cast<int>(chapters.size())) {
                shell->status = "No chapter that way";
                return true;
            }
            shell->player.seek(chapters[static_cast<size_t>(index)].start);
            update_current_chapter_end(shell);
            shell->status = chapters[static_cast<size_t>(index)].title.empty()
                                ? "Chapter"
                                : chapters[static_cast<size_t>(index)].title;
            return true;
        }
        case Action::SleepTimer:
            cycle_sleep_timer(shell);
            return true;
        case Action::Speed:
            cycle_speed(shell);
            return true;
        case Action::SkipBack: {
            const double pos = shell->player.position() > 0 ? shell->player.position()
                                                            : shell->current.progress_seconds;
            shell->player.seek(std::max(0.0, pos - shell->settings.skip_back));
            update_current_chapter_end(shell);
            return true;
        }
        case Action::SkipForward: {
            const double pos = shell->player.position() > 0 ? shell->player.position()
                                                            : shell->current.progress_seconds;
            shell->player.seek(pos + shell->settings.skip_forward);
            update_current_chapter_end(shell);
            return true;
        }
        case Action::ClearQueue:
            shell->clear_queue_requested = true;
            shell->status = "Queue cleared";
            return true;
        case Action::Reload:
            shell->reload_requested = true;
            shell->status = "Reloading library";
            return true;
        case Action::None:
            break;
    }
    return false;
}

void on_routed(Shell* shell, RoutedKey key, char ch) {
    // Inline text prompt for Bookmark / Note creation.
    if (shell->text_input_open) {
        if (key == RoutedKey::Back) {
            shell->text_input_open = false;
            shell->status = "Cancelled";
        } else if (key == RoutedKey::Backspace) {
            if (!shell->text_input_buf.empty()) shell->text_input_buf.pop_back();
        } else if (key == RoutedKey::Enter) {
            const double pos = shell->player.position() > 0 ? shell->player.position()
                                                            : shell->current.progress_seconds;
            if (shell->text_input_kind == TextInputKind::Bookmark && !shell->text_input_buf.empty()) {
                std::string err;
                if (shell->client.add_bookmark(shell->current.id, pos, shell->text_input_buf,
                                               &err)) {
                    shell->status = "Bookmark saved";
                } else {
                    shell->status = err.empty() ? "Bookmark failed" : err;
                }
            } else if ((shell->text_input_kind == TextInputKind::Note ||
                        shell->text_input_kind == TextInputKind::Quote) &&
                       !shell->text_input_buf.empty()) {
                az::data::Note note;
                note.item_id = shell->current.id;
                note.time = pos;
                note.text = shell->text_input_buf;
                note.is_quote = (shell->text_input_kind == TextInputKind::Quote);
                az::data::NoteStore store;
                std::string err;
                if (store.add(note, &err)) {
                    store.load(&shell->notes, nullptr);
                    compute_earned_badges(shell);
                    shell->status = note.is_quote ? "Quote saved" : "Note saved";
                } else {
                    shell->status = err.empty() ? "Note save failed" : err;
                }
            } else if (shell->text_input_kind == TextInputKind::ServerUrl &&
                       !shell->text_input_buf.empty()) {
                shell->settings.server = shell->text_input_buf;
                SettingsStore{}.save(shell->settings, nullptr);
                if (shell->overlay == Overlay::SettingsOption) {
                    open_settings_option(shell);
                }
                shell->reload_requested = true;
                shell->status = "Server updated";
            } else if (shell->text_input_kind == TextInputKind::ApiToken) {
                shell->settings.token = shell->text_input_buf;
                SettingsStore{}.save(shell->settings, nullptr);
                if (!shell->settings.token.empty()) {
                    shell->downloader = std::make_unique<az::data::DownloadManager>(
                        shell->settings.stream, shell->settings.token);
                }
                if (shell->overlay == Overlay::SettingsOption) {
                    open_settings_option(shell);
                }
                shell->reload_requested = true;
                shell->status = "Token updated";
            }
            shell->text_input_open = false;
        } else if ((key == RoutedKey::Char || key == RoutedKey::Space) &&
                   shell->text_input_buf.size() < 96) {
            const char c = (key == RoutedKey::Space) ? ' ' : ch;
            if (c >= 32 && c < 127) shell->text_input_buf.push_back(c);
        }
        draw(shell);
        return;
    }

    // The search field takes every character while it has the focus.
    if (shell->search_focus && shell->tab == Tab::Library) {
        if (key == RoutedKey::Backspace) {
            if (!shell->search.empty()) shell->search.pop_back();
        } else if (key == RoutedKey::Back) {
            shell->search_focus = false;
            shell->search.clear();
            apply_filter(shell);
            shell->row = 0;
            shell->status = std::to_string(shell->books.size()) + " books";
        } else if (key == RoutedKey::Enter) {
            shell->search_focus = false;
            if (shell->search.empty()) {
                apply_filter(shell);
                shell->row = 0;
                shell->status = std::to_string(shell->books.size()) + " books";
            } else {
                std::string err;
                shell->client.search_books(shell->settings.library_id, shell->search, &shell->books,
                                           &err);
                shell->row = 0;
                shell->status = std::to_string(shell->books.size()) + " matches";
            }
        } else if ((key == RoutedKey::Char || key == RoutedKey::Space) &&
                   shell->search.size() < 64) {
            const char c = (key == RoutedKey::Space) ? ' ' : ch;
            if (c >= 32 && c < 127) shell->search.push_back(c);
        } else if (key == RoutedKey::Tab) {
            shell->search_focus = false;
        }
        draw(shell);
        return;
    }

    // Play/Pause and Volume keys work everywhere.
    if (key == RoutedKey::PlayPause) {
        run_action(shell, Action::Play);
        draw(shell);
        return;
    }
    if (key == RoutedKey::Mute) {
        adjust_volume(shell, "toggle", "Mute toggled");
        draw(shell);
        return;
    }
    if (key == RoutedKey::VolumeUp) {
        adjust_volume(shell, "5%+", "Volume +");
        draw(shell);
        return;
    }
    if (key == RoutedKey::VolumeDown) {
        adjust_volume(shell, "5%-", "Volume -");
        draw(shell);
        return;
    }

    // The chapter list is a pushed screen of its own.
    if (shell->chapters_open) {
        const int max_ch = static_cast<int>(shell->current.chapters.size()) - 1;
        if (key == RoutedKey::Up) {
            if (shell->chapter_row > 0) --shell->chapter_row;
        } else if (key == RoutedKey::Down) {
            if (shell->chapter_row < max_ch) ++shell->chapter_row;
        } else if (key == RoutedKey::PageUp) {
            shell->chapter_row = std::max(0, shell->chapter_row - 6);
        } else if (key == RoutedKey::PageDown) {
            if (max_ch >= 0) shell->chapter_row = std::min(max_ch, shell->chapter_row + 6);
        } else if (key == RoutedKey::Home) {
            shell->chapter_row = 0;
        } else if (key == RoutedKey::End) {
            if (max_ch >= 0) shell->chapter_row = max_ch;
        } else if (key == RoutedKey::Back || key == RoutedKey::Tab) {
            shell->chapters_open = false;
        } else if (key == RoutedKey::Enter && !shell->current.chapters.empty()) {
            shell->chapter_row = std::clamp(shell->chapter_row, 0, max_ch);
            shell->player.seek(
                shell->current.chapters[static_cast<size_t>(shell->chapter_row)].start);
            update_current_chapter_end(shell);
            shell->chapters_open = false;
            shell->status = "Seek chapter";
        }
        draw(shell);
        return;
    }

    // A pushed screen takes every key.
    if (shell->overlay != Overlay::None) {
        if (overlay_key(shell, key, ch)) {
            draw(shell);
            return;
        }
    }

    switch (key) {
        case RoutedKey::Tab:
            shell->tab_index = (shell->tab_index + 1) % 5;
            switch_tab(shell, static_cast<Tab>(shell->tab_index));
            break;
        case RoutedKey::NextTrack:
            run_action(shell, Action::NextChapter);
            break;
        case RoutedKey::PrevTrack:
            run_action(shell, Action::PrevChapter);
            break;
        case RoutedKey::Left:
            if (shell->bar_focus) {
                move_action(shell, -1);
            } else if (shell->tab == Tab::Player) {
                run_action(shell, Action::SkipBack);
            } else if (shell->tab == Tab::Detail) {
                shell->bar_focus = true;
                move_action(shell, -1);
            } else {
                shell->tab_index = (shell->tab_index + 4) % 5;
                switch_tab(shell, static_cast<Tab>(shell->tab_index));
            }
            break;
        case RoutedKey::Right:
            if (shell->bar_focus) {
                move_action(shell, 1);
            } else if (shell->tab == Tab::Player) {
                run_action(shell, Action::SkipForward);
            } else if (shell->tab == Tab::Detail) {
                shell->bar_focus = true;
                move_action(shell, 1);
            } else {
                shell->tab_index = (shell->tab_index + 1) % 5;
                switch_tab(shell, static_cast<Tab>(shell->tab_index));
            }
            break;
        case RoutedKey::Up:
            if (shell->bar_focus) {
                shell->bar_focus = false;
            } else if (shell->tab == Tab::Player) {
                run_action(shell, Action::Chapters);
            } else if (shell->tab == Tab::Settings) {
                if (shell->settings_row > 0) --shell->settings_row;
            } else {
                --shell->row;
            }
            break;
        case RoutedKey::Down:
            if (shell->bar_focus) {
                // Already on the bottom bar.
            } else if (shell->tab == Tab::Player) {
                shell->bar_focus = true;
            } else if (shell->tab == Tab::Settings) {
                if (shell->settings_row + 1 < 29) ++shell->settings_row;
                else if (!shell->action_bar.empty()) shell->bar_focus = true;
            } else if (!shell->action_bar.empty() && shell->row + 1 >= list_rows(*shell)) {
                shell->bar_focus = true;
            } else {
                ++shell->row;
            }
            break;
        case RoutedKey::PageUp:
            shell->bar_focus = false;
            if (shell->tab == Tab::Settings) {
                shell->settings_row = std::max(0, shell->settings_row - 8);
            } else {
                shell->row = std::max(0, shell->row - 4);
            }
            break;
        case RoutedKey::PageDown:
            shell->bar_focus = false;
            if (shell->tab == Tab::Settings) {
                shell->settings_row = std::min(28, shell->settings_row + 8);
            } else {
                shell->row += 4;
            }
            break;
        case RoutedKey::Home:
            shell->bar_focus = false;
            if (shell->tab == Tab::Settings) shell->settings_row = 0;
            else shell->row = 0;
            break;
        case RoutedKey::End:
            shell->bar_focus = false;
            if (shell->tab == Tab::Settings) shell->settings_row = 28;
            else shell->row = std::max(0, list_rows(*shell) - 1);
            break;
        case RoutedKey::Fn1:
        case RoutedKey::Fn2:
        case RoutedKey::Fn3:
        case RoutedKey::Fn4:
        case RoutedKey::Fn5:
        case RoutedKey::Fn6: {
            const int idx = static_cast<int>(key) - static_cast<int>(RoutedKey::Fn1);
            if (idx >= 0 && idx < static_cast<int>(shell->action_bar.size())) {
                shell->action_index = idx;
                shell->bar_focus = true;
                run_action(shell, shell->action_bar[static_cast<size_t>(idx)].action);
            }
            break;
        }
        case RoutedKey::Enter:
            activate(shell);
            break;
        case RoutedKey::Back:
            if (shell->bar_focus) {
                shell->bar_focus = false;
            } else if (shell->tab == Tab::Library && !shell->search.empty()) {
                shell->search.clear();
                apply_filter(shell);
                shell->row = 0;
                shell->status = std::to_string(shell->books.size()) + " books";
            } else if (shell->tab == Tab::Detail || shell->tab == Tab::Player) {
                switch_tab(shell, static_cast<Tab>(shell->tab_index));
            } else {
                shell->status = "Hold ESC to exit";
            }
            break;
        case RoutedKey::Space:
            if (shell->player.is_playing()) {
                shell->player.pause();
            } else if (!shell->current.id.empty()) {
                if (shell->player.duration() <= 0 && !shell->player.is_buffering()) {
                    play_current(shell);
                } else {
                    shell->player.start();
                }
            }
            break;
        default:
            // Direct tab number shortcuts 1..5 (when not in text input).
            if (ch >= '1' && ch <= '5') {
                shell->tab_index = ch - '1';
                switch_tab(shell, static_cast<Tab>(shell->tab_index));
                break;
            }
            if (ch == 'm' && !shell->action_bar.empty()) {
                shell->bar_focus = !shell->bar_focus;
                break;
            }
            if (ch == 'p' && (shell->tab == Tab::Home || shell->tab == Tab::Library ||
                              shell->tab == Tab::Detail)) {
                run_action(shell, Action::Play);
            } else if (ch == 'q') {
                run_action(shell, Action::Queue);
            } else if (ch == 'd' && shell->tab == Tab::Detail) {
                run_action(shell, Action::Download);
            } else if (ch == 'a' && (shell->tab == Tab::Detail || shell->tab == Tab::Home ||
                                     shell->tab == Tab::Library)) {
                run_action(shell, Action::Author);
            } else if (ch == 's' && (shell->tab == Tab::Detail || shell->tab == Tab::Home ||
                                     shell->tab == Tab::Library)) {
                run_action(shell, Action::Series);
            } else if (ch == 's' && shell->tab == Tab::Player) {
                run_action(shell, Action::Speed);
            } else if (ch == 'b' && (shell->tab == Tab::Player || shell->tab == Tab::Detail)) {
                run_action(shell, Action::AddBookmark);
            } else if (ch == 'n' && (shell->tab == Tab::Player || shell->tab == Tab::Detail)) {
                run_action(shell, Action::AddNote);
            } else if (ch == 'u' && (shell->tab == Tab::Player || shell->tab == Tab::Detail)) {
                run_action(shell, Action::AddQuote);
            } else if (ch == 'b' && (shell->tab == Tab::Library || shell->tab == Tab::Home)) {
                run_action(shell, Action::Bookmarks);
            } else if (ch == 'n' && (shell->tab == Tab::Library || shell->tab == Tab::Home ||
                                     shell->tab == Tab::Stats)) {
                run_action(shell, Action::Notes);
            } else if (ch == 'w') {
                open_queue(shell);
            } else if (ch == 'o' && (shell->tab == Tab::Library || shell->tab == Tab::Home)) {
                run_action(shell, Action::Collections);
            } else if (ch == 'l' && (shell->tab == Tab::Library || shell->tab == Tab::Home ||
                                     shell->tab == Tab::Settings)) {
                run_action(shell, Action::Downloads);
            } else if (ch == 'r' && (shell->tab == Tab::Home || shell->tab == Tab::Library ||
                                     shell->tab == Tab::Settings)) {
                run_action(shell, Action::Reload);
            } else if (ch == '/') {
                if (shell->tab != Tab::Library) {
                    shell->tab_index = 1;
                    switch_tab(shell, Tab::Library);
                }
                run_action(shell, Action::Search);
            } else if (ch == ',' && shell->tab == Tab::Player) {
                const double pos = shell->player.position() > 0 ? shell->player.position()
                                                                : shell->current.progress_seconds;
                shell->player.seek(std::max(0.0, pos - 10.0));
                update_current_chapter_end(shell);
            } else if (ch == '.' && shell->tab == Tab::Player) {
                const double pos = shell->player.position() > 0 ? shell->player.position()
                                                                : shell->current.progress_seconds;
                shell->player.seek(pos + 10.0);
                update_current_chapter_end(shell);
            }
            break;
    }
    if (shell->settings_row < 0) shell->settings_row = 0;
    if (shell->settings_row > 28) shell->settings_row = 28;
    clamp_row(shell);
    if (shell->tab == Tab::Player && !shell->chapters_open && !shell->text_input_open) {
        const double pos = shell->player.position() > 0 ? shell->player.position()
                                                        : shell->current.progress_seconds;
        const std::string clock_s = format_clock(pos);
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%s  %s",
                      shell->player.is_playing() ? "Playing" : "Paused", clock_s.c_str());
        shell->status = buf;
    }
    draw(shell);
}

bool on_lvgl_key(uint32_t key, const char*, bool long_pressed, void*) {
    if (!g) return false;
    if (long_pressed) {
        if (key == LV_KEY_ESC) {
            g->player.stop();
            flush_pending_progress(g);
            SettingsStore{}.save(g->settings, nullptr);
            if (g_on_quit) g_on_quit();
            return true;
        }
        return false;
    }

    RoutedKey routed = RoutedKey::None;
    char ch = 0;
    const bool text_focused = (g->search_focus && g->tab == Tab::Library) || g->text_input_open;
    switch (key) {
        case LV_KEY_UP: routed = RoutedKey::Up; break;
        case LV_KEY_DOWN: routed = RoutedKey::Down; break;
        case LV_KEY_LEFT: routed = RoutedKey::Left; break;
        case LV_KEY_RIGHT: routed = RoutedKey::Right; break;
        case LV_KEY_ENTER: routed = RoutedKey::Enter; break;
        case LV_KEY_ESC: routed = RoutedKey::Back; break;
        case LV_KEY_BACKSPACE: routed = RoutedKey::Backspace; break;
        case LV_KEY_DEL: routed = RoutedKey::Delete; break;
        case LV_KEY_NEXT: routed = RoutedKey::Tab; break;
        case LV_KEY_HOME: routed = RoutedKey::Home; break;
        case LV_KEY_END: routed = RoutedKey::End; break;
        case ::platform::kKeyF1: routed = RoutedKey::Fn1; break;
        case ::platform::kKeyF2: routed = RoutedKey::Fn2; break;
        case ::platform::kKeyF3: routed = RoutedKey::Fn3; break;
        case ::platform::kKeyF4: routed = RoutedKey::Fn4; break;
        case ::platform::kKeyF5: routed = RoutedKey::Fn5; break;
        case ::platform::kKeyF6: routed = RoutedKey::Fn6; break;
        case ::platform::kKeyPageUp: routed = RoutedKey::PageUp; break;
        case ::platform::kKeyPageDown: routed = RoutedKey::PageDown; break;
        case ::platform::kKeyNextTrack: routed = RoutedKey::NextTrack; break;
        case ::platform::kKeyPrevTrack: routed = RoutedKey::PrevTrack; break;
        case ::platform::kKeyPlayPause: routed = RoutedKey::PlayPause; break;
        case ::platform::kKeyMute: routed = RoutedKey::Mute; break;
        case ::platform::kKeyVolumeUp: routed = RoutedKey::VolumeUp; break;
        case ::platform::kKeyVolumeDown: routed = RoutedKey::VolumeDown; break;
        case ' ': routed = RoutedKey::Space; break;
        default:
            if (key >= 32 && key < 127) {
                ch = static_cast<char>(key);
                routed = route_key(az::platform::Action::Char, ch, text_focused);
            }
            break;
    }
    if (routed == RoutedKey::None) return false;
    on_routed(g, routed, ch);
    return true;
}

bool fetch_next_cover(Shell* shell) {
    if (!shell || shell->settings.token.empty()) return false;
    az::data::CoverCache cache(shell->settings.stream, shell->settings.token);

    if (shell->tab == Tab::Detail && !shell->current.id.empty() &&
        cache.cached(shell->current.id, kCoverLarge).empty()) {
        std::string path;
        std::string error;
        if (cache.ensure(shell->current.id, kCoverLarge, &path, &error)) {
            cache.prune(shell->settings.cover_cache_mb);
            return true;
        }
    }

    if (shell->tab == Tab::Player && !shell->current.id.empty() &&
        cache.cached(shell->current.id, kCoverPlayer).empty()) {
        std::string path;
        std::string error;
        if (cache.ensure(shell->current.id, kCoverPlayer, &path, &error)) {
            cache.prune(shell->settings.cover_cache_mb);
            return true;
        }
    }

    for (const auto* book : visible_books(*shell)) {
        if (book->id.empty()) continue;
        if (!cache.cached(book->id, kCoverWidth).empty()) continue;
        std::string path;
        std::string error;
        if (cache.ensure(book->id, kCoverWidth, &path, &error)) {
            cache.prune(shell->settings.cover_cache_mb);
            return true;
        }
        return false;
    }
    return false;
}

std::vector<const az::data::Book*> visible_books(const Shell& shell) {
    std::vector<const az::data::Book*> wanted;
    if (shell.tab == Tab::Detail || shell.tab == Tab::Player) {
        if (!shell.current.id.empty()) wanted.push_back(&shell.current);
        return wanted;
    }
    if (shell.tab == Tab::Library) {
        const int first = std::max(0, shell.row - 3);
        for (int i = first; i < static_cast<int>(shell.books.size()) && i < first + 8; ++i) {
            wanted.push_back(&shell.books[static_cast<size_t>(i)]);
        }
        return wanted;
    }
    // Home: fetch around the current row so scrolling down populates later shelves.
    int idx = 0;
    const int first = std::max(0, shell.row - 2);
    for (const auto& shelf : shell.shelves) {
        for (const auto& book : shelf.books) {
            if (idx >= first) {
                wanted.push_back(&book);
                if (wanted.size() >= 8) return wanted;
            }
            ++idx;
        }
    }
    return wanted;
}

void fetch_visible_covers(Shell* shell, int limit) {
    if (!shell || shell->settings.token.empty()) return;
    az::data::CoverCache cache(shell->settings.stream, shell->settings.token);
    int fetched = 0;
    for (const auto* book : visible_books(*shell)) {
        if (fetched >= limit) break;
        if (book->id.empty()) continue;
        if (!cache.cached(book->id, kCoverWidth).empty()) continue;
        std::string path;
        std::string error;
        if (cache.ensure(book->id, kCoverWidth, &path, &error)) ++fetched;
    }
}

void tick(lv_timer_t*) {
    if (!g) return;

    flush_pending_progress(g);
    if (g->player.is_playing()) {
        update_current_chapter_end(g);
    }

    if (g->player.take_sleep_expired()) {
        if (g->settings.sleep_end_action == "stop") {
            g->player.stop();
            g->status = "Sleep timer stopped";
        } else {
            g->status = "Sleep timer paused";
        }
        g->sleep_minutes = 0;
        draw(g);
    }

    if (g->player.take_playback_finished()) {
        std::string err;
        g->client.set_progress(g->current, g->current.duration, true, &err);
        update_book_progress_everywhere(g, g->current.id, g->current.duration, g->current.duration,
                                        true);
        if (!g->queue.empty()) {
            g->current = g->queue.front();
            g->queue.erase(g->queue.begin());
            play_current(g);
        } else {
            g->status = "Finished book";
            draw(g);
        }
    }

    if (g->reload_requested) {
        g->reload_requested = false;
        load_library(g, true);
        draw(g);
        return;
    }
    if (g->filter_requested) {
        g->filter_requested = false;
        apply_filter(g);
        clamp_row(g);
        draw(g);
        return;
    }
    if (g->clear_queue_requested) {
        g->clear_queue_requested = false;
        g->queue.clear();
        draw(g);
        return;
    }
    if (g->clear_downloads_requested) {
        g->clear_downloads_requested = false;
        if (g->downloader) {
            for (const auto& entry : g->downloader->entries()) g->downloader->remove(entry.item_id);
        }
        g->downloads.clear();
        draw(g);
        return;
    }

    static bool last_playing = false;
    static bool last_buffering = false;
    static std::string last_error;
    const bool now_playing = g->player.is_playing();
    const bool now_buffering = g->player.is_buffering();
    const std::string now_error = g->player.last_error();

    if (g->overlay == Overlay::Downloads) {
        open_downloads(g);
        draw(g);
    } else if (g->tab == Tab::Player &&
               (now_playing || now_buffering || now_playing != last_playing ||
                now_buffering != last_buffering || now_error != last_error)) {
        if (now_playing) {
            const double pos = g->player.position() > 0 ? g->player.position()
                                                        : g->current.progress_seconds;
            const std::string clock_s = format_clock(pos);
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%s  %s",
                          now_buffering ? "Buffering" : "Playing", clock_s.c_str());
            g->status = buf;
        } else if (!now_error.empty()) {
            g->status = now_error;
        }
        draw(g);
    }
    last_playing = now_playing;
    last_buffering = now_buffering;
    last_error = now_error;

    if (fetch_next_cover(g)) draw(g);
}

}  // namespace

void trigger_action_bar_index(Shell* shell, int index) {
    if (!shell || index < 0 || index >= static_cast<int>(shell->action_bar.size())) return;
    shell->action_index = index;
    shell->bar_focus = true;
    run_action(shell, shell->action_bar[static_cast<size_t>(index)].action);
    draw(shell);
}

void open_text_prompt(Shell* shell, TextInputKind kind, const std::string& title,
                      const std::string& initial) {
    if (!shell) return;
    shell->text_input_open = true;
    shell->text_input_kind = kind;
    shell->text_input_title = title;
    shell->text_input_buf = initial;
}

bool open_server_info(Shell* shell) {
    if (!shell) return false;
    shell->overlay_lines = {"Server URL", "Stream proxy", "Libraries", "Books loaded",
                            "Audio RT prio", "Free storage"};
    shell->overlay_details = {
        shell->settings.server,
        shell->settings.stream,
        std::to_string(shell->libraries.size()),
        std::to_string(shell->all_books.size()),
        std::to_string(shell->player.audio_priority()),
        shell->downloader
            ? std::to_string(shell->downloader->free_space_bytes() / (1024ull * 1024ull)) + " MB"
            : "n/a",
    };
    shell->overlay_parent =
        (shell->overlay == Overlay::SettingsOption) ? Overlay::SettingsOption : Overlay::None;
    shell->overlay_title = "Server info";
    shell->overlay = Overlay::ServerInfo;
    shell->overlay_row = 0;
    return true;
}

bool open_keyboard_map(Shell* shell) {
    if (!shell) return false;
    shell->overlay_lines = {
        "F / X / Z / C",
        "ENTER / SPACE",
        "M  or  Fn+1..6",
        "1..5  or  TAB",
        "/  (Library/Home)",
        "B / N / U",
        ", / .  (Player)",
        "Fn+K / Fn+N",
        "Fn+L / Fn+M",
        "Fn+Q / W / E",
        "Fn+A / S / D",
        "ESC / Hold ESC",
    };
    shell->overlay_details = {
        "Up / Down / Left / Right",
        "Activate / Play-Pause",
        "Action Bar / Click btn 1..6",
        "Switch tabs",
        "Search books",
        "Bookmark / Note / Quote",
        "Scrub -10s / +10s",
        "Top / Bottom of list",
        "Page Up / Page Down",
        "Play / Prev Ch / Next Ch",
        "Mute / Vol- / Vol+",
        "Back / Exit app",
    };
    shell->overlay_parent =
        (shell->overlay == Overlay::SettingsOption) ? Overlay::SettingsOption : Overlay::None;
    shell->overlay_title = "Keyboard map";
    shell->overlay = Overlay::KeyboardMap;
    shell->overlay_row = 0;
    return true;
}

int start_absorb_shell(std::function<void()> on_quit,
                       std::function<void(bool)> on_dark_mode) {
    static Shell shell;
    g = &shell;
    g_on_quit = std::move(on_quit);
    g->on_dark_mode = std::move(on_dark_mode);
    SettingsStore store;
    store.load(&g->settings, nullptr);
    if (g->on_dark_mode) {
        g->on_dark_mode(g->settings.dark);
    }
    if (g->settings.token.empty()) {
        g->status = "No API token - set ABS_TOKEN";
    } else {
        g->downloader =
            std::make_unique<az::data::DownloadManager>(g->settings.stream, g->settings.token);
        load_library(g);
    }
    g->player.set_speed(g->settings.speed);
    g->player.set_audio_device(g->settings.audio_device);
    apply_sleep_end_action(g);
    ::platform::set_global_key_listener(on_lvgl_key, nullptr);
    ::platform::set_nav_shortcut_mode(false);
    ensure_fs();
    refresh_action_bar(g);
    draw(g);
    if (std::getenv("AZ_SCREENSHOT")) {
        const char* view = std::getenv("AZ_SCREENSHOT_VIEW");
        const std::string which = view ? view : "home";
        if (which == "library") {
            g->tab_index = 1;
            switch_tab(g, Tab::Library);
        } else if (which == "player") {
            if (!g->books.empty()) {
                if (g->current.id.empty()) g->current = g->books.front();
                ensure_book_details(&g->current, g);
                g->player.set_speed(g->settings.speed);
                g->tab_index = 2;
                switch_tab(g, Tab::Player);
            }
        } else if (which == "settings") {
            g->tab_index = 4;
            switch_tab(g, Tab::Settings);
        } else if (which == "detail") {
            if (!g->books.empty()) {
                if (g->current.id.empty()) g->current = g->books.front();
                ensure_book_details(&g->current, g);
                switch_tab(g, Tab::Detail);
            }
        } else if (which == "stats") {
            g->tab_index = 3;
            switch_tab(g, Tab::Stats);
        }
        draw(g);
        fetch_visible_covers(g, 12);
        if ((which == "detail" || which == "player") && !g->current.id.empty()) {
            az::data::CoverCache cache(g->settings.stream, g->settings.token);
            std::string path;
            std::string error;
            const int size = (which == "detail") ? kCoverLarge : kCoverPlayer;
            cache.ensure(g->current.id, size, &path, &error);
        }
        draw(g);
        lv_refr_now(nullptr);
        const auto shot = ::platform::screenshot::capture_active_screen();
        if (!shot.path.empty()) std::fprintf(stderr, "screenshot %s\n", shot.path.c_str());
        std::exit(0);
    }
    lv_timer_create(tick, 1000, nullptr);
    return 0;
}

}  // namespace az::app
