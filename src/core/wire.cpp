// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/wire.hpp"

namespace dcdu::wire {
namespace {

void put_u16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}

void put_u32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}

uint16_t get_u16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

uint32_t get_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

}  // namespace

std::array<uint8_t, kHeaderSize> pack(const Header& header) {
    std::array<uint8_t, kHeaderSize> out{};
    put_u32(&out[0], kMagic);
    out[4] = kVersion;
    out[5] = static_cast<uint8_t>(header.type);
    put_u32(&out[6], header.seq);
    put_u16(&out[10], header.width);
    put_u16(&out[12], header.height);
    put_u32(&out[14], header.payload_len);
    return out;
}

std::variant<Header, ParseError> parse(const uint8_t* bytes) {
    if (get_u32(&bytes[0]) != kMagic) return ParseError::BadMagic;
    if (bytes[4] != kVersion) return ParseError::BadVersion;
    return Header{static_cast<Type>(bytes[5]), get_u32(&bytes[6]), get_u16(&bytes[10]),
                  get_u16(&bytes[12]), get_u32(&bytes[14])};
}

}  // namespace dcdu::wire
