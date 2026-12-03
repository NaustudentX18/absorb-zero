// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "base64.h"

namespace az::data {
namespace {

const char kAlphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

}  // namespace

std::string base64_encode(const std::string& raw) {
    std::string out;
    out.reserve(((raw.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= raw.size()) {
        const unsigned int a = static_cast<unsigned char>(raw[i]);
        const unsigned int b = static_cast<unsigned char>(raw[i + 1]);
        const unsigned int c = static_cast<unsigned char>(raw[i + 2]);
        out.push_back(kAlphabet[(a >> 2) & 0x3F]);
        out.push_back(kAlphabet[((a & 0x03) << 4) | ((b >> 4) & 0x0F)]);
        out.push_back(kAlphabet[((b & 0x0F) << 2) | ((c >> 6) & 0x03)]);
        out.push_back(kAlphabet[c & 0x3F]);
        i += 3;
    }
    const size_t rest = raw.size() - i;
    if (rest == 1) {
        const unsigned int a = static_cast<unsigned char>(raw[i]);
        out.push_back(kAlphabet[(a >> 2) & 0x3F]);
        out.push_back(kAlphabet[(a & 0x03) << 4]);
        out.push_back('=');
        out.push_back('=');
    } else if (rest == 2) {
        const unsigned int a = static_cast<unsigned char>(raw[i]);
        const unsigned int b = static_cast<unsigned char>(raw[i + 1]);
        out.push_back(kAlphabet[(a >> 2) & 0x3F]);
        out.push_back(kAlphabet[((a & 0x03) << 4) | ((b >> 4) & 0x0F)]);
        out.push_back(kAlphabet[(b & 0x0F) << 2]);
        out.push_back('=');
    }
    return out;
}

}  // namespace az::data
