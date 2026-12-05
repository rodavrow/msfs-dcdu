// SPDX-License-Identifier: GPL-3.0-or-later
// libjpeg-turbo (TurboJPEG 3 API) wrapper.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "core/image.hpp"

namespace dcdu::jpeg {

// Largest JPEG the display firmware accepts (JPEG_BUF_BYTES in plugin-xte-dcdu).
constexpr size_t kEspMaxJpegBytes = 64 * 1024;

// decode() refuses images wider or taller than this (GlassOut panels are far smaller).
constexpr int kMaxDimension = 8192;

std::optional<Rgb888> decode(std::span<const uint8_t> jpeg);

// Baseline JPEG, 4:4:4 chroma (sharper coloured text), quality 1-100. Empty on failure.
std::vector<uint8_t> encode(const Rgb888& image, int quality);

}  // namespace dcdu::jpeg
