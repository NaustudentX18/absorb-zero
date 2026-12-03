// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace az::data {

// A streaming SHA-256 digest (FIPS 180-4).
//
// The device has no crypto library, so the digest is implemented here. The
// class is fed with update() and the result is read with hex_digest(), which
// never mutates the object: it can be called on a partially fed hash and
// returns the digest of everything fed so far.
class Sha256 {
public:
    Sha256();

    // Absorbs `length` bytes. A null pointer with a zero length is a no-op.
    void update(const void* data, size_t length);

    // The digest of everything fed so far, as 64 lowercase hex characters.
    std::string hex_digest() const;

private:
    void transform(const unsigned char* block);

    uint32_t state_[8];
    uint64_t bit_length_;
    unsigned char buffer_[64];
    size_t buffer_len_;
};

// The SHA-256 of `data` as 64 lowercase hex characters.
std::string sha256_hex(const std::string& data);

}  // namespace az::data
