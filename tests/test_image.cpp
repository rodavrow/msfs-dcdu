// SPDX-License-Identifier: GPL-3.0-or-later
#include <doctest.h>

#include "core/image.hpp"
#include "core/jpeg_codec.hpp"

using namespace dcdu;

namespace {

Rgb888 solid(int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    Rgb888 img{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h * 3)};
    for (size_t i = 0; i < img.px.size(); i += 3) {
        img.px[i] = r;
        img.px[i + 1] = g;
        img.px[i + 2] = b;
    }
    return img;
}

uint16_t at(const Frame565& f, int x, int y) { return f[static_cast<size_t>(y) * kOutW + x]; }

}  // namespace

TEST_CASE("rgb565_conversion_matches_standard_packing") {
    CHECK(to_rgb565(255, 255, 255) == 0xFFFF);
    CHECK(to_rgb565(255, 0, 0) == 0xF800);
    CHECK(to_rgb565(0, 255, 0) == 0x07E0);
    CHECK(to_rgb565(0, 0, 255) == 0x001F);
    CHECK(to_rgb565(0, 0, 0) == 0x0000);
}

TEST_CASE("frame_bytes_are_little_endian") {
    Frame565 f(static_cast<size_t>(kOutW) * kOutH, 0);
    f[0] = 0xF800;
    const auto bytes = frame565_bytes(f);
    REQUIRE(bytes.size() == 307200);
    CHECK(bytes[0] == 0x00);
    CHECK(bytes[1] == 0xF8);
}

TEST_CASE("same_aspect_solid_image_fills_the_display") {
    for (const auto [w, h] : {std::pair{480, 320}, {240, 160}, {1920, 1280}, {481, 321}}) {
        const Frame565 f = render_to_display(solid(w, h, 0, 255, 0), std::nullopt);
        REQUIRE(f.size() == static_cast<size_t>(kOutW) * kOutH);
        CHECK(at(f, 0, 0) == 0x07E0);
        CHECK(at(f, 479, 319) == 0x07E0);
        CHECK(at(f, 240, 160) == 0x07E0);
    }
}

TEST_CASE("downscale_averages_instead_of_picking_nearest") {
    // 1x1 checkerboard at 960x640 -> every output pixel covers 2 black + 2 white.
    Rgb888 img = solid(960, 640, 0, 0, 0);
    for (int y = 0; y < 640; ++y)
        for (int x = 0; x < 960; ++x)
            if ((x + y) % 2 == 0)
                for (int c = 0; c < 3; ++c) img.px[(static_cast<size_t>(y) * 960 + x) * 3 + c] = 255;
    const Frame565 f = render_to_display(img, std::nullopt);
    const uint16_t grey_lo = to_rgb565(127, 127, 127), grey_hi = to_rgb565(128, 128, 128);
    for (const auto [x, y] : {std::pair{0, 0}, {100, 50}, {479, 319}}) {
        const uint16_t p = at(f, x, y);
        CHECK((p == grey_lo || p == grey_hi));
    }
}

TEST_CASE("wide_panel_is_letterboxed_top_and_bottom") {
    const Frame565 f = render_to_display(solid(1000, 200, 255, 255, 255), std::nullopt);
    // scale 0.48 -> 480x96, centred vertically at rows 112..207
    CHECK(at(f, 10, 111) == 0x0000);
    CHECK(at(f, 10, 112) == 0xFFFF);
    CHECK(at(f, 10, 207) == 0xFFFF);
    CHECK(at(f, 10, 208) == 0x0000);
}

TEST_CASE("tall_panel_is_pillarboxed_left_and_right") {
    const Frame565 f = render_to_display(solid(100, 200, 255, 255, 255), std::nullopt);
    // scale 1.6 -> 160x320, centred horizontally at columns 160..319
    CHECK(at(f, 159, 100) == 0x0000);
    CHECK(at(f, 160, 100) == 0xFFFF);
    CHECK(at(f, 319, 100) == 0xFFFF);
    CHECK(at(f, 320, 100) == 0x0000);
}

TEST_CASE("crop_selects_the_sub_rectangle") {
    Rgb888 img = solid(600, 400, 0, 0, 0);
    for (int y = 100; y < 260; ++y)
        for (int x = 50; x < 290; ++x) img.px[(static_cast<size_t>(y) * 600 + x) * 3] = 255;
    const Frame565 f = render_to_display(img, Crop{50, 100, 240, 160});
    CHECK(at(f, 0, 0) == 0xF800);
    CHECK(at(f, 479, 319) == 0xF800);
}

TEST_CASE("validate_crop_rejects_rectangles_outside_the_panel") {
    CHECK_FALSE(validate_crop({0, 0, 600, 400}, 600, 400).has_value());
    CHECK(validate_crop({1, 0, 600, 400}, 600, 400).has_value());
    CHECK(validate_crop({0, 300, 10, 101}, 600, 400).has_value());
}

TEST_CASE("one_pixel_source_does_not_crash") {
    const Frame565 f = render_to_display(solid(1, 1, 0, 0, 255), std::nullopt);
    CHECK(at(f, 240, 160) == 0x001F);
}

TEST_CASE("jpeg_round_trip_keeps_size_and_colour") {
    const Rgb888 img = solid(64, 48, 0, 200, 0);
    const auto bytes = jpeg::encode(img, 90);
    REQUIRE_FALSE(bytes.empty());
    const auto back = jpeg::decode(bytes);
    REQUIRE(back.has_value());
    CHECK(back->w == 64);
    CHECK(back->h == 48);
    CHECK(back->px[1] > 180);
    CHECK(back->px[0] < 20);
}

TEST_CASE("corrupt_jpeg_decodes_to_nullopt") {
    const std::vector<uint8_t> junk{0xFF, 0xD8, 0x00, 0x01, 0x02};
    CHECK_FALSE(jpeg::decode(junk).has_value());
    CHECK_FALSE(jpeg::decode({}).has_value());
}

TEST_CASE("frame565_to_rgb_expands_channels") {
    Frame565 f(static_cast<size_t>(kOutW) * kOutH, 0xFFFF);
    const Rgb888 img = frame565_to_rgb(f);
    CHECK(img.w == kOutW);
    CHECK(img.px[0] == 255);
    CHECK(img.px[1] == 255);
}

TEST_CASE("test_regression_review_oversized_jpeg_is_refused_not_allocated") {
    // Panels are far below this; a corrupt or hostile header must not trigger a huge allocation.
    const Rgb888 wide = solid(jpeg::kMaxDimension + 8, 8, 0, 0, 0);
    const auto bytes = jpeg::encode(wide, 50);
    REQUIRE_FALSE(bytes.empty());
    CHECK_FALSE(jpeg::decode(bytes).has_value());
}
