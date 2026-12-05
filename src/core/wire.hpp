// SPDX-License-Identifier: GPL-3.0-or-later
// XTE-DCDU TCP wire protocol, as implemented by the JC3248W535C firmware in
// plugin-xte-dcdu. 18-byte little-endian header, optional payload.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <variant>

namespace dcdu::wire {

constexpr uint32_t kMagic = 0x55444344u;  // bytes 44 43 44 55 ('D','C','D','U')
constexpr uint8_t kVersion = 0x01;        // the firmware drops any other version
constexpr size_t kHeaderSize = 18;

enum class Type : uint8_t {
    Jpeg = 0x01,       // bridge -> ESP: JPEG payload
    Heartbeat = 0x02,  // either way, no payload; ESP drops the link after 5 s of silence
    Button = 0x03,     // ESP -> bridge: width = button id, height = 1 pressed / 0 released
    Raw565 = 0x04,     // bridge -> ESP: RGB565 little-endian, exactly width*height*2 bytes
};

struct Header {
    Type type;
    uint32_t seq;
    uint16_t width;
    uint16_t height;
    uint32_t payload_len;
};

enum class ParseError { BadMagic, BadVersion };

std::array<uint8_t, kHeaderSize> pack(const Header& header);

// |bytes| must point at kHeaderSize readable bytes. The type byte is not validated here:
// callers decide what to do with types they do not expect.
std::variant<Header, ParseError> parse(const uint8_t* bytes);

}  // namespace dcdu::wire
