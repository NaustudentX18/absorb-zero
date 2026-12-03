// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "data/abs_entities.h"
#include "data/json.h"

#include <cassert>
#include <iostream>
#include <string>

using az::data::Author;
using az::data::Book;
using az::data::Bookmark;
using az::data::Collection;
using az::data::JsonValue;
using az::data::Series;

namespace {

JsonValue parse(const std::string& text) {
    JsonValue v;
    std::string error;
    const bool ok = az::data::json_parse(text, &v, &error);
    assert(ok);
    return v;
}

}  // namespace

int main() {
    // --- authors ---------------------------------------------------------
    {
        const JsonValue v = parse(R"({
            "authors": [
                {"id": "a1", "name": "Ursula K. Le Guin", "numBooks": 12},
                {"id": "a2", "name": "No Count"}
            ]
        })");
        std::vector<Author> authors;
        az::data::parse_authors(v, &authors);
        assert(authors.size() == 2);
        assert(authors[0].id == "a1");
        assert(authors[0].name == "Ursula K. Le Guin");
        assert(authors[0].book_count == 12);
        assert(authors[1].id == "a2");
        assert(authors[1].book_count == 0);
    }

    // --- series ----------------------------------------------------------
    {
        const JsonValue v = parse(R"({
            "results": [
                {"id": "s1", "name": "Earthsea", "books": [{"id": "b1"}, {"id": "b2"}]},
                {"id": "s2", "name": "Hainish Cycle", "books": []}
            ],
            "total": 2
        })");
        std::vector<Series> series;
        az::data::parse_series(v, &series);
        assert(series.size() == 2);
        assert(series[0].id == "s1");
        assert(series[0].name == "Earthsea");
        assert(series[0].book_count == 2);
        assert(series[1].id == "s2");
        assert(series[1].book_count == 0);
    }

    // --- collections -----------------------------------------------------
    {
        const JsonValue v = parse(R"({
            "results": [
                {"id": "c1", "name": "Sci-Fi", "books": [{"id": "b1"}]},
                {"id": "c2", "name": "Long Reads"}
            ],
            "total": 2
        })");
        std::vector<Collection> collections;
        az::data::parse_collections(v, &collections);
        assert(collections.size() == 2);
        assert(collections[0].id == "c1");
        assert(collections[0].name == "Sci-Fi");
        assert(collections[1].id == "c2");
        assert(collections[1].name == "Long Reads");
    }

    // --- bookmarks -------------------------------------------------------
    {
        const JsonValue v = parse(R"({
            "bookmarks": [
                {"id": "bm1", "libraryItemId": "li1", "title": "Part 1", "time": 12.5,
                 "note": "note text"}
            ]
        })");
        std::vector<Bookmark> bookmarks;
        az::data::parse_bookmarks(v, &bookmarks);
        assert(bookmarks.size() == 1);
        assert(bookmarks[0].id == "bm1");
        assert(bookmarks[0].library_item_id == "li1");
        assert(bookmarks[0].title == "Part 1");
        assert(bookmarks[0].time > 12.4 && bookmarks[0].time < 12.6);
        assert(bookmarks[0].note == "note text");
    }

    // --- library item -> Book --------------------------------------------
    {
        const JsonValue v = parse(R"({
            "id": "li1",
            "libraryId": "lib1",
            "mediaType": "book",
            "media": {
                "id": "m1",
                "duration": 3600.5,
                "numChapters": 2,
                "metadata": {
                    "title": "A Wizard of Earthsea",
                    "subtitle": "The First Book",
                    "authorName": "Ursula K. Le Guin",
                    "seriesName": "Earthsea",
                    "narratorName": "A Narrator",
                    "description": "A boy learns magic.",
                    "publisher": "Parnassus",
                    "language": "English",
                    "publishedYear": 1968,
                    "genres": ["Fantasy", "Adventure"]
                },
                "chapters": [
                    {"start": 0, "end": 1800.25, "title": "Chapter 1"},
                    {"start": 1800.25, "end": 3600.5, "title": "Chapter 2"}
                ]
            }
        })");
        const Book b = az::data::book_from_library_item(v);
        assert(b.id == "li1");
        assert(b.library_id == "lib1");
        assert(b.title == "A Wizard of Earthsea");
        assert(b.subtitle == "The First Book");
        assert(b.author == "Ursula K. Le Guin");
        assert(b.series == "Earthsea");
        assert(b.narrator == "A Narrator");
        assert(b.description == "A boy learns magic.");
        assert(b.publisher == "Parnassus");
        assert(b.language == "English");
        assert(b.year == 1968);
        assert(b.duration > 3600.4 && b.duration < 3600.6);
        assert(b.chapter_count == 2);
        assert(b.genres.size() == 2);
        assert(b.genres[0] == "Fantasy");
        assert(b.genres[1] == "Adventure");
        assert(b.chapters.size() == 2);
        assert(b.chapters[0].start == 0);
        assert(b.chapters[0].end > 1800.2 && b.chapters[0].end < 1800.3);
        assert(b.chapters[0].title == "Chapter 1");
        assert(b.chapters[1].start > 1800.2 && b.chapters[1].start < 1800.3);
        assert(b.chapters[1].end > 3600.4 && b.chapters[1].end < 3600.6);
        assert(b.chapters[1].title == "Chapter 2");
    }

    // --- library item without media -------------------------------------
    {
        const JsonValue v = parse(R"({"id": "li2", "libraryId": "lib1"})");
        const Book b = az::data::book_from_library_item(v);
        assert(b.id == "li2");
        assert(b.library_id == "lib1");
        assert(b.title.empty());
        assert(b.chapters.empty());
        assert(b.chapter_count == 0);
    }

    // --- missing arrays leave the output untouched ------------------------
    {
        const JsonValue v = parse(R"({"total": 0})");
        std::vector<Author> authors;
        az::data::parse_authors(v, &authors);
        assert(authors.empty());
        std::vector<Series> series;
        az::data::parse_series(v, &series);
        assert(series.empty());
        std::vector<Collection> collections;
        az::data::parse_collections(v, &collections);
        assert(collections.empty());
        std::vector<Bookmark> bookmarks;
        az::data::parse_bookmarks(v, &bookmarks);
        assert(bookmarks.empty());
    }

    std::cout << "PASS test_abs_entities" << std::endl;
    return 0;
}
