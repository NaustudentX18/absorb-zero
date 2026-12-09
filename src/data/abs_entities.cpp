// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "abs_entities.h"

#include <cstdlib>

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

int year_member(const JsonValue& obj, const char* key) {
    const JsonValue* m = obj.member(key);
    if (!m) return 0;
    if (m->type() == JsonValue::Type::Number) return static_cast<int>(m->as_double(0));
    if (m->type() == JsonValue::Type::String) return std::atoi(m->as_string().c_str());
    return 0;
}

std::string strip_html(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    bool in_tag = false;
    bool prev_space = false;
    for (size_t i = 0; i < input.size(); ++i) {
        const char c = input[i];
        if (c == '<') {
            in_tag = true;
            if (!out.empty() && !prev_space) {
                out.push_back(' ');
                prev_space = true;
            }
            continue;
        }
        if (in_tag) {
            if (c == '>') in_tag = false;
            continue;
        }
        if (c == '&') {
            if (input.compare(i, 5, "&amp;") == 0) { out.push_back('&'); i += 4; prev_space = false; continue; }
            if (input.compare(i, 4, "&lt;") == 0) { out.push_back('<'); i += 3; prev_space = false; continue; }
            if (input.compare(i, 4, "&gt;") == 0) { out.push_back('>'); i += 3; prev_space = false; continue; }
            if (input.compare(i, 6, "&quot;") == 0) { out.push_back('"'); i += 5; prev_space = false; continue; }
            if (input.compare(i, 5, "&#39;") == 0 || input.compare(i, 6, "&apos;") == 0) {
                out.push_back('\'');
                i += (input[i + 1] == '#') ? 4 : 5;
                prev_space = false;
                continue;
            }
            if (input.compare(i, 6, "&nbsp;") == 0) {
                if (!prev_space) { out.push_back(' '); prev_space = true; }
                i += 5;
                continue;
            }
        }
        if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
            if (!out.empty() && !prev_space) {
                out.push_back(' ');
                prev_space = true;
            }
        } else {
            out.push_back(c);
            prev_space = false;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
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
    if (const JsonValue* authors = meta->member("authors"); authors && authors->is_array() && authors->size() > 0) {
        b.author_id = str_member(authors->at(0), "id");
        if (b.author.empty()) b.author = str_member(authors->at(0), "name");
    }
    b.series = str_member(*meta, "seriesName");
    if (const JsonValue* series = meta->member("series"); series && series->is_array() && series->size() > 0) {
        b.series_id = str_member(series->at(0), "id");
        if (b.series.empty()) b.series = str_member(series->at(0), "name");
        b.series_sequence = str_member(series->at(0), "sequence");
    }
    b.narrator = str_member(*meta, "narratorName");
    const std::string plain_desc = str_member(*meta, "descriptionPlain");
    b.description = !plain_desc.empty() ? strip_html(plain_desc) : strip_html(str_member(*meta, "description"));
    b.publisher = str_member(*meta, "publisher");
    b.language = str_member(*meta, "language");
    b.year = year_member(*meta, "publishedYear");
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
