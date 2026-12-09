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

// A bookmark's position as m:ss.
std::string clock(double seconds) {
    const int total = static_cast<int>(seconds);
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%d:%02d", total / 60, total % 60);
    return buf;
}

// A number of bytes as a short human string.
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

// The rarity of a badge, as the word Absorb uses.
const char* rarity_name(az::data::AchievementRarity rarity) {
    switch (rarity) {
        case az::data::AchievementRarity::Rare: return "Rare";
        case az::data::AchievementRarity::Epic: return "Epic";
        case az::data::AchievementRarity::Legendary: return "Legendary";
        case az::data::AchievementRarity::Common:
        default: return "Common";
    }
}

// The category of a badge set, as the word Absorb uses.
const char* category_name(az::data::AchievementCategory category) {
    switch (category) {
        case az::data::AchievementCategory::Library: return "Library";
        case az::data::AchievementCategory::Exploration: return "Exploration";
        case az::data::AchievementCategory::Dedication: return "Dedication";
        case az::data::AchievementCategory::Devices: return "Devices";
        case az::data::AchievementCategory::Reading:
        default: return "Reading";
    }
}

// The state of a download, as a short word.
const char* download_state_name(az::data::DownloadState state) {
    switch (state) {
        case az::data::DownloadState::Queued: return "Queued";
        case az::data::DownloadState::Transcoding: return "Transcoding";
        case az::data::DownloadState::Transferring: return "Downloading";
        case az::data::DownloadState::Ready: return "Ready";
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
        shell->overlay_details.push_back(book.author);
    }
    shell->overlay_title = "Queue";
    shell->overlay = Overlay::Queue;
    shell->overlay_row = 0;
    return true;
}

bool open_bookmarks(Shell* shell) {
    if (!shell) return false;
    std::string err;
    if (!shell->client.list_bookmarks(&shell->bookmarks, &err)) {
        shell->status = err.empty() ? "Cannot load bookmarks" : err;
        return false;
    }
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    for (const auto& bookmark : shell->bookmarks) {
        shell->overlay_lines.push_back(bookmark.title);
        shell->overlay_details.push_back(clock(bookmark.time));
    }
    shell->overlay_title = "Bookmarks";
    shell->overlay = Overlay::Bookmarks;
    shell->overlay_row = 0;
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
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    for (const auto& note : shell->notes) {
        shell->overlay_lines.push_back(note.text);
        shell->overlay_details.push_back(note.is_quote ? "quote" : clock(note.time));
    }
    shell->overlay_title = "Notes and quotes";
    shell->overlay = Overlay::Notes;
    shell->overlay_row = 0;
    return true;
}

bool open_achievements(Shell* shell) {
    if (!shell) return false;
    // The badge catalogue is computed from the user's own listening data.
    az::data::AchievementInputs inputs;
    inputs.books_finished = 0;
    inputs.books_added = static_cast<int>(shell->all_books.size());
    inputs.hours_listened = shell->stats_total / 3600.0;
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

    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    for (const auto& set : shell->achievements) {
        for (const auto& tier : set.tiers) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%s  %s", tier.name.c_str(), rarity_name(tier.rarity));
            shell->overlay_lines.push_back(buf);
            char note[48];
            std::snprintf(note, sizeof(note), "%s  %.0f/%.0f", category_name(set.category),
                          tier.progress, tier.threshold);
            shell->overlay_details.push_back(note);
        }
    }
    char title[64];
    std::snprintf(title, sizeof(title), "Achievements  %d/%zu", shell->achievements_earned,
                  shell->achievements.size());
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
            std::snprintf(buf, sizeof(buf), "%s %s", state, bytes(entry.bytes_done).c_str());
            shell->overlay_details.emplace_back(buf);
        } else {
            shell->overlay_details.emplace_back(state);
        }
    }
    const bool already_open = (shell->overlay == Overlay::Downloads);
    shell->overlay_title = "Downloads";
    shell->overlay = Overlay::Downloads;
    if (!already_open) {
        shell->overlay_row = 0;
    } else if (shell->overlay_row >= static_cast<int>(shell->overlay_lines.size())) {
        shell->overlay_row = std::max(0, static_cast<int>(shell->overlay_lines.size()) - 1);
    }
    return true;
}

}  // namespace az::app
