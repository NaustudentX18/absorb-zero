// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Host test for the SHA-256 implementation against the published FIPS 180-4
// vectors and against the incremental interface.

#include "data/sha256.h"

#include <cassert>
#include <cstdio>
#include <string>

using az::data::Sha256;
using az::data::sha256_hex;

namespace {

void check_digest(const std::string& input, const std::string& expected) {
    const std::string got = sha256_hex(input);
    if (got != expected) {
        std::fprintf(stderr, "sha256 mismatch for %zu bytes: got %s want %s\n", input.size(),
                     got.c_str(), expected.c_str());
        std::abort();
    }
}

}  // namespace

int main() {
    // Published test vectors.
    check_digest("", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    check_digest("abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    check_digest("The quick brown fox jumps over the lazy dog",
                 "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592");
    check_digest("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
                 "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    check_digest(std::string(1000000, 'a'),
                 "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

    // The incremental class must agree with the one-shot helper.
    {
        const std::string message = "The quick brown fox jumps over the lazy dog";
        Sha256 hasher;
        hasher.update(message.data(), 10);
        hasher.update(message.data() + 10, 10);
        hasher.update(message.data() + 20, message.size() - 20);
        assert(hasher.hex_digest() ==
               "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592");
    }

    // A partially fed hash reports the digest of what was fed so far, and
    // hex_digest() does not disturb the running state.
    {
        Sha256 hasher;
        hasher.update("abc", 3);
        assert(hasher.hex_digest() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        assert(hasher.hex_digest() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        hasher.update("def", 3);
        assert(hasher.hex_digest() == sha256_hex("abcdef"));
    }

    // Feeding a byte at a time must give the same digest as one big update.
    {
        const std::string message(1000, 'x');
        Sha256 hasher;
        for (size_t i = 0; i < message.size(); ++i) {
            hasher.update(message.data() + i, 1);
        }
        assert(hasher.hex_digest() == sha256_hex(message));
    }

    // A digest is always 64 lowercase hex characters.
    {
        const std::string digest = sha256_hex("abc");
        assert(digest.size() == 64);
        for (const char c : digest) {
            assert((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
        }
    }

    std::printf("PASS test_sha256\n");
    return 0;
}
