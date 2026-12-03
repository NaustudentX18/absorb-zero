// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "data/base64.h"

#include <cassert>
#include <iostream>
#include <string>

int main() {
    using az::data::base64_encode;

    // RFC 4648 section 10 test vectors.
    assert(base64_encode("") == "");
    assert(base64_encode("f") == "Zg==");
    assert(base64_encode("fo") == "Zm8=");
    assert(base64_encode("foo") == "Zm9v");
    assert(base64_encode("foob") == "Zm9vYg==");
    assert(base64_encode("fooba") == "Zm9vYmE=");
    assert(base64_encode("foobar") == "Zm9vYmFy");

    // Binary payloads: every byte value must survive encoding unchanged.
    assert(base64_encode("Man") == "TWFu");
    assert(base64_encode(std::string("\x00\xff\xfe", 3)) == "AP/+");
    assert(base64_encode(std::string("\x01\x02\x03\x04\x05", 5)) == "AQIDBAU=");

    // Length is always a multiple of four, with padding only for a remainder.
    assert(base64_encode(std::string(10, '\x7f')).size() == 16);
    assert(base64_encode(std::string(12, '\x7f')).size() == 16);

    std::cout << "PASS test_base64" << std::endl;
    return 0;
}
