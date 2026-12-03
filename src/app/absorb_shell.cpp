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

#include <lvgl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

namespace az::app {
namespace {

// Runs one action. The action bar and the letter shortcuts both come here, so
// a button and its shortcut always do the same thing.
bool run_action(Shell* shell, Action action);

// Switches to another tab and rebuilds its action bar.
void switch_tab(Shell* shell, Tab tab);

// The rows of a shelf are the books of that shelf.
int flat_count(const Shell& shell) {
    int n = 0;
    for (const auto& shelf : shell.shelves) n += static_cast<int>(shelf.books.size());
    return n;
}

// The book at a flat index across all shelves.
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

// The chapters of a book, from the proxy's metadata endpoint.
void fill_chapters(az::data::Book* book, const Shell& shell) {
    if (!book || book->id.empty() || !book->chapters.empty() || shell.settings.token.empty()) return;
    az::data::Http http;
    const auto res = http.get(shell.settings.stream + "/items/" + book->id + "/meta?token=" +
                              az::data::Http::url_encode(shell.settings.token));
    az::data::JsonValue v;
    std::string err;
    if (res.status != 200 || !az::data::json_parse(res.body, &v, &err)) return;
    if (const auto* chapters = v.member("chapters"); chapters && chapters->is_array()) {
        for (size_t i = 0; i < chapters->size(); ++i) {
            az::data::Chapter ch;
            if (const auto* s = chapters->at(i).member("start")) ch.start = s->as_double();
            if (const auto* e = chapters->at(i).member("end")) ch.end = e->as_double();
            if (const auto* t = chapters->at(i).member("title")) ch.title = t->as_string();
            book->chapters.push_back(std::move(ch));
        }
    }
}

// Loads the library from the server. `reload` forces a fresh load even when
// the library id is already known.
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
    // The settings screen names the libraries by their names, so it needs
    // the list the server just gave.
    shell->libraries = libs;
    if (shell->settings.library_id.empty() || reload) {
        for (const auto& lib : libs) {
            if (lib.media_type != "podcast") {
                shell->settings.library_id = lib.id;
                break;
            }
        }
        if (shell->settings.library_id.empty()) shell->settings.library_id = libs[0].id;
    }
    shell->client.list_shelves(shell->settings.library_id, &shell->shelves, &err);
    shell->client.list_books(shell->settings.library_id, &shell->books, &err);
    shell->all_books = shell->books;
    std::vector<az::data::Book> progress;
    if (shell->client.get_progress(&progress, &err)) {
        for (auto& book : shell->books) {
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
    shell->client.year_stats(2026, &sessions, &shell->stats_total, nullptr);
    shell->loaded = true;
    shell->status = std::to_string(shell->books.size()) + " books";
}

// Starts the download of the current book.
void start_download(Shell* shell) {
    if (!shell->downloader || shell->current.id.empty()) {
        shell->status = "No downloader";
        return;
    }
    shell->downloader->start(shell->current.id, shell->current.title, shell->current.author);
    shell->status = "Downloading " + shell->current.title;
}

// Plays the current book, from the local file when it was downloaded.
void play_current(Shell* shell) {
    if (shell->current.id.empty()) return;
    fill_chapters(&shell->current, *shell);
    shell->player.set_speed(shell->settings.speed);
    shell->player.set_progress_callback([](double seconds, double duration) {
        if (!g) return;
        g->current.progress_seconds = seconds;
        g->current.duration = duration;
        std::string err;
        g->client.set_progress(g->current, seconds, seconds + 2 >= duration && duration > 0, &err);
    });
    const int offset = static_cast<int>(shell->current.progress_seconds);
    if (shell->downloader && shell->downloader->is_downloaded(shell->current.id)) {
        shell->player.open_file(shell->downloader->local_path(shell->current.id),
                                shell->current.duration);
        shell->status = "Playing offline";
    } else {
        shell->player.open_stream(shell->client.stream_url(shell->current.id, offset),
                                  shell->settings.token, shell->current.duration);
        shell->status = "Playing";
    }
    shell->player.start();
    // The player screen replaces the screen the play came from.
    shell->tab_index = 2;
    switch_tab(shell, Tab::Player);
}

// Applies the library filter and sort to the visible book list.
void apply_filter(Shell* shell) {
    az::data::FilterState filter;
    filter.sort_key = shell->settings.sort_key;
    filter.sort_descending = shell->settings.sort_descending;
    shell->books = az::data::apply_filter(shell->all_books, filter);
}

// Closes the pushed screen and returns to the tab underneath.
void close_overlay(Shell* shell) {
    shell->overlay = Overlay::None;
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    shell->overlay_books.clear();
    shell->overlay_row = 0;
}

void draw_home(Shell* shell, lv_obj_t* scr, int y0, int body) {
    int y = y0;
    int index = 0;
    for (const auto& shelf : shell->shelves) {
        if (y + 20 > y0 + body) break;
        label(scr, 4, y, 312, shelf.title.c_str(), accent_color());
        y += 20;
        for (const auto& book : shelf.books) {
            if (y + 18 > y0 + body) break;
            const bool sel = index == shell->row;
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
    if (shell->shelves.empty()) label(scr, 8, y0 + 8, 300, shell->status.c_str(), 0xE6E6E6);
}

void draw_library(Shell* shell, lv_obj_t* scr, int y0, int body) {
    // The header names the search field and how many books it found.
    char head[96];
    if (shell->search_focus) {
        std::snprintf(head, sizeof(head), "Search: %s_", shell->search.c_str());
    } else {
        std::snprintf(head, sizeof(head), "%zu books  %s", shell->books.size(),
                      shell->settings.sort_key.c_str());
    }
    label(scr, 4, y0, 312, head, accent_color());
    int y = y0 + 14;
    const int start = std::max(0, shell->row - 8);
    // A row is 18 pixels tall, so the last one has to start early enough to
    // finish above the action bar.
    for (int i = start; i < static_cast<int>(shell->books.size()) && y + 18 <= y0 + body; ++i) {
        const bool sel = i == shell->row;
        if (sel) fill(scr, 2, y, 316, 18, 0x24302E);
        label(scr, 6, y + 2, 308, shell->books[static_cast<size_t>(i)].title.c_str(),
              sel ? 0xFFFFFF : 0xE6E6E6);
        y += 20;
    }
    if (shell->books.empty()) label(scr, 6, y0 + 18, 308, "No books match", 0xC4C4C4);
}

void draw_detail(Shell* shell, lv_obj_t* scr, int y0, int body) {
    label(scr, 4, y0, 312, shell->current.title.c_str(), 0xFFFFFF);
    label(scr, 4, y0 + 14, 312, shell->current.author.c_str(), accent_color());
    char meta[160];
    std::snprintf(meta, sizeof(meta), "%d  %.0f min  %d ch  %s", shell->current.year,
                  shell->current.duration / 60.0, shell->current.chapter_count,
                  shell->current.narrator.c_str());
    label(scr, 4, y0 + 28, 312, meta, 0xC4C4C4);
    label(scr, 4, y0 + 44, 312, shell->current.description.c_str(), 0xE6E6E6);

    // The action line: what Enter does and what the letter keys do. The
    // action bar below names the same actions as buttons.
    char actions[120];
    std::snprintf(actions, sizeof(actions), "Enter play  d download  b bookmarks  q queue");
    label(scr, 4, y0 + body - 14, 312, actions, 0x8A8A8A);

    // The download state of this book, when there is one.
    if (shell->downloader && !shell->current.id.empty()) {
        const auto state = shell->downloader->state_of(shell->current.id);
        if (state != az::data::DownloadState::Idle) {
            const char* text = "";
            if (state == az::data::DownloadState::Ready) text = "Downloaded - plays offline";
            else if (state == az::data::DownloadState::Transferring) text = "Downloading...";
            else if (state == az::data::DownloadState::Transcoding) text = "Transcoding...";
            else if (state == az::data::DownloadState::Failed) text = "Download failed";
            else if (state == az::data::DownloadState::Queued) text = "Queued";
            if (*text) label(scr, 4, y0 + body - 28, 312, text, accent_color());
        }
    }
}

void draw_player(Shell* shell, lv_obj_t* scr, int y0, int body) {
    label(scr, 4, y0, 312,
          shell->current.title.empty() ? "Nothing absorbing yet" : shell->current.title.c_str(),
          0xFFFFFF);
    label(scr, 4, y0 + 16, 312, shell->current.author.c_str(), accent_color());
    const double pos = shell->player.position();
    const double dur = shell->current.duration > 0 ? shell->current.duration : shell->player.duration();
    const int pct = dur > 0 ? static_cast<int>(pos / dur * 100.0) : 0;
    fill(scr, 8, y0 + 40, 304, 6, 0x2A2A2A);
    fill(scr, 8, y0 + 40, std::max(2, 304 * pct / 100), 6, accent_color());
    char times[96];
    std::snprintf(times, sizeof(times), "%d:%02d / %d:%02d   %s   %.2fx",
                  static_cast<int>(pos) / 60, static_cast<int>(pos) % 60,
                  static_cast<int>(dur) / 60, static_cast<int>(dur) % 60,
                  shell->player.is_playing() ? "playing" : "paused", shell->settings.speed);
    label(scr, 4, y0 + 52, 312, times, 0xE6E6E6);
    char extra[96];
    std::snprintf(extra, sizeof(extra), "sleep %s   queue %zu   chapters %zu",
                  shell->sleep_minutes ? (std::to_string(shell->sleep_minutes) + "m").c_str() : "off",
                  shell->queue.size(), shell->current.chapters.size());
    label(scr, 4, y0 + 68, 312, extra, 0xC4C4C4);
    label(scr, 4, y0 + 84, 312, "Up chapters  Down sleep  Space play", 0x8A8A8A);
    if (!shell->player.last_error().empty())
        label(scr, 4, y0 + 86, 312, shell->player.last_error().c_str(), 0xCC4436);
}

void draw_stats(Shell* shell, lv_obj_t* scr, int y0, int body) {
    char line[96];
    std::snprintf(line, sizeof(line), "Listened %.1f h in 2026", shell->stats_total / 3600.0);
    label(scr, 4, y0 + 4, 312, line, 0xFFFFFF);
    label(scr, 4, y0 + 22, 312, "From Audiobookshelf listening sessions", 0xC4C4C4);
    int in_progress = 0;
    int finished = 0;
    for (const auto& b : shell->books) {
        if (b.finished) ++finished;
        else if (b.progress_seconds > 0) ++in_progress;
    }
    std::snprintf(line, sizeof(line), "%d in progress   %d finished", in_progress, finished);
    label(scr, 4, y0 + 40, 312, line, accent_color());
    std::snprintf(line, sizeof(line), "%d badges earned", shell->achievements_earned);
    label(scr, 4, y0 + 58, 312, line, 0xC4C4C4);
}

// The hint line at the bottom of a pushed screen, telling the reader what
// the keys do there.
std::string overlay_footer(const Shell& shell) {
    switch (shell.overlay) {
        case Overlay::Authors: return "Enter books   Back close";
        case Overlay::Series: return "Enter books   Back close";
        case Overlay::Collections: return "Enter books   Back close";
        case Overlay::AuthorBooks:
        case Overlay::SeriesBooks:
        case Overlay::CollectionBooks: return "Enter open   Back close";
        case Overlay::Queue: return "Enter open   Back close";
        case Overlay::Bookmarks: return "Enter seek   Del remove   Back close";
        case Overlay::Notes: return "Enter seek   Back close";
        case Overlay::Achievements: return "Back close";
        case Overlay::Downloads: return "Enter download   Del remove   Back close";
        case Overlay::SettingsOption: return "Left Right change   Back close";
        case Overlay::None: return "";
    }
    return "";
}

// The option list of the open settings group.
void draw_settings_option(Shell* shell, lv_obj_t* scr) {
    std::vector<std::string> labels;
    std::vector<std::string> values;
    for (const auto& option : shell->settings_options) {
        labels.push_back(option.label);
        // A disabled option shows why, not its value.
        values.push_back(option.enabled ? option.value : option.reason);
    }
    draw_list_screen(scr, shell->settings_option_title, labels, values, shell->overlay_row,
                     "Left Right change   Back close");
}

// The whole screen: the tab strip, the content, the status line.
// The buttons of the action bar of each screen. The bar names what the
// screen can do, so the reader never has to remember a shortcut.
void refresh_action_bar(Shell* shell);

// Switches to another tab and rebuilds its action bar.
void switch_tab(Shell* shell, Tab tab) {
    if (!shell) return;
    shell->tab = tab;
    shell->row = 0;
    shell->bar_focus = false;
    refresh_action_bar(shell);
}

void refresh_action_bar(Shell* shell) {
    if (!shell) return;
    switch (shell->tab) {
        case Tab::Home:
            set_action_bar(shell, {{Action::Play, "Play"}, {Action::Author, "Authors"},
                                   {Action::Series, "Series"}, {Action::OpenQueue, "Queue"}});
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
            set_action_bar(shell, {{Action::Play, "Play"}, {Action::SkipBack, "Back"},
                                   {Action::SkipForward, "Fwd"}, {Action::PrevChapter, "Prev"},
                                   {Action::NextChapter, "Next"}, {Action::Chapters, "Chaps"},
                                   {Action::SleepTimer, "Sleep"}, {Action::Speed, "Speed"}});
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
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0E0E0E), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(scr, LV_LAYOUT_NONE);

    for (int i = 0; i < 5; ++i) {
        const bool on = shell->tab_index == i && shell->tab != Tab::Detail;
        fill(scr, i * 64, 0, 63, kTabH, on ? 0x1A3A36 : 0x161616);
        label(scr, i * 64 + 4, 2, 56, kTabName[i], on ? accent_color() : 0xC4C4C4);
    }
    fill(scr, 0, kTabH, kScreenW, 1, 0x2A2A2A);
    label(scr, 2, kScreenH - 12, kScreenW - 4, shell->status.c_str(), 0x8A8A8A);

    const int y0 = kTabH + 2;
    // The action bar sits above the status line; the content gets the rest.
    const int bar_h = shell->action_bar.empty() ? 0 : 17;
    const int body = kScreenH - y0 - 14 - bar_h;

    if (shell->overlay != Overlay::None) {
        // A pushed screen covers the tab strip entirely.
        if (shell->overlay == Overlay::SettingsOption) {
            draw_settings_option(shell, scr);
            return;
        }
        draw_list_screen(scr, shell->overlay_title, shell->overlay_lines, shell->overlay_details,
                         shell->overlay_row, overlay_footer(*shell));
        return;
    }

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
    if (n <= 0) {
        shell->row = 0;
        return;
    }
    if (shell->row < 0) shell->row = 0;
    if (shell->row >= n) shell->row = n - 1;
}

// Opens the entity list of the current selection.
void open_entity(Shell* shell, const std::string& id, const std::string& name, Overlay kind) {
    if (kind == Overlay::AuthorBooks) open_books_of(shell, Overlay::AuthorBooks, id, name);
    else if (kind == Overlay::SeriesBooks) open_books_of(shell, Overlay::SeriesBooks, id, name);
    else if (kind == Overlay::CollectionBooks) open_books_of(shell, Overlay::CollectionBooks, id, name);
}

void activate(Shell* shell) {
    if (shell->overlay != Overlay::None) {
        // Enter on an overlay row opens the thing that row names.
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
                    const auto& collection = shell->collections[static_cast<size_t>(shell->overlay_row)];
                    open_entity(shell, collection.id, collection.name, Overlay::CollectionBooks);
                }
                break;
            case Overlay::AuthorBooks:
            case Overlay::SeriesBooks:
            case Overlay::CollectionBooks:
                if (shell->overlay_row < static_cast<int>(shell->overlay_books.size())) {
                    shell->current = shell->overlay_books[static_cast<size_t>(shell->overlay_row)];
                    close_overlay(shell);
                    switch_tab(shell, Tab::Detail);
                }
                break;
            case Overlay::Queue:
                if (shell->overlay_row < static_cast<int>(shell->queue.size())) {
                    shell->current = shell->queue[static_cast<size_t>(shell->overlay_row)];
                    close_overlay(shell);
                    switch_tab(shell, Tab::Detail);
                }
                break;
            case Overlay::Bookmarks:
                // A bookmark jumps the player to the position it marks.
                if (shell->overlay_row < static_cast<int>(shell->bookmarks.size())) {
                    const auto& bookmark = shell->bookmarks[static_cast<size_t>(shell->overlay_row)];
                    shell->player.seek(bookmark.time);
                    shell->status = "Seek to bookmark";
                    close_overlay(shell);
                }
                break;
            case Overlay::Notes:
                if (shell->overlay_row < static_cast<int>(shell->notes.size())) {
                    const auto& note = shell->notes[static_cast<size_t>(shell->overlay_row)];
                    shell->player.seek(note.time);
                    shell->status = note.is_quote ? "Seek to quote" : "Seek to note";
                    close_overlay(shell);
                }
                break;
            case Overlay::Downloads:
                // Enter starts the download of the selected book.
                if (shell->overlay_row < static_cast<int>(shell->downloads.size())) {
                    const auto& entry = shell->downloads[static_cast<size_t>(shell->overlay_row)];
                    if (shell->downloader) {
                        shell->downloader->start(entry.item_id, entry.title, entry.author);
                        shell->status = "Downloading " + entry.title;
                    }
                }
                break;
            case Overlay::Achievements:
            case Overlay::SettingsOption:
                break;
            case Overlay::None:
                break;
        }
        return;
    }

    // The action bar takes the Enter key while it holds the focus.
    if (shell->bar_focus) {
        run_action(shell, current_action(*shell));
        return;
    }

    switch (shell->tab) {
        case Tab::Home:
            if (auto* book = flat_book(*shell, shell->row)) {
                shell->current = *book;
                fill_chapters(&shell->current, *shell);
                switch_tab(shell, Tab::Detail);
            }
            break;
        case Tab::Library:
            if (shell->row >= 0 && shell->row < static_cast<int>(shell->books.size())) {
                shell->current = shell->books[static_cast<size_t>(shell->row)];
                fill_chapters(&shell->current, *shell);
                switch_tab(shell, Tab::Detail);
            }
            break;
        case Tab::Detail:
            play_current(shell);
            break;
        case Tab::Player:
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

// The keys of a pushed screen.
bool overlay_key(Shell* shell, RoutedKey key, char ch) {
    switch (shell->overlay) {
        case Overlay::SettingsOption:
            return settings_option_key(shell, key, ch);
        case Overlay::None:
            break;
        default:
            break;
    }
    switch (key) {
        case RoutedKey::Up:
            if (shell->overlay_row > 0) --shell->overlay_row;
            return true;
        case RoutedKey::Down:
            if (shell->overlay_row + 1 < static_cast<int>(shell->overlay_lines.size()))
                ++shell->overlay_row;
            return true;
        case RoutedKey::Enter:
            activate(shell);
            return true;
        case RoutedKey::Back:
            if (shell->overlay == Overlay::SettingsOption) {
                // Back leaves the option list and returns to the group list.
                shell->settings_options.clear();
                shell->overlay = Overlay::None;
                return true;
            }
            close_overlay(shell);
            return true;
        case RoutedKey::Tab:
            close_overlay(shell);
            return true;
        default:
            break;
    }
    // The delete key removes the selected row of a pushed screen. The letter
    // "x" cannot be used for it, because the keypad's "x" is the down arrow.
    switch (shell->overlay) {
        case Overlay::Downloads:
            if (key == RoutedKey::Delete &&
                shell->overlay_row < static_cast<int>(shell->downloads.size())) {
                const auto item_id = shell->downloads[static_cast<size_t>(shell->overlay_row)].item_id;
                if (shell->downloader) {
                    shell->downloader->remove(item_id);
                    open_downloads(shell);
                    shell->status = "Download removed";
                }
                return true;
            }
            break;
        case Overlay::Bookmarks:
            if (key == RoutedKey::Delete &&
                shell->overlay_row < static_cast<int>(shell->bookmarks.size())) {
                const auto bookmark = shell->bookmarks[static_cast<size_t>(shell->overlay_row)];
                std::string err;
                if (shell->client.delete_bookmark(bookmark.library_item_id, bookmark.time, &err)) {
                    open_bookmarks(shell);
                    shell->status = err.empty() ? "Bookmark deleted" : err;
                }
                return true;
            }
            break;
        default:
            break;
    }
    return false;
}

// The sleep timer moves through its stops and wraps around.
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
    shell->player.set_sleep_timer(shell->sleep_minutes);
    shell->status = shell->sleep_minutes ? "Sleep timer set" : "Sleep timer off";
}

// The sort order moves through the keys Absorb offers and wraps around.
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

// The playback speed moves through Absorb's speeds and wraps around.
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

// The number of rows the current tab lists.
int list_rows(const Shell& shell) {
    if (shell.tab == Tab::Home) return flat_count(shell);
    if (shell.tab == Tab::Library) return static_cast<int>(shell.books.size());
    return 0;
}

// Runs one action. The action bar and the letter shortcuts both come here, so
// a button and its shortcut always do the same thing.
bool run_action(Shell* shell, Action action) {
    if (!shell) return false;
    switch (action) {
        case Action::Play:
            if (shell->tab == Tab::Player) {
                if (shell->player.is_playing()) shell->player.pause();
                else shell->player.start();
            } else if (shell->tab == Tab::Home) {
                // On the home screen the button plays the book under the
                // cursor, which is the one the reader highlighted.
                if (auto* book = flat_book(*shell, shell->row)) {
                    shell->current = *book;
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
                shell->status = "Queued";
            }
            return true;
        case Action::OpenQueue:
            open_queue(shell);
            return true;
        case Action::Author:
            if (shell->current.author.empty()) shell->status = "No author";
            else open_authors(shell);
            return true;
        case Action::Series:
            if (shell->current.series.empty()) shell->status = "No series";
            else open_series(shell);
            return true;
        case Action::Collections:
            open_collections(shell);
            return true;
        case Action::Bookmarks:
            open_bookmarks(shell);
            return true;
        case Action::Notes:
            open_notes(shell);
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
            shell->chapters_open = true;
            shell->chapter_row = 0;
            return true;
        case Action::NextChapter:
        case Action::PrevChapter: {
            // The track keys move between the chapters of the current book.
            const auto& chapters = shell->current.chapters;
            if (chapters.empty()) {
                shell->status = "No chapters";
                return true;
            }
            const double position = shell->player.position();
            int index = 0;
            for (size_t i = 0; i < chapters.size(); ++i) {
                if (chapters[i].start <= position + 1.0) index = static_cast<int>(i);
            }
            if (action == Action::NextChapter) {
                index += 1;
            } else {
                index -= 1;
            }
            if (index < 0 || index >= static_cast<int>(chapters.size())) {
                shell->status = "No chapter that way";
                return true;
            }
            shell->player.seek(chapters[static_cast<size_t>(index)].start);
            shell->status = chapters[static_cast<size_t>(index)].title.empty()
                                ? "Next chapter"
                                : chapters[static_cast<size_t>(index)].title;
            return true;
        }
        case Action::SleepTimer:
            cycle_sleep_timer(shell);
            return true;
        case Action::Speed:
            cycle_speed(shell);
            return true;
        case Action::SkipBack:
            shell->player.seek(std::max(0.0, shell->player.position() - shell->settings.skip_back));
            return true;
        case Action::SkipForward:
            shell->player.seek(shell->player.position() + shell->settings.skip_forward);
            return true;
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
    // The search field takes every character while it has the focus.
    if (shell->search_focus && shell->tab == Tab::Library) {
        if (key == RoutedKey::Back) {
            if (!shell->search.empty()) shell->search.pop_back();
            else shell->search_focus = false;
        } else if (key == RoutedKey::Enter) {
            shell->search_focus = false;
            std::string err;
            shell->client.search_books(shell->settings.library_id, shell->search, &shell->books, &err);
            shell->row = 0;
            shell->status = std::to_string(shell->books.size()) + " matches";
        } else if (key == RoutedKey::Char && ch) {
            shell->search.push_back(ch);
        } else if (key == RoutedKey::Tab) {
            shell->search_focus = false;
        }
        draw(shell);
        return;
    }

    // The chapter list is a pushed screen of its own.
    if (shell->chapters_open) {
        if (key == RoutedKey::Up) --shell->chapter_row;
        else if (key == RoutedKey::Down) ++shell->chapter_row;
        else if (key == RoutedKey::Back) shell->chapters_open = false;
        else if (key == RoutedKey::Enter && !shell->current.chapters.empty()) {
            if (shell->chapter_row < 0) shell->chapter_row = 0;
            if (shell->chapter_row >= static_cast<int>(shell->current.chapters.size()))
                shell->chapter_row = static_cast<int>(shell->current.chapters.size()) - 1;
            shell->player.seek(shell->current.chapters[static_cast<size_t>(shell->chapter_row)].start);
            shell->chapters_open = false;
            shell->status = "Seek chapter";
        }
        if (shell->chapter_row < 0) shell->chapter_row = 0;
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
            if (shell->tab == Tab::Library) {
                shell->search_focus = true;
            } else {
                shell->tab_index = (shell->tab_index + 1) % 5;
                switch_tab(shell, static_cast<Tab>(shell->tab_index));
            }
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
                // The detail screen has no tabs to move to, so left and right
                // walk the action bar.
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
                move_action(shell, 1);
            } else {
                shell->tab_index = (shell->tab_index + 1) % 5;
                switch_tab(shell, static_cast<Tab>(shell->tab_index));
            }
            break;
        case RoutedKey::Up:
            if (shell->bar_focus) {
                // Up leaves the action bar and returns to the list.
                shell->bar_focus = false;
            } else if (shell->tab == Tab::Player) {
                shell->chapters_open = true;
            } else if (shell->tab == Tab::Settings) {
                --shell->settings_row;
            } else {
                --shell->row;
            }
            break;
        case RoutedKey::Down:
            if (shell->bar_focus) {
                // The bar is the last thing on the screen; down does nothing.
            } else if (shell->tab == Tab::Player) {
                cycle_sleep_timer(shell);
            } else if (shell->tab == Tab::Settings) {
                ++shell->settings_row;
            } else if (!shell->action_bar.empty() && shell->row + 1 >= list_rows(*shell)) {
                // Down past the last row moves the focus onto the action bar.
                shell->bar_focus = true;
            } else {
                ++shell->row;
            }
            break;
        case RoutedKey::Enter:
            activate(shell);
            break;
        case RoutedKey::Back:
            if (shell->tab == Tab::Detail || shell->tab == Tab::Player) {
                switch_tab(shell, static_cast<Tab>(shell->tab_index));
            }
            break;
        case RoutedKey::Space:
            if (shell->player.is_playing()) {
                shell->player.pause();
            } else if (!shell->current.id.empty()) {
                if (shell->tab != Tab::Player) play_current(shell);
                else shell->player.start();
            }
            break;
        default:
            // The letter keys are the fast path for the action bar.
            if (ch == 'q') {
                run_action(shell, Action::Queue);
            } else if (ch == 'd' && shell->tab == Tab::Detail) {
                run_action(shell, Action::Download);
            } else if (ch == 'a' && shell->tab == Tab::Detail) {
                run_action(shell, Action::Author);
            } else if (ch == 's' && shell->tab == Tab::Detail) {
                run_action(shell, Action::Series);
            } else if (ch == 'b' && shell->tab == Tab::Library) {
                run_action(shell, Action::Bookmarks);
            } else if (ch == 'n' && shell->tab == Tab::Library) {
                run_action(shell, Action::Notes);
            } else if (ch == 'w' && shell->tab == Tab::Library) {
                open_queue(shell);
            } else if (ch == 'o' && shell->tab == Tab::Library) {
                run_action(shell, Action::Collections);
            } else if (ch == 'l' && shell->tab == Tab::Library) {
                run_action(shell, Action::Downloads);
            }
            break;
    }
    if (shell->settings_row < 0) shell->settings_row = 0;
    if (shell->settings_row > 28) shell->settings_row = 28;
    clamp_row(shell);
    if (shell->tab == Tab::Player) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%s  %d:%02d", shell->player.is_playing() ? "Playing" : "Paused",
                      static_cast<int>(shell->player.position()) / 60,
                      static_cast<int>(shell->player.position()) % 60);
        shell->status = buf;
    }
    draw(shell);
}

bool on_lvgl_key(uint32_t key, const char*, bool long_pressed, void*) {
    if (!g) return false;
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
        case LV_KEY_DEL: routed = RoutedKey::Delete; break;
        case LV_KEY_NEXT: routed = RoutedKey::Tab; break;
        case ::platform::kKeyNextTrack: routed = RoutedKey::NextTrack; break;
        case ::platform::kKeyPrevTrack: routed = RoutedKey::PrevTrack; break;
        case ' ': routed = RoutedKey::Space; break;
        default:
            if (key >= 32 && key < 127) {
                ch = static_cast<char>(key);
                routed = route_key(az::platform::Action::Char, ch, g->search_focus);
            }
            break;
    }
    if (routed == RoutedKey::None) return false;
    on_routed(g, routed, ch);
    return true;
}

void tick(lv_timer_t*) {
    if (!g) return;

    // The settings screen asks the shell to act on three things.
    if (g->reload_requested) {
        g->reload_requested = false;
        load_library(g, true);
        apply_filter(g);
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

    // The download list and the player both change on their own.
    if (g->overlay == Overlay::Downloads) {
        open_downloads(g);
        draw(g);
    } else if (g->tab == Tab::Player && g->player.is_playing()) {
        draw(g);
    }
}

}  // namespace

int start_absorb_shell() {
    static Shell shell;
    g = &shell;
    SettingsStore store;
    store.load(&g->settings, nullptr);
    if (g->settings.token.empty()) {
        g->status = "No API token - set ABS_TOKEN";
    } else {
        // The download manager needs the stream URL and the token.
        g->downloader = std::make_unique<az::data::DownloadManager>(g->settings.stream,
                                                                   g->settings.token);
        load_library(g);
        apply_filter(g);
    }
    g->player.set_speed(g->settings.speed);
    // Where the sound goes, chosen in the settings file.
    g->player.set_audio_device(g->settings.audio_device);
    ::platform::set_global_key_listener(on_lvgl_key, nullptr);
    ::platform::set_nav_shortcut_mode(false);
    ensure_fs();
    refresh_action_bar(g);
    draw(g);
    if (std::getenv("AZ_SCREENSHOT")) {
        // AZ_SCREENSHOT_VIEW picks the screen the capture shows, so the store
        // screenshots can be taken without a person driving the keypad.
        const char* view = std::getenv("AZ_SCREENSHOT_VIEW");
        const std::string which = view ? view : "home";
        if (which == "library") {
            g->tab_index = 1;
            switch_tab(g, Tab::Library);
        } else if (which == "player") {
            if (!g->books.empty()) {
                g->current = g->books.front();
                fill_chapters(&g->current, *g);
                g->player.set_speed(g->settings.speed);
                g->tab_index = 2;
                switch_tab(g, Tab::Player);
            }
        } else if (which == "settings") {
            g->tab_index = 4;
            switch_tab(g, Tab::Settings);
        } else if (which == "detail") {
            if (!g->books.empty()) {
                g->current = g->books.front();
                fill_chapters(&g->current, *g);
                switch_tab(g, Tab::Detail);
            }
        } else if (which == "stats") {
            g->tab_index = 3;
            switch_tab(g, Tab::Stats);
        }
        draw(g);
        lv_refr_now(nullptr);
        const auto shot = ::platform::screenshot::capture_active_screen();
        if (!shot.path.empty()) std::fprintf(stderr, "screenshot %s\n", shot.path.c_str());
        // The capture is the whole point of this run, so the app leaves.
        std::exit(0);
    }
    lv_timer_create(tick, 1000, nullptr);
    return 0;
}

}  // namespace az::app
