// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

namespace az::data {

// Encodes raw bytes as standard base64 (RFC 4648 section 4): the "A-Za-z0-9+/"
// alphabet with '=' padding. Used to build Audiobookshelf filter expressions,
// which carry the base64 of a library entity id.
std::string base64_encode(const std::string& raw);

}  // namespace az::data
