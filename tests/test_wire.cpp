// SPDX-License-Identifier: GPL-3.0-or-later
#include <doctest.h>

#include "core/wire.hpp"

using namespace dcdu::wire;

TEST_CASE("pack_heartbeat_matches_firmware_byte_layout") {
    const auto bytes = pack({Type::Heartbeat, 7, 0, 0, 0});
    const std::array<uint8_t, kHeaderSize> expected{
        0x44, 0x43, 0x44, 0x55, 0x01, 0x02, 0x07, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    CHECK(bytes == expected);
}

TEST_CASE("pack_then_parse_round_trips_a_raw565_header") {
    const Header in{Type::Raw565, 0x01020304u, 480, 320, 307200};
    const auto bytes = pack(in);
    const auto out = parse(bytes.data());
    REQUIRE(std::holds_alternative<Header>(out));
    const auto& h = std::get<Header>(out);
    CHECK(h.type == Type::Raw565);
    CHECK(h.seq == 0x01020304u);
    CHECK(h.width == 480);
    CHECK(h.height == 320);
    CHECK(h.payload_len == 307200u);
}

TEST_CASE("parse_button_event_reads_id_and_state") {
    auto bytes = pack({Type::Button, 1, 5, 1, 0});
    const auto out = parse(bytes.data());
    REQUIRE(std::holds_alternative<Header>(out));
    CHECK(std::get<Header>(out).width == 5);
    CHECK(std::get<Header>(out).height == 1);
}

TEST_CASE("parse_rejects_bad_magic") {
    auto bytes = pack({Type::Heartbeat, 1, 0, 0, 0});
    bytes[0] = 0x00;
    const auto out = parse(bytes.data());
    REQUIRE(std::holds_alternative<ParseError>(out));
    CHECK(std::get<ParseError>(out) == ParseError::BadMagic);
}

TEST_CASE("parse_rejects_bad_version") {
    auto bytes = pack({Type::Heartbeat, 1, 0, 0, 0});
    bytes[4] = 0x02;
    const auto out = parse(bytes.data());
    REQUIRE(std::holds_alternative<ParseError>(out));
    CHECK(std::get<ParseError>(out) == ParseError::BadVersion);
}
