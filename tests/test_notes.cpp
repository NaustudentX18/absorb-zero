// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Host test for the local notes/quotes store.
//
// The store is exercised against a temporary file under /tmp, never against
// the real home directory.

#include "data/notes.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

using az::data::Note;
using az::data::NoteStore;

namespace {

std::string temp_path() {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "/tmp/az_test_notes_%d.json", static_cast<int>(getpid()));
    return buf;
}

}  // namespace

int main() {
    const std::string path = temp_path();
    std::remove(path.c_str());

    // A missing file loads as an empty list without an error.
    {
        NoteStore store(path);
        std::vector<Note> notes;
        std::string error = "unset";
        assert(store.load(&notes, &error));
        assert(notes.empty());
        assert(error.empty());
    }

    // A saved note round-trips exactly: text, quote flag and time.
    {
        NoteStore store(path);
        Note note;
        note.item_id = "book-1";
        note.time = 123.5;
        note.text = "a \"quoted\" remark\nwith a newline and a backslash \\";
        note.is_quote = true;
        std::string error;
        assert(store.add(note, &error));
        assert(error.empty());

        std::vector<Note> loaded;
        assert(store.load(&loaded, &error));
        assert(loaded.size() == 1);
        assert(loaded[0].item_id == "book-1");
        assert(loaded[0].time == 123.5);
        assert(loaded[0].text == note.text);
        assert(loaded[0].is_quote == true);
        assert(!loaded[0].id.empty());
        assert(!loaded[0].created_at.empty());
    }

    // add() fills in the id and the creation time, and keeps the given ones.
    {
        NoteStore store(path);
        Note note;
        note.id = "fixed-id";
        note.item_id = "book-1";
        note.time = 10;
        note.text = "second";
        note.created_at = "2026-01-02T03:04:05";
        std::string error;
        assert(store.add(note, &error));

        std::vector<Note> loaded;
        assert(store.load(&loaded, &error));
        assert(loaded.size() == 2);
        bool found = false;
        for (const Note& n : loaded) {
            if (n.id == "fixed-id") {
                found = true;
                assert(n.created_at == "2026-01-02T03:04:05");
                assert(n.is_quote == false);
            }
        }
        assert(found);
    }

    // for_item() returns one book's notes ordered by time.
    {
        NoteStore store(path);
        Note note;
        note.item_id = "book-2";
        note.time = 42.25;
        note.text = "other book";
        std::string error;
        assert(store.add(note, &error));

        const std::vector<Note> for_book_1 = store.for_item("book-1");
        assert(for_book_1.size() == 2);
        assert(for_book_1[0].time <= for_book_1[1].time);

        const std::vector<Note> for_book_2 = store.for_item("book-2");
        assert(for_book_2.size() == 1);
        assert(for_book_2[0].text == "other book");

        assert(store.for_item("book-3").empty());
    }

    // remove() drops one note and reports a missing id.
    {
        NoteStore store(path);
        std::string error;
        assert(store.remove("fixed-id", &error));
        assert(error.empty());

        std::vector<Note> loaded;
        assert(store.load(&loaded, &error));
        assert(loaded.size() == 2);

        error.clear();
        assert(!store.remove("fixed-id", &error));
        assert(!error.empty());
    }

    // A malformed file is an error and yields no notes.
    {
        {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out << "{ not an array";
        }
        NoteStore store(path);
        std::vector<Note> loaded;
        std::string error;
        assert(!store.load(&loaded, &error));
        assert(!error.empty());
        assert(loaded.empty());
    }

    // save() replaces the whole file.
    {
        NoteStore store(path);
        std::vector<Note> notes;
        Note note;
        note.id = "only";
        note.item_id = "book-9";
        note.time = 1;
        note.text = "kept";
        notes.push_back(note);
        std::string error;
        assert(store.save(notes, &error));

        std::vector<Note> loaded;
        assert(store.load(&loaded, &error));
        assert(loaded.size() == 1);
        assert(loaded[0].id == "only");
        assert(loaded[0].text == "kept");
    }

    std::remove(path.c_str());

    std::printf("PASS test_notes\n");
    return 0;
}
