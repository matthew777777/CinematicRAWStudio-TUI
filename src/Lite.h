// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>

namespace craw::tui {

// RAW Lite takes hold HEVC pictures instead of CRAW frames. They are turned
// into a normal take once, by the craw_lite tool beside this program.
struct LiteResult {
    bool ok = false;
    std::string output, message;
};

// Where the tool is looked for first; afterwards PATH. Call once from main with argv[0].
void setProgramPath(const std::string& argv0);

// Blocks until done. Empty `output`: a new name beside the take.
LiteResult convertLite(const std::string& input, std::string output = {});

}  // namespace craw::tui
