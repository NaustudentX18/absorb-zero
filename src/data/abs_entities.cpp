// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "abs_entities.h"

namespace az::data {
namespace {

std::string str_member(const JsonValue& obj, const char* key, const std::string& def = "") {
    const JsonValue* m = obj.member(key);
    return m ? m->as_string(def) : def;
}

double num_member(const JsonValue& obj, const char* key, double def = 0) {
    const JsonValue* m = obj.member(key);
    return m ? m->as_double(def) : def;
}

}  // namespace

void parse_authors(const JsonValue& v, std::vector<Author>* out) {
    if (!out) return;
    const JsonValue* arr = v.member("authors");
    if (!arr || !arr->is_array()) return;
    for (size_t i = 0; i < arr->size(); ++i) {
        const JsonValue& item = arr->at(i);
        Author a;
        a.id = str_member(item, "id");
        a.name = str_member(item, "name");
        a.book_count = static_cast<int>(num_member(item, "numBooks"));
        out->push_back(std::move(a));
    }
}

void parse_series(const JsonValue& v, std::vector<Series>* out) {
    if (!out) return;
    const JsonValue* arr = v.member("results");
    if (!arr || !arr->is_array()) return;
    for (size_t i = 0; i < arr->size(); ++i) {
        const JsonValue& item = arr->at(i);
        Series s;
        s.id = str_member(item, "id");
        s.name = str_member(item, "name");
        const JsonValue* books = item.member("books");
        if (books && books->is_array()) s.book_count = static_cast<int>(books->size());
        out->push_back(std::move(s));
    }
}

void parse_collections(const JsonValue& v, std::vector<Collection>* out) {
    if (!out) return;
    const JsonValue* arr = v.member("results");
    if (!arr || !arr->is_array()) return;
    for (size_t i = 0; i < arr->size(); ++i) {
        const JsonValue& item = arr->at(i);
        Collection c;
        c.id = str_member(item, "id");
        c.name = str_member(item, "name");
        out->push_back(std::move(c));
    }
}

void parse_bookmarks(const JsonValue& v, std::vector<Bookmark>* out) {
    if (!out) return;
    const JsonValue* arr = v.is_array() ? &v : v.member("bookmarks");
    if (!arr || !arr->is_array()) return;
    for (size_t i = 0; i < arr->size(); ++i) {
        const JsonValue& item = arr->at(i);
        Bookmark bm;
        bm.id = str_member(item, "id");
        bm.library_item_id = str_member(item, "libraryItemId");
        bm.title = str_member(item, "title");
        bm.time = num_member(item, "time");
        bm.note = str_member(item, "note");
        out->push_back(std::move(bm));
    }
}

Book book_from_library_item(const JsonValue& item) {
    Book b;
    b.id = str_member(item, "id");
    b.library_id = str_member(item, "libraryId");
    const JsonValue* media = item.member("media");
    if (!media) {
        // Some library items carry no media payload; leave the title empty
        // rather than inventing one.
        return b;
    }
    b.duration = num_member(*media, "duration");
    b.chapter_count = static_cast<int>(num_member(*media, "numChapters"));
    const JsonValue* meta = media->member("metadata");
    if (!meta) return b;
    b.title = str_member(*meta, "title", "Untitled");
    b.subtitle = str_member(*meta, "subtitle");
    b.author = str_member(*meta, "authorName");
    b.series = str_member(*meta, "seriesName");
    b.narrator = str_member(*meta, "narratorName");
    b.description = str_member(*meta, "description");
    b.publisher = str_member(*meta, "publisher");
    b.language = str_member(*meta, "language");
    b.year = static_cast<int>(num_member(*meta, "publishedYear"));
    if (const JsonValue* genres = meta->member("genres"); genres && genres->is_array()) {
        for (size_t i = 0; i < genres->size(); ++i) b.genres.push_back(genres->at(i).as_string());
    }
    if (const JsonValue* chapters = media->member("chapters"); chapters && chapters->is_array()) {
        for (size_t i = 0; i < chapters->size(); ++i) {
            Chapter ch;
            ch.start = num_member(chapters->at(i), "start");
            ch.end = num_member(chapters->at(i), "end");
            ch.title = str_member(chapters->at(i), "title");
            b.chapters.push_back(std::move(ch));
        }
        if (b.chapter_count == 0) b.chapter_count = static_cast<int>(b.chapters.size());
    }
    return b;
}

}  // namespace az::data
