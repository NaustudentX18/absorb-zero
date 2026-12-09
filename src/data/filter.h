#pragma once

#include "models.h"

#include <algorithm>
#include <string>
#include <vector>

namespace az::data {

struct FilterState {
    bool show_finished = true;
    bool finished_only = false;
    bool in_progress_only = false;
    std::string author;
    std::string series;
    std::string sort_key = "title";
    bool sort_descending = false;
};

inline std::vector<Book> apply_filter(const std::vector<Book>& books, const FilterState& filter) {
    std::vector<Book> out;
    out.reserve(books.size());
    for (const auto& book : books) {
        if (!filter.show_finished && book.finished) continue;
        if (filter.finished_only && !book.finished) continue;
        if (filter.in_progress_only && (book.finished || book.progress_seconds <= 0)) continue;
        if (!filter.author.empty() && book.author != filter.author) continue;
        if (!filter.series.empty() && book.series != filter.series) continue;
        out.push_back(book);
    }
    std::stable_sort(out.begin(), out.end(), [&](const Book& a, const Book& b) {
        int cmp = 0;
        if (filter.sort_key == "author") cmp = a.author.compare(b.author);
        else if (filter.sort_key == "duration")
            cmp = (a.duration < b.duration) ? -1 : (a.duration > b.duration);
        else
            cmp = a.title.compare(b.title);
        return filter.sort_descending ? cmp > 0 : cmp < 0;
    });
    return out;
}

}  // namespace az::data
