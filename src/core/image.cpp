// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/image.hpp"

#include <algorithm>
#include <cmath>

namespace dcdu {
namespace {

struct Tap {
    int index;
    float weight;
};

// For each destination sample along one axis, the source samples it draws from.
// Downscale: box filter weighted by exact coverage. Upscale: bilinear. Same size: identity.
std::vector<std::vector<Tap>> make_taps(int n_src, int n_dst) {
    std::vector<std::vector<Tap>> taps(static_cast<size_t>(n_dst));
    const double ratio = static_cast<double>(n_src) / n_dst;  // source samples per dest sample
    for (int i = 0; i < n_dst; ++i) {
        auto& t = taps[static_cast<size_t>(i)];
        if (n_src == n_dst) {
            t.push_back({i, 1.0f});
        } else if (ratio > 1.0) {
            const double lo = i * ratio, hi = (i + 1) * ratio;
            for (int s = static_cast<int>(lo); s < n_src && s < hi; ++s) {
                const double cover = std::min<double>(s + 1, hi) - std::max<double>(s, lo);
                if (cover > 0) t.push_back({s, static_cast<float>(cover / ratio)});
            }
        } else {
            const double x = std::clamp((i + 0.5) * ratio - 0.5, 0.0, n_src - 1.0);
            const int x0 = static_cast<int>(x);
            const int x1 = std::min(x0 + 1, n_src - 1);
            const float f = static_cast<float>(x - x0);
            t.push_back({x0, 1.0f - f});
            if (x1 != x0) t.push_back({x1, f});
        }
    }
    return taps;
}

uint8_t to_u8(float v) { return static_cast<uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f)); }

}  // namespace

uint16_t to_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

std::optional<std::string> validate_crop(const Crop& c, int src_w, int src_h) {
    if (c.x < 0 || c.y < 0 || c.w <= 0 || c.h <= 0 ||
        static_cast<int64_t>(c.x) + c.w > src_w || static_cast<int64_t>(c.y) + c.h > src_h)
        return "crop " + std::to_string(c.x) + "," + std::to_string(c.y) + "," +
               std::to_string(c.w) + "," + std::to_string(c.h) + " does not fit inside the " +
               std::to_string(src_w) + "x" + std::to_string(src_h) + " panel";
    return std::nullopt;
}

Frame565 render_to_display(const Rgb888& src, const std::optional<Crop>& crop) {
    Frame565 out(static_cast<size_t>(kOutW) * kOutH, 0);
    const Crop c = crop.value_or(Crop{0, 0, src.w, src.h});
    if (src.w <= 0 || src.h <= 0 || validate_crop(c, src.w, src.h)) return out;

    // Aspect fit. The limiting axis fills the display exactly; the other is rounded.
    const double sx = static_cast<double>(kOutW) / c.w, sy = static_cast<double>(kOutH) / c.h;
    int dw = kOutW, dh = kOutH;
    if (sx < sy) dh = std::clamp(static_cast<int>(std::lround(c.h * sx)), 1, kOutH);
    else if (sy < sx) dw = std::clamp(static_cast<int>(std::lround(c.w * sy)), 1, kOutW);
    const int ox = (kOutW - dw) / 2, oy = (kOutH - dh) / 2;

    const auto htaps = make_taps(c.w, dw);
    const auto vtaps = make_taps(c.h, dh);

    // Horizontal pass: c.h rows x dw columns x 3 channels.
    std::vector<float> tmp(static_cast<size_t>(c.h) * dw * 3, 0.0f);
    for (int y = 0; y < c.h; ++y) {
        const uint8_t* row = &src.px[(static_cast<size_t>(c.y + y) * src.w + c.x) * 3];
        float* trow = &tmp[static_cast<size_t>(y) * dw * 3];
        for (int x = 0; x < dw; ++x)
            for (const Tap& t : htaps[static_cast<size_t>(x)])
                for (int ch = 0; ch < 3; ++ch)
                    trow[x * 3 + ch] += t.weight * row[t.index * 3 + ch];
    }
    // Vertical pass straight into the output.
    std::vector<float> acc(static_cast<size_t>(dw) * 3);
    for (int y = 0; y < dh; ++y) {
        std::fill(acc.begin(), acc.end(), 0.0f);
        for (const Tap& t : vtaps[static_cast<size_t>(y)]) {
            const float* trow = &tmp[static_cast<size_t>(t.index) * dw * 3];
            for (size_t i = 0; i < acc.size(); ++i) acc[i] += t.weight * trow[i];
        }
        uint16_t* orow = &out[static_cast<size_t>(oy + y) * kOutW + ox];
        for (int x = 0; x < dw; ++x)
            orow[x] = to_rgb565(to_u8(acc[x * 3]), to_u8(acc[x * 3 + 1]), to_u8(acc[x * 3 + 2]));
    }
    return out;
}

std::vector<uint8_t> frame565_bytes(const Frame565& frame) {
    std::vector<uint8_t> out(frame.size() * 2);
    for (size_t i = 0; i < frame.size(); ++i) {
        out[i * 2] = static_cast<uint8_t>(frame[i]);
        out[i * 2 + 1] = static_cast<uint8_t>(frame[i] >> 8);
    }
    return out;
}

Rgb888 frame565_to_rgb(const Frame565& frame) {
    Rgb888 img{kOutW, kOutH, std::vector<uint8_t>(frame.size() * 3)};
    for (size_t i = 0; i < frame.size(); ++i) {
        const uint16_t p = frame[i];
        const uint8_t r5 = (p >> 11) & 0x1F, g6 = (p >> 5) & 0x3F, b5 = p & 0x1F;
        img.px[i * 3] = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
        img.px[i * 3 + 1] = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
        img.px[i * 3 + 2] = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
    }
    return img;
}

}  // namespace dcdu
