#pragma once

#include "models.h"

#include <map>
#include <string>
#include <vector>

namespace az::data {

// Persists and restores the playback queue in ~/.local/share/absorb-zero/queue.json.
bool save_queue(const std::vector<Book>& queue);
bool load_queue(std::vector<Book>* out);

// Persists and restores per-book playback speed overrides in
// ~/.local/share/absorb-zero/book_speeds.json.
bool save_book_speeds(const std::map<std::string, double>& speeds);
bool load_book_speeds(std::map<std::string, double>* out);

// Saves full offline metadata sidecar (~/.local/share/absorb-zero/books/<id>/meta.json)
// so offline browsing preserves duration, series, chapters, and progress.
bool save_offline_book_meta(const Book& book);

// Scans ~/.local/share/absorb-zero/books/ for completed offline downloads and
// builds Book records playable without network access.
std::vector<Book> load_offline_books();

}  // namespace az::data
