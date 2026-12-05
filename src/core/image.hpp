// SPDX-License-Identifier: GPL-3.0-or-later
// Turns a decoded GlassOut panel into the 480x320 RGB565 frame the display shows.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/config.hpp"

namespace dcdu {

constexpr int kOutW = 480;
constexpr int kOutH = 320;

struct Rgb888 {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> px;  // tightly packed R,G,B rows
};

using Frame565 = std::vector<uint16_t>;  // kOutW * kOutH pixels, row-major

// Error text if |crop| does not fit inside a src_w x src_h panel.
std::optional<std::string> validate_crop(const Crop& crop, int src_w, int src_h);

// Crop (optional, must be valid), aspect-fit into 480x320 centred with black borders.
// Downscaling averages every source pixel a destination pixel covers (keeps thin text
// legible); upscaling is bilinear.
Frame565 render_to_display(const Rgb888& src, const std::optional<Crop>& crop);

uint16_t to_rgb565(uint8_t r, uint8_t g, uint8_t b);

// The wire format: each pixel as two little-endian bytes.
std::vector<uint8_t> frame565_bytes(const Frame565& frame);

// RGB565 -> RGB888 (for JPEG re-encoding).
Rgb888 frame565_to_rgb(const Frame565& frame);

}  // namespace dcdu
