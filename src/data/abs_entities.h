// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "json.h"
#include "models.h"

#include <string>
#include <vector>

namespace az::data {

// Parsers for Audiobookshelf browse entities. Each function takes a parsed
// JSON document and appends the entities it describes to *out. They never
// touch the network, so they are cheap to unit test.

void parse_authors(const JsonValue& v, std::vector<Author>* out);
void parse_series(const JsonValue& v, std::vector<Series>* out);
void parse_collections(const JsonValue& v, std::vector<Collection>* out);
void parse_bookmarks(const JsonValue& v, std::vector<Bookmark>* out);

// Maps a library item (as returned by /api/libraries/{id}/items and
// /api/collections/{id}) to a Book.
Book book_from_library_item(const JsonValue& item);

}  // namespace az::data
