// The ShelfCast shell.
//
// 320x170 Material 3 Expressive shell matching our Material 3 architecture:
// top tab strip + device telemetry, Home hero + shelves, Library 3-col Cover
// Grid / List with inline sub-tabs & filters, Book Detail with scrollable
// description, ShelfCast Player with dual progress bars & live partial redraws,
// Stats with 7-day bar chart & streak, and 29-group Settings.

#include "shelfcast_shell.h"

#include "action_bar.h"
#include "app_persistence.h"
#include "audio_dsp.h"
#include "key_router.h"
#include "logger.h"
#include "screens.h"
#include "settings_store.h"
#include "shell_state.h"
#include "ui_const.h"

#include "abs_client.h"
#include "cover_cache.h"
#include "device_status.h"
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
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <memory>
#include <thread>

namespace sc::app {
namespace {

std::function<void()> g_on_quit;
::platform::DeviceStatus g_dev_status{};
uint64_t g_last_telemetry_ms = 0;

void draw(Shell* shell);
bool run_action(Shell* shell, Action action);
void switch_tab(Shell* shell, Tab tab);
void refresh_action_bar(Shell* shell);
void apply_filter(Shell* shell);
std::vector<const sc::data::Book*> visible_books(const Shell& shell);
void compute_earned_badges(Shell* shell);

uint64_t monotonic_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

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

std::string length_text(const sc::data::Book& book) {
    const int minutes = static_cast<int>(book.duration / 60.0);
    if (minutes <= 0) return "";
    if (minutes < 60) return std::to_string(minutes) + "m";
    const int hours = minutes / 60;
    const int rest = minutes % 60;
    return std::to_string(hours) + "h" + (rest ? std::to_string(rest) + "m" : "");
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
        shell->player.set_sleep_end_action(sc::audio::SleepEndAction::FinishChapter);
    } else if (shell->settings.sleep_end_action == "stop") {
        shell->player.set_sleep_end_action(sc::audio::SleepEndAction::Stop);
    } else {
        shell->player.set_sleep_end_action(sc::audio::SleepEndAction::Pause);
    }
}

void apply_audio_dsp_settings(Shell* shell) {
    if (!shell) return;
    shell->player.set_eq_preset(sc::audio::parse_eq_preset(shell->settings.eq_preset));
    shell->player.set_volume_boost_db(shell->settings.volume_boost_db);
}

int current_chapter_index(const Shell& shell) {
    if (shell.current.chapters.empty()) return 0;
    const double pos = shell.player.position() > 0.0 || shell.player.is_playing()
                           ? shell.player.position()
                           : shell.current.progress_seconds;
    int idx = 0;
    for (size_t i = 0; i < shell.current.chapters.size(); ++i) {
        if (shell.current.chapters[i].start <= pos + 1.0) idx = static_cast<int>(i);
    }
    return idx;
}

const sc::data::Chapter* current_chapter_ptr(const Shell& shell) {
    if (shell.current.chapters.empty()) return nullptr;
    return &shell.current.chapters[static_cast<size_t>(current_chapter_index(shell))];
}

std::string current_chapter_title(const Shell& shell) {
    const auto* ch = current_chapter_ptr(shell);
    return ch ? ch->title : "";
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

void merge_book_details(sc::data::Book* target, const sc::data::Book& full) {
    if (!target) return;
    if (!full.chapters.empty()) target->chapters = full.chapters;
    if (target->chapter_count == 0) target->chapter_count = full.chapter_count;
    if (!full.author_id.empty()) target->author_id = full.author_id;
    if (!full.series_id.empty()) target->series_id = full.series_id;
    if (!full.series_sequence.empty()) target->series_sequence = full.series_sequence;
    if (!full.description.empty()) target->description = full.description;
    if (!full.narrator.empty()) target->narrator = full.narrator;
    if (!full.publisher.empty()) target->publisher = full.publisher;
    if (full.year > 0) target->year = full.year;
    if (full.duration > 0) target->duration = full.duration;
    if (full.progress_seconds > 0 && target->progress_seconds == 0) {
        target->progress_seconds = full.progress_seconds;
        target->progress = full.progress;
        target->finished = full.finished;
    }
}

// Synchronous detail fetch used when starting playback or capturing screenshots.
void ensure_book_details_sync(sc::data::Book* book, Shell* shell) {
    if (!book || !shell || book->id.empty() || shell->settings.token.empty() ||
        shell->offline_active) {
        return;
    }
    if (book->chapters.empty() || book->author_id.empty() || book->description.empty()) {
        sc::data::Book full;
        std::string err;
        if (shell->client.get_book(book->id, &full, &err)) {
            merge_book_details(book, full);
        }
    }
    if (book->chapters.empty()) {
        sc::data::Http http;
        const auto res = http.get(shell->settings.stream + "/items/" + book->id + "/meta?token=" +
                                  sc::data::Http::url_encode(shell->settings.token));
        sc::data::JsonValue v;
        std::string err;
        if (res.status == 200 && sc::data::json_parse(res.body, &v, &err)) {
            if (const auto* chapters = v.member("chapters"); chapters && chapters->is_array()) {
                for (size_t i = 0; i < chapters->size(); ++i) {
                    sc::data::Chapter ch;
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

void fetch_book_details_async(Shell* shell, const std::string& item_id) {
    if (!shell || item_id.empty() || shell->settings.token.empty() || shell->offline_active) return;
    sc::data::AbsClient client_copy = shell->client;
    const std::string stream_url = shell->settings.stream;
    const std::string token = shell->settings.token;
    const uint64_t gen = shell->load_generation;

    shell->async_worker.post([shell, client_copy, item_id, stream_url, token, gen]() mutable {
        sc::data::Book full;
        std::string err;
        bool ok = client_copy.get_book(item_id, &full, &err);
        if (full.chapters.empty()) {
            sc::data::Http http;
            const auto res =
                http.get(stream_url + "/items/" + item_id + "/meta?token=" +
                         sc::data::Http::url_encode(token));
            sc::data::JsonValue v;
            std::string perr;
            if (res.status == 200 && sc::data::json_parse(res.body, &v, &perr)) {
                if (const auto* chapters = v.member("chapters"); chapters && chapters->is_array()) {
                    for (size_t i = 0; i < chapters->size(); ++i) {
                        sc::data::Chapter ch;
                        if (const auto* s = chapters->at(i).member("start")) ch.start = s->as_double();
                        if (const auto* e = chapters->at(i).member("end")) ch.end = e->as_double();
                        if (const auto* t = chapters->at(i).member("title")) ch.title = t->as_string();
                        full.chapters.push_back(std::move(ch));
                    }
                    if (full.chapter_count == 0) {
                        full.chapter_count = static_cast<int>(full.chapters.size());
                    }
                    ok = true;
                }
            }
        }
        if (!ok) return;
        shell->async_worker.post_ui([shell, gen, item_id, full]() {
            if (gen != shell->load_generation) return;
            if (shell->current.id == item_id) {
                merge_book_details(&shell->current, full);
            }
            for (auto& b : shell->all_books) {
                if (b.id == item_id) merge_book_details(&b, full);
            }
            for (auto& b : shell->books) {
                if (b.id == item_id) merge_book_details(&b, full);
            }
            if (shell->tab == Tab::Detail || shell->tab == Tab::Player) {
                shell->redraw_requested = true;
            }
        });
    });
}

void merge_progress_into(std::vector<sc::data::Book>& list,
                         const std::vector<sc::data::Book>& progress) {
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

void mark_downloaded_flags(Shell* shell) {
    if (!shell || !shell->downloader) return;
    auto mark = [&](std::vector<sc::data::Book>& list) {
        for (auto& b : list) {
            b.downloaded = shell->downloader->is_downloaded(b.id);
        }
    };
    mark(shell->all_books);
    mark(shell->books);
    for (auto& s : shell->shelves) mark(s.books);
    if (!shell->current.id.empty()) {
        shell->current.downloaded = shell->downloader->is_downloaded(shell->current.id);
    }
}

void update_book_progress_everywhere(Shell* shell, const std::string& item_id, double seconds,
                                     double duration, bool finished) {
    if (!shell || item_id.empty()) return;
    const float pct = duration > 0 ? static_cast<float>(seconds / duration) : 0.0f;
    auto patch = [&](sc::data::Book& b) {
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
    sc::data::AchievementInputs inputs;
    inputs.books_finished = 0;
    inputs.books_added = static_cast<int>(shell->all_books.size());
    inputs.hours_listened = shell->stats_total / 3600.0;
    inputs.active_days = shell->listening_summary.active_days;
    inputs.current_streak = shell->listening_summary.current_streak;
    inputs.longest_streak = shell->listening_summary.longest_streak;
    inputs.notes = static_cast<int>(shell->notes.size());
    for (const auto& book : shell->all_books) {
        if (book.finished) ++inputs.books_finished;
        if (book.duration >= 10 * 3600.0) ++inputs.long_books;
        for (const auto& genre : book.genres) inputs.genres.push_back(genre);
        if (!book.language.empty()) inputs.languages.push_back(book.language);
    }
    shell->achievements = sc::data::compute_achievements(inputs);
    shell->achievements_earned = sc::data::achievements_earned(shell->achievements);
}

void apply_filter(Shell* shell) {
    sc::data::FilterState filter;
    filter.show_finished = shell->settings.show_finished;
    filter.sort_key = shell->settings.sort_key;
    filter.sort_descending = shell->settings.sort_descending;
    if (shell->lib_filter == LibFilter::Active) {
        filter.in_progress_only = true;
        filter.show_finished = false;
    } else if (shell->lib_filter == LibFilter::Finished) {
        filter.finished_only = true;
        filter.show_finished = true;
    }
    std::vector<sc::data::Book> source = shell->all_books;
    if (shell->lib_filter == LibFilter::Offline) {
        source.erase(std::remove_if(source.begin(), source.end(),
                                    [&](const sc::data::Book& b) {
                                        return !b.downloaded &&
                                               (!shell->downloader ||
                                                !shell->downloader->is_downloaded(b.id));
                                    }),
                     source.end());
    }
    shell->books = sc::data::apply_filter(source, filter);

    if (!shell->search.empty()) {
        std::string needle = shell->search;
        for (char& c : needle) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        auto contains_ci = [&](const std::string& hay) {
            std::string lo = hay;
            for (char& c : lo) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return lo.find(needle) != std::string::npos;
        };
        shell->books.erase(std::remove_if(shell->books.begin(), shell->books.end(),
                                          [&](const sc::data::Book& b) {
                                              return !contains_ci(b.title) &&
                                                     !contains_ci(b.author) &&
                                                     !contains_ci(b.series);
                                          }),
                           shell->books.end());
    }
}

void apply_offline_fallback(Shell* shell, bool reload, const std::string& reason) {
    shell->offline_active = true;
    shell->all_books = sc::data::load_offline_books();
    shell->shelves.clear();
    if (!shell->all_books.empty()) {
        sc::data::Shelf shelf;
        shelf.kind = sc::data::ShelfKind::Downloaded;
        shelf.id = "downloaded-books";
        shelf.title = "Offline Downloads";
        shelf.books = shell->all_books;
        shell->shelves.push_back(std::move(shelf));
    }
    apply_filter(shell);
    sc::data::NoteStore{}.load(&shell->notes, nullptr);
    compute_earned_badges(shell);
    if ((shell->current.id.empty() || reload) && !shell->all_books.empty()) {
        shell->current = shell->all_books.front();
    }
    shell->loaded = true;
    shell->loading = false;
    shell->status = shell->all_books.empty()
                        ? (reason.empty() ? "Offline (no downloads)" : reason)
                        : ("Offline: " + std::to_string(shell->all_books.size()) + " books");
}

struct LibraryLoadResult {
    bool ok = false;
    bool offline = false;
    std::string error;
    std::string library_id;
    std::vector<sc::data::Library> libraries;
    std::vector<sc::data::Shelf> shelves;
    std::vector<sc::data::Book> all_books;
    std::vector<sc::data::ListeningSession> sessions;
    double stats_total = 0.0;
    sc::data::YearStats year_stats;
    std::vector<sc::data::Note> notes;
};

LibraryLoadResult perform_library_load(Settings settings) {
    LibraryLoadResult res;
    res.library_id = settings.library_id;
    sc::data::NoteStore{}.load(&res.notes, nullptr);

    if (settings.offline_mode || settings.token.empty() || settings.server.empty()) {
        res.offline = true;
        res.error = settings.offline_mode ? "Offline mode" : "No API token";
        res.all_books = sc::data::load_offline_books();
        if (!res.all_books.empty()) {
            sc::data::Shelf shelf;
            shelf.kind = sc::data::ShelfKind::Downloaded;
            shelf.id = "downloaded-books";
            shelf.title = "Offline Downloads";
            shelf.books = res.all_books;
            res.shelves.push_back(std::move(shelf));
        }
        res.ok = true;
        return res;
    }

    sc::data::AbsClient client;
    if (!client.set_server(settings.server, settings.token)) {
        res.offline = true;
        res.error = "Invalid server/token";
        res.all_books = sc::data::load_offline_books();
        res.ok = true;
        return res;
    }
    client.set_stream_base(settings.stream);

    if (!client.ping(&res.error)) {
        res.offline = true;
        res.all_books = sc::data::load_offline_books();
        if (!res.all_books.empty()) {
            sc::data::Shelf shelf;
            shelf.kind = sc::data::ShelfKind::Downloaded;
            shelf.id = "downloaded-books";
            shelf.title = "Offline Downloads";
            shelf.books = res.all_books;
            res.shelves.push_back(std::move(shelf));
        }
        res.ok = true;
        return res;
    }

    if (!client.list_libraries(&res.libraries, &res.error) || res.libraries.empty()) {
        if (res.error.empty()) res.error = "No libraries";
        return res;
    }
    if (res.library_id.empty()) {
        for (const auto& lib : res.libraries) {
            if (lib.media_type != "podcast") {
                res.library_id = lib.id;
                break;
            }
        }
        if (res.library_id.empty()) res.library_id = res.libraries[0].id;
    }

    client.list_shelves(res.library_id, &res.shelves, &res.error);
    client.list_books(res.library_id, &res.all_books, &res.error);

    std::vector<sc::data::Book> progress;
    if (client.get_progress(&progress, &res.error)) {
        merge_progress_into(res.all_books, progress);
        for (auto& shelf : res.shelves) {
            merge_progress_into(shelf.books, progress);
        }
    }

    client.year_stats(current_year(), &res.sessions, &res.stats_total, nullptr, &res.year_stats);
    res.ok = true;
    return res;
}

void apply_library_load_result(Shell* shell, LibraryLoadResult&& res, bool reload) {
    shell->loading = false;
    shell->offline_active = res.offline;
    shell->notes = std::move(res.notes);
    if (!res.ok) {
        apply_offline_fallback(shell, reload, res.error);
        return;
    }
    if (!res.libraries.empty()) shell->libraries = std::move(res.libraries);
    if (!res.library_id.empty()) shell->settings.library_id = res.library_id;
    shell->shelves = std::move(res.shelves);
    shell->all_books = std::move(res.all_books);
    shell->listening_sessions = std::move(res.sessions);
    shell->listening_summary = sc::data::compute_listening_summary(shell->listening_sessions);
    shell->stats_total = res.stats_total;
    shell->year_stats = res.year_stats;

    mark_downloaded_flags(shell);
    apply_filter(shell);
    compute_earned_badges(shell);

    if (shell->current.id.empty() || reload) {
        if (!shell->shelves.empty() && !shell->shelves.front().books.empty()) {
            shell->current = shell->shelves.front().books.front();
        } else if (!shell->books.empty()) {
            shell->current = shell->books.front();
        }
    } else {
        // Keep current book's progress fresh across reloads.
        for (const auto& b : shell->all_books) {
            if (b.id == shell->current.id) {
                shell->current.progress = b.progress;
                shell->current.progress_seconds = b.progress_seconds;
                shell->current.finished = b.finished;
                shell->current.downloaded = b.downloaded;
                break;
            }
        }
    }
    shell->loaded = true;
    if (shell->offline_active) {
        shell->status = shell->all_books.empty()
                            ? (res.error.empty() ? "Offline mode" : res.error)
                            : ("Offline: " + std::to_string(shell->all_books.size()) + " books");
    } else {
        shell->status = std::to_string(shell->books.size()) + " books";
    }
}

void load_library_sync(Shell* shell, bool reload = false) {
    shell->client.set_server(shell->settings.server, shell->settings.token);
    shell->client.set_stream_base(shell->settings.stream);
    auto res = perform_library_load(shell->settings);
    apply_library_load_result(shell, std::move(res), reload);
}

void load_library_async(Shell* shell, bool reload = false) {
    if (!shell) return;
    shell->loading = true;
    shell->status = shell->settings.offline_mode ? "Loading offline books..." : "Syncing library...";
    shell->client.set_server(shell->settings.server, shell->settings.token);
    shell->client.set_stream_base(shell->settings.stream);

    const uint64_t gen = ++shell->load_generation;
    const Settings settings_copy = shell->settings;
    shell->async_worker.post([shell, settings_copy, gen, reload]() {
        auto res = perform_library_load(settings_copy);
        shell->async_worker.post_ui([shell, gen, reload, r = std::move(res)]() mutable {
            if (gen != shell->load_generation) return;
            apply_library_load_result(shell, std::move(r), reload);
            shell->redraw_requested = true;
        });
    });
}

void start_download(Shell* shell) {
    if (!shell->downloader || shell->current.id.empty()) {
        shell->status = "No downloader";
        return;
    }
    ensure_book_details_sync(&shell->current, shell);
    sc::data::save_offline_book_meta(shell->current);
    shell->downloader->start(shell->current.id, shell->current.title, shell->current.author);
    shell->status = "Downloading " + shell->current.title;
}

double effective_speed_for(const Shell& shell, const std::string& item_id) {
    if (shell.settings.per_book_speed && !item_id.empty()) {
        if (const auto it = shell.book_speeds.find(item_id); it != shell.book_speeds.end()) {
            return it->second;
        }
    }
    return shell.settings.speed;
}

void play_current(Shell* shell) {
    if (shell->current.id.empty()) return;
    ensure_book_details_sync(&shell->current, shell);
    const double spd = effective_speed_for(*shell, shell->current.id);
    shell->player.set_speed(spd);
    shell->player.set_audio_device(shell->settings.audio_device);
    apply_audio_dsp_settings(shell);
    apply_sleep_end_action(shell);

    double start_at = 0.0;
    if (!shell->current.finished && shell->current.progress_seconds > 0.0) {
        start_at = std::max(0.0, shell->current.progress_seconds - shell->settings.rewind_seconds);
    }

    if (shell->settings.auto_download && !shell->offline_active && shell->downloader &&
        !shell->downloader->is_downloaded(shell->current.id) &&
        (!shell->settings.auto_download_wifi_only || wifi_connected())) {
        sc::data::save_offline_book_meta(shell->current);
        shell->downloader->start(shell->current.id, shell->current.title, shell->current.author);
    }

    if (shell->downloader && shell->downloader->is_downloaded(shell->current.id)) {
        shell->player.open_file(shell->downloader->local_path(shell->current.id),
                                shell->current.duration, start_at);
        shell->status = "Playing offline";
    } else if (!shell->offline_active) {
        shell->player.open_stream(
            shell->client.stream_url(shell->current.id, static_cast<int>(start_at)),
            shell->settings.token, shell->current.duration, start_at);
        shell->status = "Playing";
    } else {
        shell->status = "Offline: book not downloaded";
        return;
    }
    shell->pause_timestamp_ms = 0;
    update_current_chapter_end(shell);
    shell->player.start();
    shell->tab_index = 2;
    switch_tab(shell, Tab::Player);
}

void resume_with_smart_rewind(Shell* shell) {
    if (!shell || shell->current.id.empty()) return;
    if (shell->player.duration() <= 0 && !shell->player.is_buffering()) {
        play_current(shell);
        return;
    }
    if (shell->pause_timestamp_ms > 0 && shell->settings.rewind_seconds > 0) {
        const uint64_t paused_ms = monotonic_ms() - shell->pause_timestamp_ms;
        if (paused_ms >= 30000) {
            const double pos = shell->player.position();
            const double rewind = std::min<double>(shell->settings.rewind_seconds,
                                                   static_cast<double>(paused_ms) / 1000.0);
            shell->player.seek(std::max(0.0, pos - rewind));
            update_current_chapter_end(shell);
        }
    }
    shell->pause_timestamp_ms = 0;
    shell->player.start();
}

void pause_playback(Shell* shell) {
    if (!shell) return;
    shell->player.pause();
    shell->pause_timestamp_ms = monotonic_ms();
}

void sync_progress_async(Shell* shell, const sc::data::Book& book, double sec, bool fin) {
    if (!shell || book.id.empty() || shell->offline_active || shell->settings.token.empty()) return;
    sc::data::AbsClient client_copy = shell->client;
    shell->async_worker.post([client_copy, book, sec, fin]() mutable {
        std::string err;
        client_copy.set_progress(book, sec, fin, &err);
    });
}

void flush_pending_progress(Shell* shell) {
    if (!shell || shell->current.id.empty()) return;
    double sec = 0;
    double dur = 0;
    if (shell->player.take_pending_progress(&sec, &dur)) {
        const bool fin = dur > 0.0 && sec + 2.0 >= dur;
        update_book_progress_everywhere(shell, shell->current.id, sec, dur, fin);
        if (shell->downloader && shell->downloader->is_downloaded(shell->current.id)) {
            sc::data::save_offline_book_meta(shell->current);
        }
        sync_progress_async(shell, shell->current, sec, fin);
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

// Finds the next unfinished book in the same series for auto-queue.
const sc::data::Book* find_next_in_series(const Shell& shell, const sc::data::Book& finished_book) {
    if (finished_book.series_id.empty() && finished_book.series.empty()) return nullptr;
    std::vector<const sc::data::Book*> candidates;
    for (const auto& b : shell.all_books) {
        if (b.id == finished_book.id || b.finished) continue;
        const bool same_id = !finished_book.series_id.empty() && b.series_id == finished_book.series_id;
        const bool same_name = !finished_book.series.empty() && b.series == finished_book.series;
        if (same_id || same_name) candidates.push_back(&b);
    }
    if (candidates.empty()) return nullptr;
    std::sort(candidates.begin(), candidates.end(),
              [](const sc::data::Book* a, const sc::data::Book* b) {
                  const double sa = std::atof(a->series_sequence.c_str());
                  const double sb = std::atof(b->series_sequence.c_str());
                  if (sa > 0 && sb > 0 && sa != sb) return sa < sb;
                  return a->title < b->title;
              });
    const double cur_seq = std::atof(finished_book.series_sequence.c_str());
    for (const auto* c : candidates) {
        const double seq = std::atof(c->series_sequence.c_str());
        if (cur_seq > 0 && seq > cur_seq) return c;
    }
    return candidates.front();
}

// --- Screen Drawing ---------------------------------------------------------

void draw_top_bar(Shell* shell, lv_obj_t* scr) {
    fill(scr, 0, 0, kScreenW, kTabH, card_color());
    for (int i = 0; i < 5; ++i) {
        const int tx = 2 + i * 51;
        const bool on = shell->tab_index == i && shell->tab != Tab::Detail;
        auto* tab_obj = round_rect(scr, tx, 2, 49, kTabH - 4, 8,
                                   on ? sel_color() : card_color(),
                                   on ? 1 : 0, accent_color());
        lv_obj_add_flag(tab_obj, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(tab_obj,
                            [](lv_event_t* event) {
                                if (!g) return;
                                const int idx = static_cast<int>(
                                    reinterpret_cast<intptr_t>(lv_event_get_user_data(event)));
                                if (idx < 0 || idx >= 5) return;
                                g->tab_index = idx;
                                switch_tab(g, static_cast<Tab>(idx));
                                draw(g);
                            },
                            LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        auto* lbl = label_sized(tab_obj, 2, 2, 45, 13, kTabName[i],
                                on ? accent_color() : text_secondary(), font_10(), false);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        if (i == 2 && shell->player.is_playing()) {
            round_rect(tab_obj, 40, 5, 5, 5, 3, accent_color());
        }
    }

    // Right-aligned Wi-Fi + Battery telemetry strip.
    const char* wifi_glyph = ::view::ICON_WIFI_HIGH;
    uint32_t wifi_col = text_secondary();
    if (shell->offline_active) {
        wifi_glyph = ::view::ICON_WIFI_NONE;
        wifi_col = error_color();
    } else if (g_dev_status.wifi_present && !g_dev_status.wifi_connected) {
        wifi_glyph = ::view::ICON_WIFI_NONE;
        wifi_col = text_muted();
    } else if (g_dev_status.wifi_strength_percent >= 0 && g_dev_status.wifi_strength_percent < 40) {
        wifi_glyph = ::view::ICON_WIFI_LOW;
    } else if (g_dev_status.wifi_strength_percent >= 0 && g_dev_status.wifi_strength_percent < 75) {
        wifi_glyph = ::view::ICON_WIFI_MEDIUM;
    }
    shell->live_ui.telemetry_wifi = icon_label(scr, 260, 4, wifi_glyph, wifi_col);

    std::string bat_txt = "--";
    if (g_dev_status.battery_present && g_dev_status.battery_percent >= 0) {
        bat_txt = (g_dev_status.battery_charging ? "+" : "") +
                  std::to_string(g_dev_status.battery_percent) + "%";
    } else {
        bat_txt = "AC";
    }
    shell->live_ui.telemetry_bat =
        label_sized(scr, 276, 4, 42, 12, bat_txt.c_str(), text_muted(), font_10(), false);
    lv_obj_set_style_text_align(shell->live_ui.telemetry_bat, LV_TEXT_ALIGN_RIGHT, 0);

    fill(scr, 0, kTabH, kScreenW, 1, border_color());
}

const sc::data::Book* hero_book_for_home(const Shell& shell) {
    if (!shell.current.id.empty()) return &shell.current;
    for (const auto& s : shell.shelves) {
        if (!s.books.empty()) return &s.books.front();
    }
    if (!shell.all_books.empty()) return &shell.all_books.front();
    return nullptr;
}

void draw_home(Shell* shell, lv_obj_t* scr, int y0, int body) {
    if (shell->shelves.empty() && shell->all_books.empty()) {
        round_rect(scr, 6, y0 + 6, kScreenW - 12, 54, 8, card_color(), 1, border_color());
        label_sized(scr, 14, y0 + 16, kScreenW - 28, 16, shell->status.c_str(), text_primary(),
                    font_12(), false);
        label_sized(scr, 14, y0 + 36, kScreenW - 28, 14,
                    "Press 5 for Settings -> Connection to login or set server", text_muted(),
                    font_10(), false);
        return;
    }

    const sc::data::Book* hero = hero_book_for_home(*shell);
    int cur_y = y0;
    if (hero) {
        const bool hero_sel = (shell->row == 0) && !shell->bar_focus;
        const int hero_h = 48;
        auto* card = round_rect(scr, 4, cur_y, kScreenW - 8, hero_h, 8,
                                hero_sel ? sel_color() : tonal_wash_color(hero->id),
                                hero_sel ? 1 : 0, accent_color());
        const std::string art = cover_path(*hero, kCoverGrid);
        draw_cover(card, 5, 5, 38, art, hero_sel, 6);

        label_sized(card, 49, 4, 194, 15, hero->title.c_str(), text_primary(), font_12(), false);
        std::string sub = hero->author;
        if (!hero->series.empty()) sub += "  •  " + hero->series;
        label_sized(card, 49, 20, 194, 12, sub.c_str(), text_secondary(), font_10(), false);

        progress_bar(card, 49, 36, 188, 4, hero->progress, border_color(), accent_color());
        char pct_buf[24];
        if (hero->finished) {
            std::snprintf(pct_buf, sizeof(pct_buf), "Done");
        } else if (hero->progress > 0.01f) {
            std::snprintf(pct_buf, sizeof(pct_buf), "%d%%", static_cast<int>(hero->progress * 100.0f));
        } else {
            std::snprintf(pct_buf, sizeof(pct_buf), "%s", length_text(*hero).c_str());
        }
        auto* pl = label_sized(card, 242, 31, 64, 12, pct_buf, text_muted(), font_10(), false);
        lv_obj_set_style_text_align(pl, LV_TEXT_ALIGN_RIGHT, 0);

        pill(card, 250, 5, 16, shell->player.is_playing() ? "Playing" : "Resume", accent_color(),
             on_accent_color(), font_10(), 6);
        cur_y += hero_h + 3;
    }

    if (shell->shelves.empty()) return;
    if (shell->home_shelf < 0) shell->home_shelf = 0;
    if (shell->home_shelf >= static_cast<int>(shell->shelves.size())) {
        shell->home_shelf = static_cast<int>(shell->shelves.size()) - 1;
    }

    // Shelf switcher pill strip.
    int sx = 4;
    for (int i = 0; i < static_cast<int>(shell->shelves.size()) && sx < kScreenW - 36; ++i) {
        const bool active = (i == shell->home_shelf);
        std::string title = shell->shelves[static_cast<size_t>(i)].title;
        if (title.size() > 14) title = title.substr(0, 13) + ".";
        auto* sp = pill(scr, sx, cur_y, 15, title.c_str(),
                        active ? accent_color() : card_color(),
                        active ? on_accent_color() : text_secondary(), font_10(), 6);
        lv_obj_add_flag(sp, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(sp,
                            [](lv_event_t* event) {
                                if (!g) return;
                                g->home_shelf = static_cast<int>(
                                    reinterpret_cast<intptr_t>(lv_event_get_user_data(event)));
                                g->row = 1;
                                draw(g);
                            },
                            LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        lv_obj_update_layout(sp);
        sx += lv_obj_get_width(sp) + 3;
    }
    cur_y += 18;

    const auto& shelf = shell->shelves[static_cast<size_t>(shell->home_shelf)];
    const int avail_h = (y0 + body) - cur_y;
    if (avail_h < 38 || shelf.books.empty()) return;

    // 3 horizontal cover cards for the active shelf.
    const int book_sel = shell->row - 1;
    const int page_start = (book_sel >= 0) ? (book_sel / 3) * 3 : 0;
    const int card_w = 101;
    const int card_h = std::min(50, avail_h);
    for (int col = 0; col < 3; ++col) {
        const int idx = page_start + col;
        if (idx >= static_cast<int>(shelf.books.size())) break;
        const auto& book = shelf.books[static_cast<size_t>(idx)];
        const bool sel = (idx == book_sel) && !shell->bar_focus;
        const int cx = 4 + col * (card_w + 4);
        auto* card = round_rect(scr, cx, cur_y, card_w, card_h, 7,
                                sel ? sel_color() : card_color(), sel ? 1 : 0, accent_color());
        draw_cover(card, 4, 4, 30, cover_path(book, kCoverGrid), sel, 5);
        label_sized(card, 38, 4, card_w - 42, 13, book.title.c_str(),
                    sel ? text_primary() : text_secondary(), font_10(), false);
        label_sized(card, 38, 17, card_w - 42, 12, book.author.c_str(), text_muted(), font_10(),
                    false);
        const std::string len = length_text(book);
        if (!len.empty()) {
            label_sized(card, 38, 29, card_w - 42, 11, len.c_str(),
                        sel ? accent_color() : text_muted(), font_10(), false);
        }
        progress_bar(card, 4, card_h - 6, card_w - 8, 3, book.progress, border_color(),
                     accent_color());
    }
}

void draw_library(Shell* shell, lv_obj_t* scr, int y0, int body) {
    // Top sub-bar: sub-tabs + filter + sort + Grid/List toggle.
    if (shell->search_focus || !shell->search.empty()) {
        char head[96];
        if (shell->search_focus) {
            std::snprintf(head, sizeof(head), "Search: %s_", shell->search.c_str());
        } else {
            std::snprintf(head, sizeof(head), "\"%s\" (%zu)  [ESC clear]", shell->search.c_str(),
                          shell->books.size());
        }
        round_rect(scr, 4, y0, kScreenW - 8, 16, 8, card_high_color(), 1, accent_color());
        label_sized(scr, 10, y0 + 2, kScreenW - 20, 12, head, accent_color(), font_10(), false);
    } else {
        const char* sub_names[] = {"Books", "Authors", "Series", "Colls"};
        int sx = 4;
        for (int i = 0; i < 4; ++i) {
            const bool active = (static_cast<int>(shell->lib_sub) == i);
            auto* p = pill(scr, sx, y0, 15, sub_names[i],
                           active ? accent_color() : card_color(),
                           active ? on_accent_color() : text_secondary(), font_10(), 5);
            lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(
                p,
                [](lv_event_t* ev) {
                    if (!g) return;
                    const int id = static_cast<int>(
                        reinterpret_cast<intptr_t>(lv_event_get_user_data(ev)));
                    if (id == 1) run_action(g, Action::Author);
                    else if (id == 2) run_action(g, Action::Series);
                    else if (id == 3) run_action(g, Action::Collections);
                    else g->lib_sub = LibSubTab::Books;
                    draw(g);
                },
                LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
            lv_obj_update_layout(p);
            sx += lv_obj_get_width(p) + 2;
        }

        const char* flt_name = "All";
        if (shell->lib_filter == LibFilter::Active) flt_name = "Active";
        else if (shell->lib_filter == LibFilter::Finished) flt_name = "Done";
        else if (shell->lib_filter == LibFilter::Offline) flt_name = "Offline";
        auto* fp = pill(scr, sx + 2, y0, 15, flt_name, card_high_color(), accent_color(),
                        font_10(), 5);
        lv_obj_add_flag(fp, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(fp,
                            [](lv_event_t*) {
                                if (!g) return;
                                run_action(g, Action::CycleFilter);
                                draw(g);
                            },
                            LV_EVENT_CLICKED, nullptr);

        const char* view_name = (shell->settings.library_view == "list") ? "List" : "Grid";
        auto* vp = pill(scr, kScreenW - 38, y0, 15, view_name, card_high_color(), text_primary(),
                        font_10(), 6);
        lv_obj_add_flag(vp, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(vp,
                            [](lv_event_t*) {
                                if (!g) return;
                                run_action(g, Action::ToggleView);
                                draw(g);
                            },
                            LV_EVENT_CLICKED, nullptr);

        char cnt[24];
        if (!shell->books.empty()) {
            std::snprintf(cnt, sizeof(cnt), "%d/%zu", shell->row + 1, shell->books.size());
        } else {
            std::snprintf(cnt, sizeof(cnt), "0");
        }
        auto* cl = label_sized(scr, kScreenW - 86, y0 + 2, 44, 12, cnt, text_muted(), font_10(),
                               false);
        lv_obj_set_style_text_align(cl, LV_TEXT_ALIGN_RIGHT, 0);
    }

    const int content_y = y0 + 18;
    const int content_h = body - 18;
    if (shell->books.empty()) {
        label_sized(scr, 8, content_y + 10, kScreenW - 16, 16, "No books match", text_secondary(),
                    font_12(), false);
        return;
    }

    if (shell->settings.library_view == "list") {
        // List mode: 3 rich rows with 28x28 covers + metadata + progress bar.
        const int row_h = 32;
        const int step = 34;
        const int visible = std::max(1, content_h / step);
        const int start = std::max(0, shell->row - (visible - 1));
        int y = content_y;
        for (int i = start; i < static_cast<int>(shell->books.size()) && y + row_h <= y0 + body;
             ++i) {
            const auto& book = shell->books[static_cast<size_t>(i)];
            const bool sel = (i == shell->row) && !shell->bar_focus;
            auto* card = round_rect(scr, 4, y, kScreenW - 8, row_h, 6,
                                    sel ? sel_color() : card_color(), sel ? 1 : 0, accent_color());
            draw_cover(card, 4, 3, 26, cover_path(book, kCoverGrid), sel, 4);
            label_sized(card, 35, 2, 206, 14, book.title.c_str(),
                        sel ? text_primary() : text_secondary(), font_12(), false);
            std::string sub = book.author;
            if (!book.series.empty()) sub += "  •  " + book.series;
            label_sized(card, 35, 16, 206, 12, sub.c_str(), text_muted(), font_10(), false);

            std::string right = length_text(book);
            if (book.finished) right = "Done " + right;
            else if (book.progress > 0.01f) {
                char pbuf[16];
                std::snprintf(pbuf, sizeof(pbuf), "%d%%", static_cast<int>(book.progress * 100.0f));
                right = std::string(pbuf) + " " + right;
            }
            if (book.downloaded) right = "OFF " + right;
            auto* rl = label_sized(card, 242, 3, 64, 12, right.c_str(),
                                   sel ? accent_color() : text_muted(), font_10(), false);
            lv_obj_set_style_text_align(rl, LV_TEXT_ALIGN_RIGHT, 0);
            progress_bar(card, 246, 20, 60, 4, book.progress, border_color(), accent_color());
            y += step;
        }
        return;
    }

    // Cover Grid default: 3 cards across with full clean metadata.
    const int card_w = 101;
    const int card_h = std::min(100, content_h);
    const int cover_sz = std::clamp(shell->settings.cover_size_px, 34, 42);
    const int page_start = (shell->row / 3) * 3;
    const lv_font_t* meta_font = (shell->settings.text_size_px >= 12) ? font_12() : font_10();

    for (int col = 0; col < 3; ++col) {
        const int idx = page_start + col;
        if (idx >= static_cast<int>(shell->books.size())) break;
        const auto& book = shell->books[static_cast<size_t>(idx)];
        const bool sel = (idx == shell->row) && !shell->bar_focus;
        const int cx = 4 + col * (card_w + 4);

        auto* card = round_rect(scr, cx, content_y, card_w, card_h, 8,
                                sel ? sel_color() : card_color(), sel ? 1 : 0, accent_color());
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(card,
                            [](lv_event_t* ev) {
                                if (!g) return;
                                g->row = static_cast<int>(
                                    reinterpret_cast<intptr_t>(lv_event_get_user_data(ev)));
                                g->bar_focus = false;
                                draw(g);
                            },
                            LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(idx)));

        draw_cover(card, 4, 4, cover_sz, cover_path(book, kCoverGrid), sel, 6);

        // Right of cover: progress pill, duration, offline/series sequence badge.
        const int mx = 4 + cover_sz + 4;
        const int mw = card_w - mx - 3;
        char badge_txt[16];
        uint32_t badge_bg = card_high_color();
        uint32_t badge_fg = text_secondary();
        if (book.finished) {
            std::snprintf(badge_txt, sizeof(badge_txt), "Done");
            badge_bg = accent_color();
            badge_fg = on_accent_color();
        } else if (book.progress > 0.01f) {
            std::snprintf(badge_txt, sizeof(badge_txt), "%d%%",
                          static_cast<int>(book.progress * 100.0f));
            badge_bg = sel ? accent_color() : card_high_color();
            badge_fg = sel ? on_accent_color() : accent_color();
        } else {
            std::snprintf(badge_txt, sizeof(badge_txt), "New");
        }
        pill(card, mx, 4, 13, badge_txt, badge_bg, badge_fg, font_10(), 5);

        const std::string len = length_text(book);
        if (!len.empty()) {
            label_sized(card, mx, 19, mw, 11, len.c_str(), text_secondary(), font_10(), false);
        }

        std::string micro;
        if (book.downloaded) micro = "OFF";
        if (!book.series_sequence.empty()) {
            if (!micro.empty()) micro += " ";
            micro += "#" + book.series_sequence;
        } else if (micro.empty() && book.chapter_count > 0) {
            micro = std::to_string(book.chapter_count) + "ch";
        }
        if (!micro.empty()) {
            label_sized(card, mx, 30, mw, 11, micro.c_str(),
                        book.downloaded ? accent_color() : text_muted(), font_10(), false);
        }

        // Full clean metadata below cover: 2-line Title, Author, Series, Progress bar.
        const int ty = 4 + cover_sz + 2;
        label_sized(card, 4, ty, card_w - 8, 24, book.title.c_str(),
                    sel ? text_primary() : text_secondary(), meta_font, false);
        label_sized(card, 4, ty + 25, card_w - 8, 12,
                    book.author.empty() ? "Unknown Author" : book.author.c_str(),
                    sel ? accent_color() : text_muted(), font_10(), false);
        const std::string line3 = !book.series.empty() ? book.series : book.narrator;
        if (!line3.empty() && ty + 37 + 12 <= card_h - 6) {
            label_sized(card, 4, ty + 37, card_w - 8, 11, line3.c_str(), text_muted(), font_10(),
                        false);
        }
        progress_bar(card, 4, card_h - 6, card_w - 8, 3, book.progress, border_color(),
                     accent_color());
    }
}

void draw_detail(Shell* shell, lv_obj_t* scr, int y0, int body) {
    const int cover = kCoverLarge;
    auto* top_card = round_rect(scr, 4, y0, kScreenW - 8, cover + 8, 8,
                                tonal_wash_color(shell->current.id), 1, border_color());

    const std::string art = cover_path(shell->current, kCoverLarge);
    draw_cover(top_card, 5, 4, cover, art, false, 6);

    const int tx = 5 + cover + 7;
    const int tw = kScreenW - 8 - tx - 5;
    label_sized(top_card, tx, 3, tw, 15, shell->current.title.c_str(), text_primary(), font_12(),
                false);
    label_sized(top_card, tx, 18, tw, 12, shell->current.author.c_str(), accent_color(), font_10(),
                false);

    std::string series_line;
    if (!shell->current.series.empty()) {
        series_line = shell->current.series;
        if (!shell->current.series_sequence.empty()) {
            series_line += " #" + shell->current.series_sequence;
        }
    } else if (!shell->current.narrator.empty()) {
        series_line = "Narrated by " + shell->current.narrator;
    }
    if (!series_line.empty()) {
        label_sized(top_card, tx, 30, tw, 12, series_line.c_str(), text_secondary(), font_10(),
                    false);
    }

    char meta[160];
    if (shell->current.year > 0) {
        std::snprintf(meta, sizeof(meta), "%d • %s • %d ch", shell->current.year,
                      length_text(shell->current).c_str(), shell->current.chapter_count);
    } else {
        std::snprintf(meta, sizeof(meta), "%s • %d ch", length_text(shell->current).c_str(),
                      shell->current.chapter_count);
    }
    label_sized(top_card, tx, 42, tw, 12, meta, text_muted(), font_10(), false);

    // Progress bar + offline/status pill inside header card.
    std::string state_line;
    if (shell->downloader && !shell->current.id.empty()) {
        const auto st = shell->downloader->state_of(shell->current.id);
        if (st == sc::data::DownloadState::Ready) state_line = "Offline";
        else if (st == sc::data::DownloadState::Transferring) state_line = "Saving...";
        else if (st == sc::data::DownloadState::Transcoding) state_line = "Transcode...";
        else if (st == sc::data::DownloadState::Queued) state_line = "Queued";
    }
    if (shell->current.finished) {
        state_line = state_line.empty() ? "Done" : ("Done • " + state_line);
    } else if (shell->current.progress_seconds > 0) {
        const int pct = static_cast<int>(shell->current.progress * 100.0f);
        char pbuf[32];
        std::snprintf(pbuf, sizeof(pbuf), "%d%%", pct);
        state_line = state_line.empty() ? pbuf : (std::string(pbuf) + " • " + state_line);
    }
    progress_bar(top_card, tx, 58, 122, 4, shell->current.progress, border_color(), accent_color());
    if (!state_line.empty()) {
        auto* sl = label_sized(top_card, tx + 126, 54, tw - 126, 12, state_line.c_str(),
                               accent_color(), font_10(), false);
        lv_obj_set_style_text_align(sl, LV_TEXT_ALIGN_RIGHT, 0);
    }

    // Scrollable description box below header card.
    const int desc_y = y0 + cover + 10;
    const int desc_h = (y0 + body) - desc_y;
    if (desc_h >= 18) {
        auto* box = round_rect(scr, 4, desc_y, kScreenW - 8, desc_h, 6, card_color(), 1,
                               border_color());
        const std::string& full_desc = shell->current.description;
        if (full_desc.empty()) {
            label_sized(box, 6, 4, kScreenW - 20, desc_h - 8, "No description available.",
                        text_muted(), font_10(), false);
        } else {
            const size_t max_off = full_desc.size() > 80 ? full_desc.size() - 80 : 0;
            const size_t offset =
                std::min<size_t>(static_cast<size_t>(std::max(0, shell->detail_desc_scroll)) * 45,
                                 max_off);
            const std::string slice = full_desc.substr(offset);
            const int inner_h = std::max(12, ((desc_h - 6) / 13) * 13);
            label_sized(box, 6, 3, kScreenW - 28, inner_h, slice.c_str(), text_secondary(),
                        font_10(), true);
            if (max_off > 0) {
                label_sized(box, kScreenW - 22, 2, 12, 12,
                            offset > 0 ? (offset < max_off ? "^v" : "^") : "v", text_muted(),
                            font_10(), false);
            }
        }
    }
}

struct PlayerClockSnapshot {
    double book_pos = 0.0;
    double book_dur = 0.0;
    float book_frac = 0.0f;
    double ch_elapsed = 0.0;
    double ch_dur = 0.0;
    float ch_frac = 0.0f;
    int ch_idx = 0;
    int ch_total = 0;
    std::string ch_title;
    std::string state_txt;
    std::string sleep_txt;
    std::string err_txt;
};

PlayerClockSnapshot snapshot_player(const Shell& shell) {
    PlayerClockSnapshot s;
    s.book_pos = (shell.player.position() > 0.0 || shell.player.is_playing())
                     ? shell.player.position()
                     : shell.current.progress_seconds;
    s.book_dur =
        shell.current.duration > 0 ? shell.current.duration : shell.player.duration();
    s.book_frac = s.book_dur > 0 ? std::clamp(static_cast<float>(s.book_pos / s.book_dur), 0.0f, 1.0f)
                                 : 0.0f;
    s.ch_total = static_cast<int>(shell.current.chapters.size());
    if (s.ch_total > 0) {
        s.ch_idx = current_chapter_index(shell);
        const auto& ch = shell.current.chapters[static_cast<size_t>(s.ch_idx)];
        s.ch_title = ch.title;
        s.ch_dur = std::max(0.0, ch.end - ch.start);
        s.ch_elapsed = std::clamp(s.book_pos - ch.start, 0.0, s.ch_dur);
        s.ch_frac = s.ch_dur > 0.0
                        ? std::clamp(static_cast<float>(s.ch_elapsed / s.ch_dur), 0.0f, 1.0f)
                        : 0.0f;
    } else {
        s.ch_elapsed = s.book_pos;
        s.ch_dur = s.book_dur;
        s.ch_frac = s.book_frac;
    }
    s.state_txt = shell.player.is_buffering()
                      ? "Buffering"
                      : (shell.player.is_playing() ? "Playing" : "Paused");
    const int sleep_rem = shell.player.sleep_remaining_seconds();
    if (sleep_rem > 0) s.sleep_txt = "Sleep " + format_clock(sleep_rem);
    else if (shell.player.sleep_timer_active()) s.sleep_txt = "End Ch";
    else s.sleep_txt = "Sleep Off";
    s.err_txt = shell.player.last_error();
    return s;
}

void draw_player(Shell* shell, lv_obj_t* scr, int y0, int body) {
    const int card_h = std::min(116, body);
    auto* card = round_rect(scr, 4, y0, kScreenW - 8, card_h, 10,
                            tonal_wash_color(shell->current.id), 1, border_color());

    const int cover = kCoverPlayer;
    const std::string art = cover_path(shell->current, kCoverPlayer);
    draw_cover(card, 6, 6, cover, art, false, 8);

    const auto snap = snapshot_player(*shell);
    const int tx = 6 + cover + 8;
    const int tw = kScreenW - 8 - tx - 6;

    label_sized(card, tx, 4, tw, 15,
                shell->current.title.empty() ? "Nothing playing yet"
                                             : shell->current.title.c_str(),
                text_primary(), font_12(), false);
    label_sized(card, tx, 19, tw, 12, shell->current.author.c_str(), accent_color(), font_10(),
                false);

    std::string ch_line = snap.ch_title.empty() ? "No chapter metadata" : snap.ch_title;
    if (snap.ch_total > 0) {
        ch_line = "Ch " + std::to_string(snap.ch_idx + 1) + "/" + std::to_string(snap.ch_total) +
                  " • " + ch_line;
    }
    shell->live_ui.player_ch_label =
        label_sized(card, tx, 31, tw, 12, ch_line.c_str(), text_secondary(), font_10(), false);

    // Status pills row inside player card.
    const double spd = effective_speed_for(*shell, shell->current.id);
    char spd_buf[16];
    std::snprintf(spd_buf, sizeof(spd_buf), "%.2fx", spd);

    auto* st_pill = pill(card, tx, 44, 14, snap.state_txt.c_str(),
                         shell->player.is_playing() ? accent_color() : card_high_color(),
                         shell->player.is_playing() ? on_accent_color() : text_primary(),
                         font_10(), 5);
    shell->live_ui.player_state_pill = lv_obj_get_child(st_pill, 0);

    lv_obj_update_layout(st_pill);
    int px = tx + lv_obj_get_width(st_pill) + 3;
    auto* sp_pill = pill(card, px, 44, 14, spd_buf, card_high_color(), accent_color(), font_10(), 5);
    lv_obj_update_layout(sp_pill);
    px += lv_obj_get_width(sp_pill) + 3;

    auto* sl_pill = pill(card, px, 44, 14, snap.sleep_txt.c_str(), card_high_color(),
                         shell->player.sleep_timer_active() ? accent_color() : text_muted(),
                         font_10(), 5);
    shell->live_ui.player_sleep_pill = lv_obj_get_child(sl_pill, 0);
    lv_obj_update_layout(sl_pill);
    px += lv_obj_get_width(sl_pill) + 3;

    const char* src_txt = shell->current.downloaded ? "Offline" : "Stream";
    if (px + 42 <= kScreenW - 12) {
        pill(card, px, 44, 14, src_txt, card_high_color(), text_muted(), font_10(), 4);
    }

    // Dual progress bars: Chapter + Book.
    const int bar_w = kScreenW - 24;
    char ch_tbuf[64];
    std::snprintf(ch_tbuf, sizeof(ch_tbuf), "Chapter  %s / %s",
                  format_clock(snap.ch_elapsed).c_str(), format_clock(snap.ch_dur).c_str());
    shell->live_ui.player_ch_time =
        label_sized(card, 8, 61, bar_w, 11, ch_tbuf, text_muted(), font_10(), false);
    shell->live_ui.player_ch_bar_w = bar_w;
    progress_bar(card, 8, 73, bar_w, 4, snap.ch_frac, border_color(),
                 blend_rgb(accent_color(), text_primary(), 30), &shell->live_ui.player_ch_bar_fill);

    const int pct = static_cast<int>(snap.book_frac * 100.0f);
    char bk_tbuf[80];
    std::snprintf(bk_tbuf, sizeof(bk_tbuf), "Book %d%%  %s / %s  (-%s)", pct,
                  format_clock(snap.book_pos).c_str(), format_clock(snap.book_dur).c_str(),
                  format_clock(std::max(0.0, snap.book_dur - snap.book_pos)).c_str());
    shell->live_ui.player_book_time =
        label_sized(card, 8, 80, bar_w, 11, bk_tbuf, text_secondary(), font_10(), false);
    shell->live_ui.player_book_bar_w = bar_w;
    progress_bar(card, 8, 92, bar_w, 5, snap.book_frac, border_color(), accent_color(),
                 &shell->live_ui.player_book_bar_fill);

    const char* hint = !snap.err_txt.empty()
                           ? snap.err_txt.c_str()
                           : "b mark  n note  u quote  ,/. scrub  s speed  Space play";
    shell->live_ui.player_err_label =
        label_sized(card, 8, 100, bar_w, 12, hint,
                    !snap.err_txt.empty() ? error_color() : text_muted(), font_10(), false);
}

void update_player_live_ui(Shell* shell) {
    if (!shell || !shell->live_ui.valid || shell->live_ui.rendered_tab != Tab::Player) return;
    if (shell->overlay != Overlay::None || shell->chapters_open || shell->text_input_open) return;

    const auto snap = snapshot_player(*shell);
    if (shell->live_ui.player_ch_label) {
        std::string ch_line = snap.ch_title.empty() ? "No chapter metadata" : snap.ch_title;
        if (snap.ch_total > 0) {
            ch_line = "Ch " + std::to_string(snap.ch_idx + 1) + "/" +
                      std::to_string(snap.ch_total) + " • " + ch_line;
        }
        lv_label_set_text(shell->live_ui.player_ch_label, ch_line.c_str());
    }
    if (shell->live_ui.player_state_pill) {
        lv_label_set_text(shell->live_ui.player_state_pill, snap.state_txt.c_str());
    }
    if (shell->live_ui.player_sleep_pill) {
        lv_label_set_text(shell->live_ui.player_sleep_pill, snap.sleep_txt.c_str());
    }
    if (shell->live_ui.player_ch_time) {
        char ch_tbuf[64];
        std::snprintf(ch_tbuf, sizeof(ch_tbuf), "Chapter  %s / %s",
                      format_clock(snap.ch_elapsed).c_str(), format_clock(snap.ch_dur).c_str());
        lv_label_set_text(shell->live_ui.player_ch_time, ch_tbuf);
    }
    if (shell->live_ui.player_ch_bar_fill && shell->live_ui.player_ch_bar_w > 0) {
        const int fw = snap.ch_frac <= 0.0f
                           ? 0
                           : std::max(4, static_cast<int>(shell->live_ui.player_ch_bar_w * snap.ch_frac));
        if (fw == 0) {
            lv_obj_add_flag(shell->live_ui.player_ch_bar_fill, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(shell->live_ui.player_ch_bar_fill, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_width(shell->live_ui.player_ch_bar_fill,
                             std::min(shell->live_ui.player_ch_bar_w, fw));
        }
    }
    if (shell->live_ui.player_book_time) {
        const int pct = static_cast<int>(snap.book_frac * 100.0f);
        char bk_tbuf[80];
        std::snprintf(bk_tbuf, sizeof(bk_tbuf), "Book %d%%  %s / %s  (-%s)", pct,
                      format_clock(snap.book_pos).c_str(), format_clock(snap.book_dur).c_str(),
                      format_clock(std::max(0.0, snap.book_dur - snap.book_pos)).c_str());
        lv_label_set_text(shell->live_ui.player_book_time, bk_tbuf);
    }
    if (shell->live_ui.player_book_bar_fill && shell->live_ui.player_book_bar_w > 0) {
        const int fw = snap.book_frac <= 0.0f
                           ? 0
                           : std::max(5, static_cast<int>(shell->live_ui.player_book_bar_w * snap.book_frac));
        if (fw == 0) {
            lv_obj_add_flag(shell->live_ui.player_book_bar_fill, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(shell->live_ui.player_book_bar_fill, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_width(shell->live_ui.player_book_bar_fill,
                             std::min(shell->live_ui.player_book_bar_w, fw));
        }
    }
    if (shell->live_ui.player_err_label) {
        const char* hint = !snap.err_txt.empty()
                               ? snap.err_txt.c_str()
                               : "b mark  n note  u quote  ,/. scrub  s speed  Space play";
        lv_label_set_text(shell->live_ui.player_err_label, hint);
    }
    if (shell->live_ui.status_label) {
        lv_label_set_text(shell->live_ui.status_label, shell->status.c_str());
    }
    if (shell->live_ui.telemetry_bat) {
        std::string bat_txt = "AC";
        if (g_dev_status.battery_present && g_dev_status.battery_percent >= 0) {
            bat_txt = (g_dev_status.battery_charging ? "+" : "") +
                      std::to_string(g_dev_status.battery_percent) + "%";
        }
        lv_label_set_text(shell->live_ui.telemetry_bat, bat_txt.c_str());
    }
}

void draw_stats(Shell* shell, lv_obj_t* scr, int y0, int body) {
    const double hours = (shell->year_stats.total_seconds > 0 ? shell->year_stats.total_seconds
                                                              : shell->stats_total) /
                         3600.0;
    int in_progress = 0;
    int finished = 0;
    for (const auto& b : shell->all_books) {
        if (b.finished) ++finished;
        else if (b.progress_seconds > 0) ++in_progress;
    }

    // Top 3 KPI metric cards.
    const int kpi_w = 101;
    const int kpi_h = 34;
    auto* c1 = round_rect(scr, 4, y0, kpi_w, kpi_h, 7, card_color(), 1, border_color());
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.1f h", hours);
    label_sized(c1, 6, 3, kpi_w - 12, 15, buf, accent_color(), font_12(), false);
    std::snprintf(buf, sizeof(buf), "%d in %d", shell->year_stats.total_sessions, current_year());
    label_sized(c1, 6, 19, kpi_w - 12, 11, buf, text_muted(), font_10(), false);

    auto* c2 = round_rect(scr, 109, y0, kpi_w, kpi_h, 7, card_color(), 1, border_color());
    std::snprintf(buf, sizeof(buf), "%d done", finished);
    label_sized(c2, 6, 3, kpi_w - 12, 15, buf, text_primary(), font_12(), false);
    std::snprintf(buf, sizeof(buf), "%d active / %zu", in_progress, shell->all_books.size());
    label_sized(c2, 6, 19, kpi_w - 12, 11, buf, text_muted(), font_10(), false);

    auto* c3 = round_rect(scr, 214, y0, kpi_w, kpi_h, 7, card_color(), 1, border_color());
    std::snprintf(buf, sizeof(buf), "%d day%s", shell->listening_summary.current_streak,
                  shell->listening_summary.current_streak == 1 ? "" : "s");
    label_sized(c3, 6, 3, kpi_w - 12, 15, buf, accent_color(), font_12(), false);
    std::snprintf(buf, sizeof(buf), "Best %dd", shell->listening_summary.longest_streak);
    label_sized(c3, 6, 19, kpi_w - 12, 11, buf, text_muted(), font_10(), false);

    const int bot_y = y0 + 38;
    const int bot_h = std::max(60, body - 38);

    // Bottom left: 7-day listening bar chart.
    if (shell->settings.show_listening_chart) {
        auto* chart = round_rect(scr, 4, bot_y, 162, bot_h, 8, card_color(), 1, border_color());
        label_sized(chart, 7, 4, 88, 12, "Last 7 Days", text_primary(), font_10(), false);
        if (shell->settings.show_weekly_summary) {
            std::snprintf(buf, sizeof(buf), "%.1fh", shell->listening_summary.week_seconds / 3600.0);
            auto* wl = label_sized(chart, 96, 4, 58, 12, buf, accent_color(), font_10(), false);
            lv_obj_set_style_text_align(wl, LV_TEXT_ALIGN_RIGHT, 0);
        }

        double max_sec = 60.0;
        for (const auto& d : shell->listening_summary.last_7_days) {
            if (d.seconds > max_sec) max_sec = d.seconds;
        }
        const int max_bar_h = std::max(24, bot_h - 34);
        const int bar_base_y = 18 + max_bar_h;
        for (int i = 0; i < 7; ++i) {
            const auto& d = shell->listening_summary.last_7_days[static_cast<size_t>(i)];
            const int bx = 10 + i * 21;
            const int bh = d.seconds > 0.0
                               ? std::max(4, static_cast<int>((d.seconds / max_sec) * max_bar_h))
                               : 2;
            const uint32_t col = (i == 6) ? accent_color()
                                          : (d.seconds > 0.0 ? blend_rgb(card_high_color(), accent_color(), 55)
                                                             : border_color());
            round_rect(chart, bx, bar_base_y - bh, 13, bh, 3, col);
            auto* dl = label_sized(chart, bx, bar_base_y + 2, 13, 11, d.label.c_str(),
                                   (i == 6) ? accent_color() : text_muted(), font_10(), false);
            lv_obj_set_style_text_align(dl, LV_TEXT_ALIGN_CENTER, 0);
        }
    }

    // Bottom right: Daily goal + Top Author / Genre / Badges.
    const int rx = shell->settings.show_listening_chart ? 170 : 4;
    const int rw = shell->settings.show_listening_chart ? 146 : 312;
    auto* goal_card = round_rect(scr, rx, bot_y, rw, bot_h, 8, card_color(), 1, border_color());
    const int today_min = static_cast<int>(shell->listening_summary.today_seconds / 60.0);
    const int goal_min = std::max(1, shell->settings.daily_goal_minutes);
    std::snprintf(buf, sizeof(buf), "Goal %d/%dm", today_min, goal_min);
    label_sized(goal_card, 7, 4, rw - 14, 12, buf, text_primary(), font_10(), false);
    progress_bar(goal_card, 7, 18, rw - 14, 5,
                 static_cast<float>(today_min) / static_cast<float>(goal_min), border_color(),
                 accent_color());

    int ry = 28;
    if (!shell->year_stats.top_author.empty()) {
        std::snprintf(buf, sizeof(buf), "Top: %s", shell->year_stats.top_author.c_str());
        label_sized(goal_card, 7, ry, rw - 14, 12, buf, text_secondary(), font_10(), false);
        ry += 13;
    }
    if (!shell->year_stats.top_genre.empty()) {
        std::snprintf(buf, sizeof(buf), "Genre: %s", shell->year_stats.top_genre.c_str());
        label_sized(goal_card, 7, ry, rw - 14, 12, buf, text_muted(), font_10(), false);
        ry += 13;
    }
    if (shell->settings.show_badges) {
        std::snprintf(buf, sizeof(buf), "Badges: %d earned", shell->achievements_earned);
        label_sized(goal_card, 7, std::min(ry, bot_h - 15), rw - 14, 12, buf, accent_color(),
                    font_10(), false);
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
    draw_list_screen(scr, "Chapters (" + std::to_string(rows.size()) + ")", rows, details,
                     shell->chapter_row, "Enter jump   Back close");
}

void draw_text_input(Shell* shell, lv_obj_t* scr) {
    fill(scr, 0, 0, kScreenW, kScreenH, bg_color());
    fill(scr, 0, 0, kScreenW, kTabH, card_color());
    label_sized(scr, 6, 3, kScreenW - 12, 16, shell->text_input_title.c_str(), accent_color(),
                font_12(), false);
    fill(scr, 0, kTabH, kScreenW, 1, border_color());

    round_rect(scr, 8, 34, kScreenW - 16, 28, 8, card_color(), 1, accent_color());
    std::string shown;
    if (shell->text_input_kind == TextInputKind::LoginPass) {
        shown = std::string(shell->text_input_buf.size(), '*') + "_";
    } else {
        shown = shell->text_input_buf + "_";
    }
    label_sized(scr, 14, 41, kScreenW - 28, 16, shown.c_str(), text_primary(), font_12(), false);

    label_sized(scr, 8, 72, kScreenW - 16, 14, "Type on keypad, Backspace to erase", text_muted(),
                font_10(), false);
    fill(scr, 0, kScreenH - 13, kScreenW, 13, card_color());
    label_sized(scr, 4, kScreenH - 12, kScreenW - 8, 12, "Enter confirm   ESC cancel", text_muted(),
                font_10(), false);
}

std::string overlay_footer(const Shell& shell) {
    switch (shell.overlay) {
        case Overlay::Authors:
        case Overlay::Series:
        case Overlay::Collections: return "Enter books   Back close";
        case Overlay::AuthorBooks:
        case Overlay::SeriesBooks:
        case Overlay::CollectionBooks: return "Enter open   Back return";
        case Overlay::Queue: return "Enter open  J/K move  Del drop  ESC close";
        case Overlay::Bookmarks: return "Enter seek  E edit  B filter  Del drop";
        case Overlay::Notes: return "Enter seek  N filter  Del drop  ESC close";
        case Overlay::Achievements: return "Left/Right category   Back close";
        case Overlay::Downloads: return "Enter play/get   Del remove   Back close";
        case Overlay::SettingsOption: return "Left/Right change   Enter edit   Back close";
        case Overlay::ServerInfo:
        case Overlay::KeyboardMap:
        case Overlay::LogViewer: return "Up/Down scroll   Back close";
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
                     "Left Right change   Enter edit   Back close");
}

void switch_tab(Shell* shell, Tab tab) {
    if (!shell) return;
    shell->tab = tab;
    shell->row = 0;
    shell->detail_desc_scroll = 0;
    shell->action_index = 0;
    shell->bar_focus = (tab == Tab::Detail || tab == Tab::Stats);
    refresh_action_bar(shell);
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
            set_action_bar(shell, {{Action::Search, "Search"}, {Action::CycleFilter, "Filter"},
                                   {Action::Sort, "Sort"}, {Action::ToggleView, "View"},
                                   {Action::Bookmarks, "Marks"}, {Action::OpenQueue, "Queue"}});
            break;
        case Tab::Detail:
            set_action_bar(
                shell,
                {{Action::Play, "Play"},
                 {Action::Download,
                  (shell->downloader && shell->downloader->is_downloaded(shell->current.id))
                      ? "Offline"
                      : "Get"},
                 {Action::MarkFinished, shell->current.finished ? "Unfinish" : "Finish"},
                 {Action::PlayNext, "Next"}, {Action::Queue, "Queue"},
                 {Action::Bookmarks, "Marks"}});
            break;
        case Tab::Player:
            set_action_bar(
                shell,
                {{Action::Play, shell->player.is_playing() ? "Pause" : "Play"},
                 {Action::SkipBack, "-Back"}, {Action::SkipForward, "+Fwd"},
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
    shell->live_ui.clear();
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

    if (shell->tab == Tab::Player || shell->tab == Tab::Detail) {
        refresh_action_bar(shell);
    }

    draw_top_bar(shell, scr);

    const int y0 = kTabH + 2;
    const int bar_h = shell->action_bar.empty() ? 0 : 17;
    const int body = kScreenH - y0 - 12 - bar_h;

    switch (shell->tab) {
        case Tab::Home: draw_home(shell, scr, y0, body); break;
        case Tab::Library: draw_library(shell, scr, y0, body); break;
        case Tab::Detail: draw_detail(shell, scr, y0, body); break;
        case Tab::Player: draw_player(shell, scr, y0, body); break;
        case Tab::Stats: draw_stats(shell, scr, y0, body); break;
        case Tab::Settings: draw_settings(shell, scr, y0, body); break;
    }

    if (bar_h) draw_action_bar(shell, scr, kScreenH - 12 - bar_h);
    shell->live_ui.status_label =
        label_sized(scr, 4, kScreenH - 12, kScreenW - 8, 12, shell->status.c_str(), text_muted(),
                    font_10(), false);
    shell->live_ui.rendered_tab = shell->tab;
    shell->live_ui.valid = true;
}

void clamp_row(Shell* shell) {
    int n = 0;
    if (shell->tab == Tab::Home) {
        const int shelf_books =
            (!shell->shelves.empty() && shell->home_shelf >= 0 &&
             shell->home_shelf < static_cast<int>(shell->shelves.size()))
                ? static_cast<int>(shell->shelves[static_cast<size_t>(shell->home_shelf)].books.size())
                : 0;
        n = (hero_book_for_home(*shell) ? 1 : 0) + shelf_books;
    } else if (shell->tab == Tab::Library) {
        n = static_cast<int>(shell->books.size());
    } else {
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

void open_authors_async(Shell* shell) {
    if (!shell) return;
    if (shell->offline_active) {
        shell->status = "Authors unavailable offline";
        return;
    }
    shell->status = "Loading authors...";
    sc::data::AbsClient client_copy = shell->client;
    const std::string lib_id = shell->settings.library_id;
    const uint64_t gen = shell->load_generation;
    shell->async_worker.post([shell, client_copy, lib_id, gen]() mutable {
        std::vector<sc::data::Author> out;
        std::string err;
        const bool ok = client_copy.list_authors(lib_id, &out, &err);
        shell->async_worker.post_ui([shell, gen, ok, out = std::move(out), err]() mutable {
            if (gen != shell->load_generation) return;
            if (!ok) {
                shell->status = err.empty() ? "Cannot list authors" : err;
            } else {
                shell->authors = std::move(out);
                populate_authors_overlay(shell);
            }
            shell->redraw_requested = true;
        });
    });
}

void open_series_async(Shell* shell) {
    if (!shell) return;
    if (shell->offline_active) {
        shell->status = "Series unavailable offline";
        return;
    }
    shell->status = "Loading series...";
    sc::data::AbsClient client_copy = shell->client;
    const std::string lib_id = shell->settings.library_id;
    const uint64_t gen = shell->load_generation;
    shell->async_worker.post([shell, client_copy, lib_id, gen]() mutable {
        std::vector<sc::data::Series> out;
        std::string err;
        const bool ok = client_copy.list_series(lib_id, &out, &err);
        shell->async_worker.post_ui([shell, gen, ok, out = std::move(out), err]() mutable {
            if (gen != shell->load_generation) return;
            if (!ok) {
                shell->status = err.empty() ? "Cannot list series" : err;
            } else {
                shell->series = std::move(out);
                populate_series_overlay(shell);
            }
            shell->redraw_requested = true;
        });
    });
}

void open_collections_async(Shell* shell) {
    if (!shell) return;
    if (shell->offline_active) {
        shell->status = "Collections unavailable offline";
        return;
    }
    shell->status = "Loading collections...";
    sc::data::AbsClient client_copy = shell->client;
    const std::string lib_id = shell->settings.library_id;
    const uint64_t gen = shell->load_generation;
    shell->async_worker.post([shell, client_copy, lib_id, gen]() mutable {
        std::vector<sc::data::Collection> out;
        std::string err;
        const bool ok = client_copy.list_collections(lib_id, &out, &err);
        shell->async_worker.post_ui([shell, gen, ok, out = std::move(out), err]() mutable {
            if (gen != shell->load_generation) return;
            if (!ok) {
                shell->status = err.empty() ? "Cannot list collections" : err;
            } else {
                shell->collections = std::move(out);
                populate_collections_overlay(shell);
            }
            shell->redraw_requested = true;
        });
    });
}

void open_books_of_async(Shell* shell, Overlay kind, const std::string& id,
                         const std::string& name) {
    if (!shell) return;
    if (shell->offline_active) {
        shell->status = "Unavailable offline";
        return;
    }
    shell->status = "Loading " + name + "...";
    sc::data::AbsClient client_copy = shell->client;
    const std::string lib_id = shell->settings.library_id;
    const uint64_t gen = shell->load_generation;
    shell->async_worker.post([shell, client_copy, lib_id, kind, id, name, gen]() mutable {
        std::vector<sc::data::Book> books;
        std::string err;
        bool ok = false;
        if (kind == Overlay::AuthorBooks) {
            ok = client_copy.books_by_author(lib_id, id, &books, &err);
        } else if (kind == Overlay::SeriesBooks) {
            ok = client_copy.books_by_series(lib_id, id, &books, &err);
        } else if (kind == Overlay::CollectionBooks) {
            ok = client_copy.books_by_collection(id, &books, &err);
        }
        shell->async_worker.post_ui([shell, gen, ok, kind, books = std::move(books), name, err]() mutable {
            if (gen != shell->load_generation) return;
            if (!ok) {
                shell->status = err.empty() ? "Cannot load books" : err;
            } else {
                populate_books_of_overlay(shell, kind, std::move(books), name);
            }
            shell->redraw_requested = true;
        });
    });
}

void open_bookmarks_async(Shell* shell) {
    if (!shell) return;
    if (shell->offline_active) {
        shell->status = "Bookmarks unavailable offline";
        return;
    }
    shell->status = "Loading bookmarks...";
    sc::data::AbsClient client_copy = shell->client;
    const bool this_book = shell->bookmarks_this_book && !shell->current.id.empty();
    const std::string item_id = shell->current.id;
    const uint64_t gen = shell->load_generation;
    shell->async_worker.post([shell, client_copy, this_book, item_id, gen]() mutable {
        std::vector<sc::data::Bookmark> out;
        std::string err;
        const bool ok = this_book ? client_copy.get_bookmarks(item_id, &out, &err)
                                  : client_copy.list_bookmarks(&out, &err);
        shell->async_worker.post_ui([shell, gen, ok, out = std::move(out), err]() mutable {
            if (gen != shell->load_generation) return;
            if (!ok) {
                shell->status = err.empty() ? "Cannot load bookmarks" : err;
            } else {
                shell->bookmarks = std::move(out);
                populate_bookmarks_overlay(shell);
            }
            shell->redraw_requested = true;
        });
    });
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

const sc::data::Book* home_selected_book(const Shell& shell) {
    if (shell.row == 0) return hero_book_for_home(shell);
    if (shell.shelves.empty() || shell.home_shelf < 0 ||
        shell.home_shelf >= static_cast<int>(shell.shelves.size())) {
        return nullptr;
    }
    const auto& books = shell.shelves[static_cast<size_t>(shell.home_shelf)].books;
    const int idx = shell.row - 1;
    if (idx < 0 || idx >= static_cast<int>(books.size())) return nullptr;
    return &books[static_cast<size_t>(idx)];
}

void open_detail_for(Shell* shell, const sc::data::Book& book) {
    shell->current = book;
    if (shell->downloader) {
        shell->current.downloaded = shell->downloader->is_downloaded(shell->current.id);
    }
    fetch_book_details_async(shell, shell->current.id);
    switch_tab(shell, Tab::Detail);
}

void activate(Shell* shell) {
    if (shell->overlay != Overlay::None) {
        switch (shell->overlay) {
            case Overlay::Authors:
                if (shell->overlay_row < static_cast<int>(shell->authors.size())) {
                    const auto& author = shell->authors[static_cast<size_t>(shell->overlay_row)];
                    open_books_of_async(shell, Overlay::AuthorBooks, author.id, author.name);
                }
                break;
            case Overlay::Series:
                if (shell->overlay_row < static_cast<int>(shell->series.size())) {
                    const auto& series = shell->series[static_cast<size_t>(shell->overlay_row)];
                    open_books_of_async(shell, Overlay::SeriesBooks, series.id, series.name);
                }
                break;
            case Overlay::Collections:
                if (shell->overlay_row < static_cast<int>(shell->collections.size())) {
                    const auto& collection =
                        shell->collections[static_cast<size_t>(shell->overlay_row)];
                    open_books_of_async(shell, Overlay::CollectionBooks, collection.id,
                                        collection.name);
                }
                break;
            case Overlay::AuthorBooks:
            case Overlay::SeriesBooks:
            case Overlay::CollectionBooks:
                if (shell->overlay_row < static_cast<int>(shell->overlay_books.size())) {
                    const auto b = shell->overlay_books[static_cast<size_t>(shell->overlay_row)];
                    close_overlay(shell);
                    open_detail_for(shell, b);
                }
                break;
            case Overlay::Queue:
                if (shell->overlay_row < static_cast<int>(shell->queue.size())) {
                    const auto b = shell->queue[static_cast<size_t>(shell->overlay_row)];
                    close_overlay(shell);
                    open_detail_for(shell, b);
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
            case Overlay::LogViewer:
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
            if (const auto* book = home_selected_book(*shell)) {
                open_detail_for(shell, *book);
            }
            break;
        case Tab::Library:
            if (shell->row >= 0 && shell->row < static_cast<int>(shell->books.size())) {
                open_detail_for(shell, shell->books[static_cast<size_t>(shell->row)]);
            }
            break;
        case Tab::Detail:
            play_current(shell);
            break;
        case Tab::Player:
            if (shell->player.is_playing()) {
                pause_playback(shell);
            } else if (!shell->current.id.empty()) {
                resume_with_smart_rewind(shell);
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
    if (shell->overlay == Overlay::Achievements &&
        (key == RoutedKey::Left || key == RoutedKey::Right)) {
        const int dir = (key == RoutedKey::Left) ? -1 : 1;
        // Cycle: -1 (All), 0 (Reading), 1 (Library), 2 (Explore), 3 (Dedication)
        int cur = shell->achievements_category_filter;
        cur += dir;
        if (cur < -1) cur = 3;
        if (cur > 3) cur = -1;
        shell->achievements_category_filter = cur;
        open_achievements(shell);
        return true;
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
                open_authors_async(shell);
                return true;
            }
            if (shell->overlay_parent == Overlay::Series) {
                open_series_async(shell);
                return true;
            }
            if (shell->overlay_parent == Overlay::Collections) {
                open_collections_async(shell);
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

    // Extra overlay actions: bookmark edit/filter, notes filter, queue reorder.
    if (shell->overlay == Overlay::Bookmarks && (ch == 'e' || ch == 'E')) {
        if (shell->overlay_row >= 0 &&
            shell->overlay_row < static_cast<int>(shell->bookmarks.size())) {
            const auto& bm = shell->bookmarks[static_cast<size_t>(shell->overlay_row)];
            shell->edit_bookmark_item_id = bm.library_item_id;
            shell->edit_bookmark_time = bm.time;
            open_text_prompt(shell, TextInputKind::EditBookmark, "Edit bookmark", bm.title);
        }
        return true;
    }
    if (shell->overlay == Overlay::Bookmarks && (ch == 'b' || ch == 'B')) {
        shell->bookmarks_this_book = !shell->bookmarks_this_book;
        open_bookmarks_async(shell);
        return true;
    }
    if (shell->overlay == Overlay::Notes && (ch == 'n' || ch == 'N')) {
        shell->notes_this_book = !shell->notes_this_book;
        open_notes(shell);
        return true;
    }
    if (shell->overlay == Overlay::Queue && (ch == 'j' || ch == 'k' || ch == 'J' || ch == 'K')) {
        const int r = shell->overlay_row;
        const int target = (ch == 'k' || ch == 'K') ? (r - 1) : (r + 1);
        if (r >= 0 && r < static_cast<int>(shell->queue.size()) && target >= 0 &&
            target < static_cast<int>(shell->queue.size())) {
            std::swap(shell->queue[static_cast<size_t>(r)],
                      shell->queue[static_cast<size_t>(target)]);
            sc::data::save_queue(shell->queue);
            open_queue(shell);
            shell->overlay_row = target;
            shell->status = "Queue reordered";
        }
        return true;
    }

    if (key == RoutedKey::Delete) {
        switch (shell->overlay) {
            case Overlay::Downloads:
                if (shell->overlay_row < static_cast<int>(shell->downloads.size())) {
                    const auto item_id =
                        shell->downloads[static_cast<size_t>(shell->overlay_row)].item_id;
                    if (shell->downloader) {
                        shell->downloader->remove(item_id);
                        mark_downloaded_flags(shell);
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
                        open_bookmarks_async(shell);
                        shell->status = "Bookmark deleted";
                    } else {
                        shell->status = err.empty() ? "Delete failed" : err;
                    }
                }
                return true;
            case Overlay::Notes:
                if (shell->overlay_row < static_cast<int>(shell->notes.size())) {
                    const auto note = shell->notes[static_cast<size_t>(shell->overlay_row)];
                    sc::data::NoteStore store;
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
                    sc::data::save_queue(shell->queue);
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
    const double cur = effective_speed_for(*shell, shell->current.id);
    int index = 0;
    for (int i = 0; i < 6; ++i) {
        if (std::fabs(kSpeeds[i] - cur) < 0.01) {
            index = i;
            break;
        }
    }
    index = (index + 1) % 6;
    const double next = kSpeeds[index];
    if (shell->settings.per_book_speed && !shell->current.id.empty()) {
        shell->book_speeds[shell->current.id] = next;
        sc::data::save_book_speeds(shell->book_speeds);
    } else {
        shell->settings.speed = next;
        SettingsStore{}.save(shell->settings, nullptr);
    }
    shell->player.set_speed(next);
    char buf[24];
    std::snprintf(buf, sizeof(buf), "Speed %.2fx", next);
    shell->status = buf;
}

void cycle_eq_preset(Shell* shell) {
    static const char* kEq[] = {"flat", "voice", "bass", "treble"};
    int index = 0;
    for (int i = 0; i < 4; ++i) {
        if (shell->settings.eq_preset == kEq[i]) {
            index = i;
            break;
        }
    }
    shell->settings.eq_preset = kEq[(index + 1) % 4];
    apply_audio_dsp_settings(shell);
    SettingsStore{}.save(shell->settings, nullptr);
    shell->status = "EQ: " + shell->settings.eq_preset;
}

int list_rows(const Shell& shell) {
    if (shell.tab == Tab::Home) {
        const int shelf_books =
            (!shell.shelves.empty() && shell.home_shelf >= 0 &&
             shell.home_shelf < static_cast<int>(shell.shelves.size()))
                ? static_cast<int>(shell.shelves[static_cast<size_t>(shell.home_shelf)].books.size())
                : 0;
        return (hero_book_for_home(shell) ? 1 : 0) + shelf_books;
    }
    if (shell.tab == Tab::Library) return static_cast<int>(shell.books.size());
    if (shell.tab == Tab::Settings) return 29;
    return 0;
}

void adjust_volume(Shell* shell, const char* amixer_arg, const char* label_text) {
#if !USE_DESKTOP
    std::string cmd = std::string("amixer -q sset Master ") + amixer_arg + " >/dev/null 2>&1";
    std::thread([cmd]() { (void)std::system(cmd.c_str()); }).detach();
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
                    pause_playback(shell);
                } else if (!shell->current.id.empty()) {
                    resume_with_smart_rewind(shell);
                } else {
                    shell->status = "Nothing to play";
                }
            } else if (shell->tab == Tab::Home) {
                if (const auto* book = home_selected_book(*shell)) {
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
            if (shell->downloader && !shell->current.id.empty() &&
                shell->downloader->is_downloaded(shell->current.id)) {
                shell->downloader->remove(shell->current.id);
                mark_downloaded_flags(shell);
                shell->status = "Removed offline file";
            } else {
                start_download(shell);
            }
            return true;
        case Action::MarkFinished:
            if (!shell->current.id.empty()) {
                const bool next_fin = !shell->current.finished;
                const double sec = next_fin ? shell->current.duration : 0.0;
                update_book_progress_everywhere(shell, shell->current.id, sec,
                                                shell->current.duration, next_fin);
                sync_progress_async(shell, shell->current, sec, next_fin);
                compute_earned_badges(shell);
                shell->status = next_fin ? "Marked finished" : "Marked unfinished";
            }
            return true;
        case Action::ResetProgress:
            if (!shell->current.id.empty()) {
                update_book_progress_everywhere(shell, shell->current.id, 0.0,
                                                shell->current.duration, false);
                sync_progress_async(shell, shell->current, 0.0, false);
                shell->status = "Progress reset";
            }
            return true;
        case Action::Queue:
            if (shell->current.id.empty()) {
                shell->status = "No book selected";
            } else {
                shell->queue.push_back(shell->current);
                sc::data::save_queue(shell->queue);
                shell->status = "Queued (" + std::to_string(shell->queue.size()) + ")";
            }
            return true;
        case Action::PlayNext:
            if (shell->current.id.empty()) {
                shell->status = "No book selected";
            } else {
                shell->queue.insert(shell->queue.begin(), shell->current);
                sc::data::save_queue(shell->queue);
                shell->status = "Playing next (" + std::to_string(shell->queue.size()) + ")";
            }
            return true;
        case Action::OpenQueue:
            open_queue(shell);
            return true;
        case Action::Author:
            if (shell->tab == Tab::Detail && !shell->current.author_id.empty()) {
                open_books_of_async(shell, Overlay::AuthorBooks, shell->current.author_id,
                                    shell->current.author);
            } else {
                open_authors_async(shell);
            }
            return true;
        case Action::Series:
            if (shell->tab == Tab::Detail && !shell->current.series_id.empty()) {
                open_books_of_async(shell, Overlay::SeriesBooks, shell->current.series_id,
                                    shell->current.series);
            } else {
                open_series_async(shell);
            }
            return true;
        case Action::Collections:
            open_collections_async(shell);
            return true;
        case Action::Bookmarks:
            open_bookmarks_async(shell);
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
        case Action::ToggleView:
            shell->settings.library_view =
                (shell->settings.library_view == "list") ? "grid" : "list";
            SettingsStore{}.save(shell->settings, nullptr);
            shell->status = "Library: " + shell->settings.library_view;
            return true;
        case Action::CycleFilter: {
            const int next = (static_cast<int>(shell->lib_filter) + 1) % 4;
            shell->lib_filter = static_cast<LibFilter>(next);
            apply_filter(shell);
            shell->row = 0;
            const char* names[] = {"All", "In Progress", "Finished", "Offline"};
            shell->status = std::string("Filter: ") + names[next] + " (" +
                            std::to_string(shell->books.size()) + ")";
            return true;
        }
        case Action::Chapters:
            if (shell->current.chapters.empty()) {
                ensure_book_details_sync(&shell->current, shell);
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
        case Action::AudioEq:
            cycle_eq_preset(shell);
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
            shell->status = "Reloading library...";
            return true;
        case Action::None:
            break;
    }
    return false;
}

void perform_async_login(Shell* shell, const std::string& username, const std::string& password) {
    if (!shell || username.empty()) {
        if (shell) shell->status = "Username required";
        return;
    }
    shell->status = "Logging in...";
    const std::string server = shell->settings.server;
    const uint64_t gen = shell->load_generation;
    shell->async_worker.post([shell, server, username, password, gen]() {
        sc::data::AbsClient client;
        std::string tok;
        std::string err;
        const bool ok = client.login(server, username, password, &tok, &err);
        shell->async_worker.post_ui([shell, gen, ok, tok, err]() {
            if (gen != shell->load_generation) return;
            if (!ok) {
                shell->status = "Login failed: " + (err.empty() ? "error" : err);
                shell->redraw_requested = true;
                return;
            }
            shell->settings.token = tok;
            shell->settings.offline_mode = false;
            SettingsStore{}.save(shell->settings, nullptr);
            shell->downloader =
                std::make_unique<sc::data::DownloadManager>(shell->settings.stream, shell->settings.token);
            if (shell->overlay == Overlay::SettingsOption) {
                open_settings_option(shell);
            }
            shell->status = "Login succeeded! Reloading...";
            shell->reload_requested = true;
            shell->redraw_requested = true;
        });
    });
}

void on_routed(Shell* shell, RoutedKey key, char ch) {
    // Inline text prompt.
    if (shell->text_input_open) {
        if (key == RoutedKey::Back) {
            shell->text_input_open = false;
            shell->pending_login_user.clear();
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
            } else if (shell->text_input_kind == TextInputKind::EditBookmark &&
                       !shell->text_input_buf.empty()) {
                std::string err;
                if (shell->client.update_bookmark(shell->edit_bookmark_item_id,
                                                  shell->edit_bookmark_time, shell->text_input_buf,
                                                  &err)) {
                    shell->status = "Bookmark updated";
                    open_bookmarks_async(shell);
                } else {
                    shell->status = err.empty() ? "Update failed" : err;
                }
            } else if ((shell->text_input_kind == TextInputKind::Note ||
                        shell->text_input_kind == TextInputKind::Quote) &&
                       !shell->text_input_buf.empty()) {
                sc::data::Note note;
                note.item_id = shell->current.id;
                note.time = pos;
                note.text = shell->text_input_buf;
                note.is_quote = (shell->text_input_kind == TextInputKind::Quote);
                sc::data::NoteStore store;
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
                if (shell->overlay == Overlay::SettingsOption) open_settings_option(shell);
                shell->reload_requested = true;
                shell->status = "Server updated";
            } else if (shell->text_input_kind == TextInputKind::StreamUrl &&
                       !shell->text_input_buf.empty()) {
                shell->settings.stream = shell->text_input_buf;
                SettingsStore{}.save(shell->settings, nullptr);
                if (!shell->settings.token.empty()) {
                    shell->downloader = std::make_unique<sc::data::DownloadManager>(
                        shell->settings.stream, shell->settings.token);
                }
                if (shell->overlay == Overlay::SettingsOption) open_settings_option(shell);
                shell->reload_requested = true;
                shell->status = "Stream proxy updated";
            } else if (shell->text_input_kind == TextInputKind::ApiToken) {
                shell->settings.token = shell->text_input_buf;
                SettingsStore{}.save(shell->settings, nullptr);
                if (!shell->settings.token.empty()) {
                    shell->downloader = std::make_unique<sc::data::DownloadManager>(
                        shell->settings.stream, shell->settings.token);
                }
                if (shell->overlay == Overlay::SettingsOption) open_settings_option(shell);
                shell->reload_requested = true;
                shell->status = "Token updated";
            } else if (shell->text_input_kind == TextInputKind::LoginUser) {
                shell->pending_login_user = shell->text_input_buf;
                shell->text_input_open = false;
                if (!shell->pending_login_user.empty()) {
                    open_text_prompt(shell, TextInputKind::LoginPass,
                                     "Password for " + shell->pending_login_user, "");
                    draw(shell);
                    return;
                }
            } else if (shell->text_input_kind == TextInputKind::LoginPass) {
                const std::string uname = shell->pending_login_user;
                const std::string pass = shell->text_input_buf;
                shell->pending_login_user.clear();
                shell->text_input_open = false;
                perform_async_login(shell, uname, pass);
                draw(shell);
                return;
            } else if (shell->text_input_kind == TextInputKind::SleepMinutes) {
                const int mins = std::max(0, std::atoi(shell->text_input_buf.c_str()));
                shell->sleep_minutes = mins;
                apply_sleep_end_action(shell);
                update_current_chapter_end(shell);
                shell->player.set_sleep_timer(mins);
                shell->status = mins > 0 ? ("Sleep " + std::to_string(mins) + "m")
                                         : "Sleep timer off";
            }
            shell->text_input_open = false;
        } else if ((key == RoutedKey::Char || key == RoutedKey::Space) &&
                   shell->text_input_buf.size() < 128) {
            const char c = (key == RoutedKey::Space) ? ' ' : ch;
            if (c >= 32 && c < 127) shell->text_input_buf.push_back(c);
        }
        draw(shell);
        return;
    }

    // Live incremental search in Library.
    if (shell->search_focus && shell->tab == Tab::Library) {
        if (key == RoutedKey::Backspace) {
            if (!shell->search.empty()) shell->search.pop_back();
            apply_filter(shell);
            shell->row = 0;
        } else if (key == RoutedKey::Back) {
            shell->search_focus = false;
            shell->search.clear();
            apply_filter(shell);
            shell->row = 0;
            shell->status = std::to_string(shell->books.size()) + " books";
        } else if (key == RoutedKey::Enter) {
            shell->search_focus = false;
            apply_filter(shell);
            shell->row = 0;
            shell->status = std::to_string(shell->books.size()) + " matches";
        } else if ((key == RoutedKey::Char || key == RoutedKey::Space) &&
                   shell->search.size() < 64) {
            const char c = (key == RoutedKey::Space) ? ' ' : ch;
            if (c >= 32 && c < 127) {
                shell->search.push_back(c);
                apply_filter(shell);
                shell->row = 0;
            }
        } else if (key == RoutedKey::Tab) {
            shell->search_focus = false;
        }
        draw(shell);
        return;
    }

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

    if (shell->overlay != Overlay::None) {
        if (overlay_key(shell, key, ch)) {
            draw(shell);
            return;
        }
    }

    const bool grid_mode = (shell->tab == Tab::Library && shell->settings.library_view != "list");
    const int grid_step = grid_mode ? 3 : 1;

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
            } else if (grid_mode) {
                if (shell->row > 0) --shell->row;
            } else if (shell->tab == Tab::Home && shell->row > 0) {
                --shell->row;
            } else if (shell->tab == Tab::Home && !shell->shelves.empty()) {
                shell->home_shelf = (shell->home_shelf + static_cast<int>(shell->shelves.size()) - 1) %
                                    static_cast<int>(shell->shelves.size());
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
            } else if (grid_mode) {
                if (shell->row + 1 < static_cast<int>(shell->books.size())) ++shell->row;
            } else if (shell->tab == Tab::Home && shell->row > 0) {
                if (shell->row + 1 < list_rows(*shell)) ++shell->row;
            } else if (shell->tab == Tab::Home && !shell->shelves.empty()) {
                shell->home_shelf = (shell->home_shelf + 1) % static_cast<int>(shell->shelves.size());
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
            } else if (shell->tab == Tab::Detail) {
                if (shell->detail_desc_scroll > 0) --shell->detail_desc_scroll;
            } else if (shell->tab == Tab::Settings) {
                if (shell->settings_row > 0) --shell->settings_row;
            } else if (shell->tab == Tab::Home) {
                if (shell->row > 1) shell->row = std::max(1, shell->row - 3);
                else if (shell->row == 1) shell->row = 0;
            } else {
                shell->row = std::max(0, shell->row - grid_step);
            }
            break;
        case RoutedKey::Down:
            if (shell->bar_focus) {
                // Already on action bar.
            } else if (shell->tab == Tab::Player) {
                shell->bar_focus = true;
            } else if (shell->tab == Tab::Detail) {
                if (!shell->current.description.empty() &&
                    static_cast<size_t>(shell->detail_desc_scroll + 1) * 45 <
                        shell->current.description.size()) {
                    ++shell->detail_desc_scroll;
                } else if (!shell->action_bar.empty()) {
                    shell->bar_focus = true;
                }
            } else if (shell->tab == Tab::Settings) {
                if (shell->settings_row + 1 < 29) ++shell->settings_row;
                else if (!shell->action_bar.empty()) shell->bar_focus = true;
            } else if (shell->tab == Tab::Home) {
                const int total = list_rows(*shell);
                if (shell->row == 0 && total > 1) shell->row = 1;
                else if (shell->row + 3 < total) shell->row += 3;
                else if (!shell->action_bar.empty()) shell->bar_focus = true;
            } else if (!shell->action_bar.empty() &&
                       shell->row + grid_step >= list_rows(*shell)) {
                shell->bar_focus = true;
            } else {
                shell->row += grid_step;
            }
            break;
        case RoutedKey::PageUp:
            shell->bar_focus = false;
            if (shell->tab == Tab::Settings) {
                shell->settings_row = std::max(0, shell->settings_row - 8);
            } else {
                shell->row = std::max(0, shell->row - (grid_mode ? 6 : 4));
            }
            break;
        case RoutedKey::PageDown:
            shell->bar_focus = false;
            if (shell->tab == Tab::Settings) {
                shell->settings_row = std::min(28, shell->settings_row + 8);
            } else {
                shell->row += (grid_mode ? 6 : 4);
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
                pause_playback(shell);
            } else if (!shell->current.id.empty()) {
                resume_with_smart_rewind(shell);
            }
            break;
        default:
            if (ch >= '1' && ch <= '5') {
                shell->tab_index = ch - '1';
                switch_tab(shell, static_cast<Tab>(shell->tab_index));
                break;
            }
            if (ch == 'm' && !shell->action_bar.empty()) {
                shell->bar_focus = !shell->bar_focus;
                break;
            }
            if (ch == 'v' && shell->tab == Tab::Library) {
                run_action(shell, Action::ToggleView);
            } else if (ch == 't' && shell->tab == Tab::Player) {
                open_text_prompt(shell, TextInputKind::SleepMinutes, "Sleep timer (minutes, 0=off)",
                                 std::to_string(shell->sleep_minutes));
            } else if (ch == 'e' && shell->tab == Tab::Player) {
                run_action(shell, Action::AudioEq);
            } else if (ch == '[' && shell->tab == Tab::Home && !shell->shelves.empty()) {
                shell->home_shelf = (shell->home_shelf + static_cast<int>(shell->shelves.size()) - 1) %
                                    static_cast<int>(shell->shelves.size());
                shell->row = 1;
            } else if (ch == ']' && shell->tab == Tab::Home && !shell->shelves.empty()) {
                shell->home_shelf = (shell->home_shelf + 1) % static_cast<int>(shell->shelves.size());
                shell->row = 1;
            } else if (ch == 'p' && (shell->tab == Tab::Home || shell->tab == Tab::Library ||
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
            } else if (ch == '0' && shell->tab == Tab::Detail) {
                run_action(shell, Action::ResetProgress);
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
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%s  %s",
                      shell->player.is_playing() ? "Playing" : "Paused",
                      format_clock(pos).c_str());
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
            sc::data::save_queue(g->queue);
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
                routed = route_key(sc::platform::Action::Char, ch, text_focused);
            }
            break;
    }
    if (routed == RoutedKey::None) return false;
    on_routed(g, routed, ch);
    return true;
}

std::vector<const sc::data::Book*> visible_books(const Shell& shell) {
    std::vector<const sc::data::Book*> wanted;
    if (shell.tab == Tab::Detail || shell.tab == Tab::Player) {
        if (!shell.current.id.empty()) wanted.push_back(&shell.current);
        return wanted;
    }
    if (shell.tab == Tab::Library) {
        const int first = std::max(0, (shell.row / 3) * 3);
        for (int i = first; i < static_cast<int>(shell.books.size()) && i < first + 6; ++i) {
            wanted.push_back(&shell.books[static_cast<size_t>(i)]);
        }
        return wanted;
    }
    if (const auto* hero = hero_book_for_home(shell)) {
        wanted.push_back(hero);
    }
    if (!shell.shelves.empty() && shell.home_shelf >= 0 &&
        shell.home_shelf < static_cast<int>(shell.shelves.size())) {
        const auto& shelf = shell.shelves[static_cast<size_t>(shell.home_shelf)];
        const int start = std::max(0, ((shell.row - 1) / 3) * 3);
        for (int i = start; i < static_cast<int>(shelf.books.size()) && i < start + 6; ++i) {
            wanted.push_back(&shelf.books[static_cast<size_t>(i)]);
        }
    }
    return wanted;
}

void schedule_next_cover_async(Shell* shell) {
    if (!shell || shell->offline_active || shell->settings.token.empty() ||
        shell->async_worker.has_pending_low()) {
        return;
    }
    sc::data::CoverCache cache(shell->settings.stream, shell->settings.token);

    std::string target_id;
    int target_size = kCoverGrid;
    if (shell->tab == Tab::Detail && !shell->current.id.empty() &&
        cache.cached(shell->current.id, kCoverLarge).empty()) {
        target_id = shell->current.id;
        target_size = kCoverLarge;
    } else if (shell->tab == Tab::Player && !shell->current.id.empty() &&
               cache.cached(shell->current.id, kCoverPlayer).empty()) {
        target_id = shell->current.id;
        target_size = kCoverPlayer;
    } else {
        for (const auto* book : visible_books(*shell)) {
            if (book->id.empty()) continue;
            if (cache.cached(book->id, kCoverGrid).empty()) {
                target_id = book->id;
                target_size = kCoverGrid;
                break;
            }
        }
    }
    if (target_id.empty()) return;

    const std::string stream = shell->settings.stream;
    const std::string token = shell->settings.token;
    const int cache_mb = shell->settings.cover_cache_mb;
    const uint64_t gen = shell->load_generation;

    shell->async_worker.post_low([shell, stream, token, target_id, target_size, cache_mb, gen]() {
        sc::data::CoverCache bg_cache(stream, token);
        std::string path;
        std::string err;
        if (bg_cache.ensure(target_id, target_size, &path, &err)) {
            bg_cache.prune(cache_mb);
            shell->async_worker.post_ui([shell, gen]() {
                if (gen != shell->load_generation) return;
                shell->redraw_requested = true;
            });
        }
    });
}

void fetch_visible_covers_sync(Shell* shell, int limit) {
    if (!shell || shell->settings.token.empty()) return;
    sc::data::CoverCache cache(shell->settings.stream, shell->settings.token);
    int fetched = 0;
    for (const auto* book : visible_books(*shell)) {
        if (fetched >= limit) break;
        if (book->id.empty()) continue;
        if (!cache.cached(book->id, kCoverGrid).empty()) continue;
        std::string path;
        std::string error;
        if (cache.ensure(book->id, kCoverGrid, &path, &error)) ++fetched;
    }
}

void tick(lv_timer_t*) {
    if (!g) return;

    const uint64_t now_ms = monotonic_ms();
    if (now_ms - g_last_telemetry_ms >= 1500) {
        g_dev_status = ::platform::read_device_status();
        g_last_telemetry_ms = now_ms;
    }

    g->async_worker.drain();
    flush_pending_progress(g);
    if (g->player.is_playing()) {
        update_current_chapter_end(g);
    }

    if (g->player.take_sleep_expired()) {
        if (g->settings.sleep_end_action == "stop") {
            g->player.stop();
            g->status = "Sleep timer stopped";
        } else {
            g->pause_timestamp_ms = now_ms;
            g->status = "Sleep timer paused";
        }
        g->sleep_minutes = 0;
        g->redraw_requested = true;
    }

    if (g->player.take_playback_finished()) {
        update_book_progress_everywhere(g, g->current.id, g->current.duration, g->current.duration,
                                        true);
        sync_progress_async(g, g->current, g->current.duration, true);
        if (!g->queue.empty()) {
            g->current = g->queue.front();
            g->queue.erase(g->queue.begin());
            sc::data::save_queue(g->queue);
            play_current(g);
        } else if (g->settings.auto_queue_next) {
            if (const auto* next = find_next_in_series(*g, g->current)) {
                g->current = *next;
                play_current(g);
                g->status = "Auto-playing next: " + g->current.title;
            } else {
                g->status = "Finished book";
            }
        } else {
            g->status = "Finished book";
        }
        g->redraw_requested = true;
    }

    if (g->reload_requested) {
        g->reload_requested = false;
        load_library_async(g, true);
        draw(g);
        return;
    }
    if (g->filter_requested) {
        g->filter_requested = false;
        apply_filter(g);
        clamp_row(g);
        g->redraw_requested = true;
    }
    if (g->clear_queue_requested) {
        g->clear_queue_requested = false;
        g->queue.clear();
        sc::data::save_queue(g->queue);
        g->redraw_requested = true;
    }
    if (g->clear_downloads_requested) {
        g->clear_downloads_requested = false;
        if (g->downloader) {
            for (const auto& entry : g->downloader->entries()) g->downloader->remove(entry.item_id);
        }
        g->downloads.clear();
        mark_downloaded_flags(g);
        g->redraw_requested = true;
    }

    static bool last_playing = false;
    static bool last_buffering = false;
    static std::string last_error;
    static uint64_t last_player_ui_ms = 0;

    const bool now_playing = g->player.is_playing();
    const bool now_buffering = g->player.is_buffering();
    const std::string now_error = g->player.last_error();

    if (g->overlay == Overlay::Downloads) {
        open_downloads(g);
        draw(g);
    } else if (g->redraw_requested) {
        g->redraw_requested = false;
        draw(g);
    } else if (g->tab == Tab::Player &&
               (now_playing != last_playing || now_buffering != last_buffering ||
                now_error != last_error)) {
        if (now_playing) {
            const double pos = g->player.position() > 0 ? g->player.position()
                                                        : g->current.progress_seconds;
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%s  %s", now_buffering ? "Buffering" : "Playing",
                          format_clock(pos).c_str());
            g->status = buf;
        } else if (!now_error.empty()) {
            g->status = now_error;
        }
        draw(g);
    } else if (g->tab == Tab::Player && (now_playing || now_buffering) &&
               now_ms - last_player_ui_ms >= 500) {
        last_player_ui_ms = now_ms;
        const double pos = g->player.position() > 0 ? g->player.position()
                                                    : g->current.progress_seconds;
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%s  %s", now_buffering ? "Buffering" : "Playing",
                      format_clock(pos).c_str());
        g->status = buf;
        update_player_live_ui(g);
    }

    last_playing = now_playing;
    last_buffering = now_buffering;
    last_error = now_error;

    schedule_next_cover_async(g);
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
                            "Mode",       "Audio RT prio", "Free storage"};
    shell->overlay_details = {
        shell->settings.server,
        shell->settings.stream,
        std::to_string(shell->libraries.size()),
        std::to_string(shell->all_books.size()),
        shell->offline_active ? "Offline" : "Online",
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
        "/  (Library)",
        "V  (Library)",
        "B / N / U",
        "S / E / T  (Player)",
        ", / .  (Player)",
        "[ / ]  (Home)",
        "Fn+A / S / D",
        "ESC / Hold ESC",
    };
    shell->overlay_details = {
        "Up / Down / Left / Right",
        "Activate / Play-Pause",
        "Action Bar / Click btn 1..6",
        "Switch tabs",
        "Incremental Search",
        "Toggle Grid / List",
        "Bookmark / Note / Quote",
        "Speed / EQ / Custom Sleep",
        "Scrub -10s / +10s",
        "Switch Home Shelf",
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

bool open_log_viewer(Shell* shell) {
    if (!shell) return false;
    const auto lines = ::logger::Logger::read_recent_lines(40);
    shell->overlay_lines = lines;
    shell->overlay_details.assign(lines.size(), "");
    if (shell->overlay_lines.empty()) {
        shell->overlay_lines.push_back("No log entries yet (enable Write a log file)");
        shell->overlay_details.emplace_back();
    }
    shell->overlay_parent =
        (shell->overlay == Overlay::SettingsOption) ? Overlay::SettingsOption : Overlay::None;
    shell->overlay_title = "Diagnostic log";
    shell->overlay = Overlay::LogViewer;
    shell->overlay_row = static_cast<int>(shell->overlay_lines.size()) - 1;
    return true;
}

int start_shelfcast_shell(std::function<void()> on_quit,
                       std::function<void(bool)> on_dark_mode,
                       ::app::AssetManager* assets) {
    static Shell shell;
    g = &shell;
    g_on_quit = std::move(on_quit);
    g->on_dark_mode = std::move(on_dark_mode);
    g->assets = assets;

    SettingsStore store;
    store.load(&g->settings, nullptr);
    ::logger::Logger::set_level_by_name(g->settings.log_level);
    ::logger::Logger::set_file_logging(g->settings.log_to_file);

    sc::data::load_queue(&g->queue);
    sc::data::load_book_speeds(&g->book_speeds);
    g_dev_status = ::platform::read_device_status();
    g_last_telemetry_ms = monotonic_ms();

    if (g->on_dark_mode) {
        g->on_dark_mode(g->settings.dark);
    }

    if (!g->settings.token.empty()) {
        g->downloader =
            std::make_unique<sc::data::DownloadManager>(g->settings.stream, g->settings.token);
    }

    g->player.set_speed(g->settings.speed);
    g->player.set_audio_device(g->settings.audio_device);
    apply_audio_dsp_settings(g);
    apply_sleep_end_action(g);

    ::platform::set_global_key_listener(on_lvgl_key, nullptr);
    ::platform::set_nav_shortcut_mode(false);
    ensure_fs();
    refresh_action_bar(g);

    if (std::getenv("AZ_SCREENSHOT")) {
        load_library_sync(g);
        // Prefer an in-progress book as the showcase current item when available.
        for (const auto& b : g->books) {
            if (!b.finished && b.progress > 0.05f) {
                g->current = b;
                break;
            }
        }
        if (!g->current.id.empty()) {
            ensure_book_details_sync(&g->current, g);
        }

        const char* view = std::getenv("AZ_SCREENSHOT_VIEW");
        const std::string which = view ? view : "home";
        if (which == "library") {
            g->tab_index = 1;
            switch_tab(g, Tab::Library);
            for (int i = 0; i < static_cast<int>(g->books.size()); ++i) {
                if (!g->books[static_cast<size_t>(i)].finished &&
                    g->books[static_cast<size_t>(i)].progress > 0.05f) {
                    g->row = i;
                    break;
                }
            }
        } else if (which == "player") {
            if (!g->books.empty()) {
                if (g->current.id.empty()) g->current = g->books.front();
                ensure_book_details_sync(&g->current, g);
                g->player.set_speed(effective_speed_for(*g, g->current.id));
                g->tab_index = 2;
                switch_tab(g, Tab::Player);
            }
        } else if (which == "settings") {
            g->tab_index = 4;
            switch_tab(g, Tab::Settings);
            g->settings_row = 7;  // Show Browsing/Charts/Color/Connection/Covers/Downloading/Glow
        } else if (which == "detail") {
            if (!g->books.empty()) {
                if (g->current.id.empty()) g->current = g->books.front();
                ensure_book_details_sync(&g->current, g);
                switch_tab(g, Tab::Detail);
            }
        } else if (which == "stats") {
            g->tab_index = 3;
            switch_tab(g, Tab::Stats);
        }
        draw(g);
        fetch_visible_covers_sync(g, 12);
        if ((which == "detail" || which == "player") && !g->current.id.empty()) {
            sc::data::CoverCache cache(g->settings.stream, g->settings.token);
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

    refresh_action_bar(g);
    load_library_async(g);
    draw(g);
    lv_timer_create(tick, 200, nullptr);
    return 0;
}

}  // namespace sc::app
