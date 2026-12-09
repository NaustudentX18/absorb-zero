// SPDX-FileCopyrightText: 2026 ShelfCast contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

namespace sc::data {

// Encodes raw bytes as standard base64 (RFC 4648 section 4): the "A-Za-z0-9+/"
// alphabet with '=' padding. Used to build Audiobookshelf filter expressions,
// which carry the base64 of a library entity id.
std::string base64_encode(const std::string& raw);

}  // namespace sc::data
