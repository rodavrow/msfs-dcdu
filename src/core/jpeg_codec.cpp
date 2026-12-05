// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/jpeg_codec.hpp"

#include <turbojpeg.h>

#include <memory>

namespace dcdu::jpeg {
namespace {

struct HandleDeleter {
    void operator()(void* h) const { tj3Destroy(h); }
};
using Handle = std::unique_ptr<void, HandleDeleter>;

}  // namespace

std::optional<Rgb888> decode(std::span<const uint8_t> data) {
    if (data.empty()) return std::nullopt;
    Handle h(tj3Init(TJINIT_DECOMPRESS));
    if (!h) return std::nullopt;
    if (tj3DecompressHeader(h.get(), data.data(), data.size()) != 0) return std::nullopt;
    const int w = tj3Get(h.get(), TJPARAM_JPEGWIDTH);
    const int ht = tj3Get(h.get(), TJPARAM_JPEGHEIGHT);
    if (w <= 0 || ht <= 0 || w > kMaxDimension || ht > kMaxDimension) return std::nullopt;
    Rgb888 img{w, ht, std::vector<uint8_t>(static_cast<size_t>(w) * ht * 3)};
    // tj3Decompress8 returns -1 on fatal errors; warnings (e.g. a truncated stream it could
    // partly recover) are treated as failures too, so a broken frame is never shown.
    if (tj3Decompress8(h.get(), data.data(), data.size(), img.px.data(), w * 3, TJPF_RGB) != 0)
        return std::nullopt;
    return img;
}

std::vector<uint8_t> encode(const Rgb888& image, int quality) {
    Handle h(tj3Init(TJINIT_COMPRESS));
    if (!h || image.w <= 0 || image.h <= 0) return {};
    tj3Set(h.get(), TJPARAM_QUALITY, quality);
    tj3Set(h.get(), TJPARAM_SUBSAMP, TJSAMP_444);
    unsigned char* buf = nullptr;
    size_t size = 0;
    if (tj3Compress8(h.get(), image.px.data(), image.w, image.w * 3, image.h, TJPF_RGB, &buf,
                     &size) != 0) {
        tj3Free(buf);
        return {};
    }
    std::vector<uint8_t> out(buf, buf + size);
    tj3Free(buf);
    return out;
}

}  // namespace dcdu::jpeg
