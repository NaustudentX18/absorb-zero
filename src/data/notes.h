// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <vector>

namespace az::data {

// A note taken while listening to a book.
//
// A note with is_quote set is a highlighted excerpt of the audiobook rather
// than a free-form annotation.
struct Note {
    std::string id;
    std::string item_id;    // book the note belongs to
    double time = 0;        // position in seconds
    std::string text;
    bool is_quote = false;  // a quote is a highlighted excerpt
    std::string created_at; // ISO-8601 local time
};

// A JSON file of notes, stored on the device.
//
// The file holds a JSON array of note objects. It is read and written whole;
// a book rarely carries more than a few dozen notes.
class NoteStore {
public:
    explicit NoteStore(std::string path = default_path());

    // Reads every note. A missing file is not an error: it yields an empty
    // list. A malformed file is an error and leaves *out empty.
    bool load(std::vector<Note>* out, std::string* error) const;

    // Writes every note, replacing the file contents.
    bool save(const std::vector<Note>& notes, std::string* error) const;

    // Appends a note. The id and the creation time are filled in when they
    // are empty. Returns false and sets *error when the file cannot be
    // written.
    bool add(const Note& note, std::string* error);

    // Deletes the note with that id. Returns false when no such note exists.
    bool remove(const std::string& id, std::string* error);

    // The notes of one book, ordered by position.
    std::vector<Note> for_item(const std::string& item_id) const;

    // The default location: $HOME/.local/share/absorb-zero/notes.json
    static std::string default_path();

private:
    std::string path_;
};

}  // namespace az::data
