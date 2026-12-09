// The screens over the library: the play queue, the bookmarks, the notes and
// quotes, the badge grid and the downloads.

#include "screens.h"

#include "achievements.h"
#include "download_manager.h"
#include "notes.h"

#include <algorithm>
#include <cstdio>

namespace az::app {
namespace {

std::string clock(double seconds) {
    if (seconds < 0) seconds = 0;
    const int total = static_cast<int>(seconds);
    const int h = total / 3600;
    const int m = (total % 3600) / 60;
    const int s = total % 60;
    char buf[32];
    if (h > 0) std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", h, m, s);
    else std::snprintf(buf, sizeof(buf), "%d:%02d", m, s);
    return buf;
}

std::string bytes(unsigned long long value) {
    char buf[32];
    if (value >= 1024ull * 1024ull) {
        std::snprintf(buf, sizeof(buf), "%.1f MB", value / (1024.0 * 1024.0));
    } else if (value >= 1024ull) {
        std::snprintf(buf, sizeof(buf), "%d KB", static_cast<int>(value / 1024));
    } else {
        std::snprintf(buf, sizeof(buf), "%d B", static_cast<int>(value));
    }
    return buf;
}

const char* rarity_name(az::data::AchievementRarity rarity) {
    switch (rarity) {
        case az::data::AchievementRarity::Rare: return "Rare";
        case az::data::AchievementRarity::Epic: return "Epic";
        case az::data::AchievementRarity::Legendary: return "Legend";
        case az::data::AchievementRarity::Common:
        default: return "Common";
    }
}

const char* category_name(az::data::AchievementCategory category) {
    switch (category) {
        case az::data::AchievementCategory::Library: return "Library";
        case az::data::AchievementCategory::Exploration: return "Explore";
        case az::data::AchievementCategory::Dedication: return "Dedication";
        case az::data::AchievementCategory::Devices: return "Devices";
        case az::data::AchievementCategory::Reading:
        default: return "Reading";
    }
}

const char* download_state_name(az::data::DownloadState state) {
    switch (state) {
        case az::data::DownloadState::Queued: return "Queued";
        case az::data::DownloadState::Transcoding: return "Transcode";
        case az::data::DownloadState::Transferring: return "Saving";
        case az::data::DownloadState::Ready: return "Offline";
        case az::data::DownloadState::Failed: return "Failed";
        case az::data::DownloadState::Idle:
        default: return "";
    }
}

}  // namespace

bool open_queue(Shell* shell) {
    if (!shell) return false;
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    for (const auto& book : shell->queue) {
        shell->overlay_lines.push_back(book.title);
        std::string det = book.author;
        if (book.duration > 0) {
            char dbuf[24];
            std::snprintf(dbuf, sizeof(dbuf), "%dm", static_cast<int>(book.duration / 60.0));
            det = det.empty() ? dbuf : (det + " " + dbuf);
        }
        shell->overlay_details.push_back(det);
    }
    shell->overlay_title = "Queue (" + std::to_string(shell->queue.size()) + ")";
    shell->overlay = Overlay::Queue;
    shell->overlay_row = 0;
    return true;
}

void populate_bookmarks_overlay(Shell* shell) {
    if (!shell) return;
    if (shell->bookmarks_this_book && !shell->current.id.empty()) {
        shell->bookmarks.erase(
            std::remove_if(shell->bookmarks.begin(), shell->bookmarks.end(),
                           [&](const az::data::Bookmark& bm) {
                               return bm.library_item_id != shell->current.id;
                           }),
            shell->bookmarks.end());
    }
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    for (const auto& bookmark : shell->bookmarks) {
        shell->overlay_lines.push_back(bookmark.title.empty() ? "Bookmark" : bookmark.title);
        shell->overlay_details.push_back(clock(bookmark.time));
    }
    shell->overlay_title = shell->bookmarks_this_book ? "Bookmarks (This Book)" : "Bookmarks (All)";
    shell->overlay = Overlay::Bookmarks;
    shell->overlay_row = 0;
}

bool open_bookmarks(Shell* shell) {
    if (!shell) return false;
    std::string err;
    if (shell->bookmarks_this_book && !shell->current.id.empty()) {
        if (!shell->client.get_bookmarks(shell->current.id, &shell->bookmarks, &err)) {
            shell->status = err.empty() ? "Cannot load bookmarks" : err;
            return false;
        }
    } else {
        if (!shell->client.list_bookmarks(&shell->bookmarks, &err)) {
            shell->status = err.empty() ? "Cannot load bookmarks" : err;
            return false;
        }
    }
    populate_bookmarks_overlay(shell);
    return true;
}

bool open_notes(Shell* shell) {
    if (!shell) return false;
    az::data::NoteStore store;
    std::string err;
    if (!store.load(&shell->notes, &err)) {
        shell->status = err.empty() ? "Cannot load notes" : err;
        return false;
    }
    if (shell->notes_this_book && !shell->current.id.empty()) {
        shell->notes.erase(
            std::remove_if(shell->notes.begin(), shell->notes.end(),
                           [&](const az::data::Note& n) { return n.item_id != shell->current.id; }),
            shell->notes.end());
    }
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    for (const auto& note : shell->notes) {
        shell->overlay_lines.push_back(note.text);
        shell->overlay_details.push_back(
            (note.is_quote ? "quote " : "note ") + clock(note.time));
    }
    shell->overlay_title = shell->notes_this_book ? "Notes & Quotes (Book)" : "Notes & Quotes (All)";
    shell->overlay = Overlay::Notes;
    shell->overlay_row = 0;
    return true;
}

bool open_achievements(Shell* shell) {
    if (!shell) return false;
    az::data::AchievementInputs inputs;
    inputs.books_finished = 0;
    inputs.books_added = static_cast<int>(shell->all_books.size());
    inputs.hours_listened = shell->stats_total / 3600.0;
    inputs.active_days = shell->listening_summary.active_days;
    inputs.current_streak = shell->listening_summary.current_streak;
    inputs.longest_streak = shell->listening_summary.longest_streak;
    inputs.notes = static_cast<int>(shell->notes.size());
    std::vector<std::string> genres;
    std::vector<std::string> languages;
    for (const auto& book : shell->all_books) {
        if (book.finished) ++inputs.books_finished;
        if (book.duration >= 10 * 3600.0) ++inputs.long_books;
        for (const auto& genre : book.genres) genres.push_back(genre);
        if (!book.language.empty()) languages.push_back(book.language);
    }
    inputs.genres = std::move(genres);
    inputs.languages = std::move(languages);
    shell->achievements = az::data::compute_achievements(inputs);
    shell->achievements_earned = az::data::achievements_earned(shell->achievements);

    int total_tiers = 0;
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    for (const auto& set : shell->achievements) {
        total_tiers += static_cast<int>(set.tiers.size());
        if (shell->achievements_category_filter >= 0 &&
            static_cast<int>(set.category) != shell->achievements_category_filter) {
            continue;
        }
        for (const auto& tier : set.tiers) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%s %s (%s)", tier.earned ? "[*]" : "[ ]",
                          tier.name.c_str(), rarity_name(tier.rarity));
            shell->overlay_lines.push_back(buf);
            char note[64];
            std::snprintf(note, sizeof(note), "%s %.0f/%.0f", category_name(set.category),
                          std::min(tier.progress, tier.threshold), tier.threshold);
            shell->overlay_details.push_back(note);
        }
    }
    const char* filter_label = "All";
    switch (shell->achievements_category_filter) {
        case 0: filter_label = "Reading"; break;
        case 1: filter_label = "Library"; break;
        case 2: filter_label = "Explore"; break;
        case 3: filter_label = "Dedication"; break;
        default: break;
    }
    char title[64];
    std::snprintf(title, sizeof(title), "Badges %d/%d  [%s]", shell->achievements_earned,
                  total_tiers, filter_label);
    shell->overlay_title = title;
    shell->overlay = Overlay::Achievements;
    shell->overlay_row = 0;
    return true;
}

bool open_downloads(Shell* shell) {
    if (!shell) return false;
    shell->downloads.clear();
    if (shell->downloader) shell->downloads = shell->downloader->entries();
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    for (const auto& entry : shell->downloads) {
        shell->overlay_lines.push_back(entry.title.empty() ? entry.item_id : entry.title);
        const char* state = download_state_name(entry.state);
        if (entry.state == az::data::DownloadState::Transferring) {
            char buf[48];
            if (entry.bytes_total > 0) {
                const int pct = static_cast<int>((entry.bytes_done * 100ULL) / entry.bytes_total);
                std::snprintf(buf, sizeof(buf), "%s %d%%", state, pct);
            } else {
                std::snprintf(buf, sizeof(buf), "%s %s", state, bytes(entry.bytes_done).c_str());
            }
            shell->overlay_details.emplace_back(buf);
        } else if (entry.state == az::data::DownloadState::Ready && entry.bytes_total > 0) {
            shell->overlay_details.emplace_back(std::string(state) + " " + bytes(entry.bytes_total));
        } else {
            shell->overlay_details.emplace_back(state);
        }
    }
    const bool already_open = (shell->overlay == Overlay::Downloads);
    shell->overlay_title = "Downloads (" + std::to_string(shell->downloads.size()) + ")";
    shell->overlay = Overlay::Downloads;
    if (!already_open) {
        shell->overlay_row = 0;
    } else if (shell->overlay_row >= static_cast<int>(shell->overlay_lines.size())) {
        shell->overlay_row = std::max(0, static_cast<int>(shell->overlay_lines.size()) - 1);
    }
    return true;
}

}  // namespace az::app
