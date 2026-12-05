// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string_view>
#include <vector>

#include "core/glassout_protocol.hpp"

namespace dcdu {

enum class SelectStatus {
    Selected,       // found and rendered on the GPU: safe to subscribe
    NotMatchedYet,  // found but gpuMatched is still false
    NotFound,
};

struct Selection {
    SelectStatus status;
    const glassout::Panel* panel;  // null when NotFound; points into the given vector
};

// Exact id match wins; otherwise the first panel whose name contains |wanted|
// (case-insensitive).
Selection select_panel(const std::vector<glassout::Panel>& panels, std::string_view wanted);

}  // namespace dcdu
