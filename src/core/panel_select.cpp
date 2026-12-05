// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/panel_select.hpp"

#include <algorithm>
#include <cctype>

namespace dcdu {
namespace {

bool contains_ignore_case(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return false;
    const auto it = std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(),
                                [](char a, char b) {
                                    return std::tolower(static_cast<unsigned char>(a)) ==
                                           std::tolower(static_cast<unsigned char>(b));
                                });
    return it != haystack.end();
}

Selection make(const glassout::Panel& p) {
    return {p.gpu_matched ? SelectStatus::Selected : SelectStatus::NotMatchedYet, &p};
}

}  // namespace

Selection select_panel(const std::vector<glassout::Panel>& panels, std::string_view wanted) {
    for (const auto& p : panels)
        if (p.id == wanted) return make(p);
    for (const auto& p : panels)
        if (contains_ignore_case(p.name, wanted)) return make(p);
    return {SelectStatus::NotFound, nullptr};
}

}  // namespace dcdu
