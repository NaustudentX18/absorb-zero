// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sha256.h"

#include <cstring>

namespace az::data {
namespace {

// The round constants are the first 32 bits of the fractional parts of the
// cube roots of the first 64 primes (FIPS 180-4, section 4.2.2).
constexpr uint32_t kRoundConstants[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u,
    0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu,
    0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu,
    0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u,
    0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u,
    0xc67178f2u,
};

constexpr uint32_t kInitialState[8] = {
    0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
};

inline uint32_t rotr(uint32_t value, int bits) {
    return (value >> bits) | (value << (32 - bits));
}

}  // namespace

Sha256::Sha256() : bit_length_(0), buffer_len_(0) {
    std::memcpy(state_, kInitialState, sizeof(state_));
    std::memset(buffer_, 0, sizeof(buffer_));
}

void Sha256::transform(const unsigned char* block) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
               (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
               static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = state_[0];
    uint32_t b = state_[1];
    uint32_t c = state_[2];
    uint32_t d = state_[3];
    uint32_t e = state_[4];
    uint32_t f = state_[5];
    uint32_t g = state_[6];
    uint32_t h = state_[7];

    for (int i = 0; i < 64; ++i) {
        const uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const uint32_t ch = (e & f) ^ (~e & g);
        const uint32_t temp1 = h + s1 + ch + kRoundConstants[i] + w[i];
        const uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t temp2 = s0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void Sha256::update(const void* data, size_t length) {
    if (data == nullptr || length == 0) return;
    const unsigned char* bytes = static_cast<const unsigned char*>(data);

    bit_length_ += static_cast<uint64_t>(length) * 8u;

    size_t offset = 0;
    if (buffer_len_ > 0) {
        const size_t take = (64 - buffer_len_) < length ? (64 - buffer_len_) : length;
        std::memcpy(buffer_ + buffer_len_, bytes, take);
        buffer_len_ += take;
        offset += take;
        if (buffer_len_ < 64) return;
        transform(buffer_);
        buffer_len_ = 0;
    }

    while (offset + 64 <= length) {
        transform(bytes + offset);
        offset += 64;
    }

    if (offset < length) {
        buffer_len_ = length - offset;
        std::memcpy(buffer_, bytes + offset, buffer_len_);
    }
}

std::string Sha256::hex_digest() const {
    // Finalisation is destructive in the reference algorithm, so it runs on a
    // copy: hex_digest() is const and may be called at any time.
    Sha256 copy = *this;

    const uint64_t total_bits = copy.bit_length_;

    unsigned char pad[128];
    std::memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    // Pad to 56 bytes modulo 64, then append the 64-bit big-endian length.
    const size_t pad_len = (copy.buffer_len_ < 56) ? (56 - copy.buffer_len_) : (120 - copy.buffer_len_);
    copy.update(pad, pad_len);
    copy.bit_length_ = total_bits;  // padding is not message data

    unsigned char length_bytes[8];
    for (int i = 0; i < 8; ++i) {
        length_bytes[i] = static_cast<unsigned char>((total_bits >> (56 - 8 * i)) & 0xffu);
    }
    copy.update(length_bytes, sizeof(length_bytes));

    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (int i = 0; i < 8; ++i) {
        for (int b = 3; b >= 0; --b) {
            const unsigned char byte = static_cast<unsigned char>((copy.state_[i] >> (8 * b)) & 0xffu);
            out.push_back(kHex[byte >> 4]);
            out.push_back(kHex[byte & 0x0fu]);
        }
    }
    return out;
}

std::string sha256_hex(const std::string& data) {
    Sha256 hasher;
    hasher.update(data.data(), data.size());
    return hasher.hex_digest();
}

}  // namespace az::data
