// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "notes.h"

#include "json.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sys/stat.h>

namespace az::data {
namespace {

std::string home_dir() {
    if (const char* home = std::getenv("HOME")) return home;
    return "/tmp";
}

// Creates every missing directory of `path`'s parent chain.
void make_parent_dirs(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return;
    const std::string dir = path.substr(0, slash);
    std::string acc;
    size_t pos = 0;
    while (pos <= dir.size()) {
        const size_t next = dir.find('/', pos);
        const std::string part = dir.substr(pos, next == std::string::npos ? std::string::npos
                                                                           : next - pos);
        if (!part.empty()) {
            if (!acc.empty()) acc += "/";
            acc += part;
            mkdir(acc.c_str(), 0755);
        }
        if (next == std::string::npos) break;
        pos = next + 1;
    }
}

// A double written so that reading it back yields the same value.
std::string format_time(double value) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.17g", value);
    return buf;
}

// A unique-enough note id: the item, the position and a process-wide counter.
std::string make_id(const std::string& item_id, double time) {
    static std::atomic<unsigned long> counter{0};
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.3f", time);
    return item_id + "-" + buf + "-" + std::to_string(counter.fetch_add(1) + 1);
}

// The current local time as "YYYY-MM-DDTHH:MM:SS".
std::string now_iso8601() {
    const std::time_t now = std::time(nullptr);
    std::tm local {};
    localtime_r(&now, &local);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &local);
    return buf;
}

}  // namespace

NoteStore::NoteStore(std::string path) : path_(std::move(path)) {}

std::string NoteStore::default_path() {
    const std::string path = home_dir() + "/.local/share/absorb-zero/notes.json";
    make_parent_dirs(path);
    return path;
}

bool NoteStore::load(std::vector<Note>* out, std::string* error) const {
    if (out) out->clear();
    if (error) error->clear();
    std::ifstream in(path_);
    if (!in) {
        // A missing file simply means there are no notes yet.
        return true;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    JsonValue root;
    std::string parse_error;
    if (!json_parse(text, &root, &parse_error)) {
        if (error) *error = "notes file is malformed: " + parse_error;
        return false;
    }
    if (!root.is_array()) {
        if (error) *error = "notes file is malformed: expected an array";
        return false;
    }
    if (out) {
        out->reserve(root.size());
        for (size_t i = 0; i < root.size(); ++i) {
            const JsonValue& item = root.at(i);
            if (!item.is_object()) {
                if (error) *error = "notes file is malformed: expected an object";
                out->clear();
                return false;
            }
            Note note;
            if (const auto* v = item.member("id")) note.id = v->as_string();
            if (const auto* v = item.member("item_id")) note.item_id = v->as_string();
            if (const auto* v = item.member("time")) note.time = v->as_double();
            if (const auto* v = item.member("text")) note.text = v->as_string();
            if (const auto* v = item.member("is_quote")) note.is_quote = v->as_bool();
            if (const auto* v = item.member("created_at")) note.created_at = v->as_string();
            out->push_back(std::move(note));
        }
    }
    return true;
}

bool NoteStore::save(const std::vector<Note>& notes, std::string* error) const {
    if (error) error->clear();
    make_parent_dirs(path_);
    std::string text = "[";
    for (size_t i = 0; i < notes.size(); ++i) {
        if (i > 0) text += ",";
        const Note& note = notes[i];
        text += "{\"id\":" + json_write_string(note.id);
        text += ",\"item_id\":" + json_write_string(note.item_id);
        text += ",\"time\":" + format_time(note.time);
        text += ",\"text\":" + json_write_string(note.text);
        text += ",\"is_quote\":" + std::string(note.is_quote ? "true" : "false");
        text += ",\"created_at\":" + json_write_string(note.created_at);
        text += "}";
    }
    text += "]\n";

    const std::string tmp = path_ + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            if (error) *error = "cannot write notes file";
            return false;
        }
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (!out) {
            if (error) *error = "cannot write notes file";
            return false;
        }
    }
    if (std::rename(tmp.c_str(), path_.c_str()) != 0) {
        if (error) *error = "cannot replace notes file";
        return false;
    }
    return true;
}

bool NoteStore::add(const Note& note, std::string* error) {
    std::vector<Note> notes;
    if (!load(&notes, error)) return false;
    Note stored = note;
    if (stored.id.empty()) stored.id = make_id(stored.item_id, stored.time);
    if (stored.created_at.empty()) stored.created_at = now_iso8601();
    notes.push_back(stored);
    return save(notes, error);
}

bool NoteStore::remove(const std::string& id, std::string* error) {
    std::vector<Note> notes;
    if (!load(&notes, error)) return false;
    const size_t before = notes.size();
    for (size_t i = 0; i < notes.size(); ++i) {
        if (notes[i].id == id) {
            notes.erase(notes.begin() + static_cast<long>(i));
            break;
        }
    }
    if (notes.size() == before) {
        if (error) *error = "no such note";
        return false;
    }
    return save(notes, error);
}

std::vector<Note> NoteStore::for_item(const std::string& item_id) const {
    std::vector<Note> notes;
    std::string error;
    if (!load(&notes, &error)) return {};
    std::vector<Note> result;
    for (Note& note : notes) {
        if (note.item_id == item_id) result.push_back(std::move(note));
    }
    std::stable_sort(result.begin(), result.end(),
                     [](const Note& a, const Note& b) { return a.time < b.time; });
    return result;
}

}  // namespace az::data
