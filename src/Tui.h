// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Graphics.h"

#include <string>
#include <vector>

namespace craw::tui {

// `graphics`: how the preview is drawn (see detectGraphics()).
int runTui(const std::string& startDir, const std::vector<std::string>& preload, const std::string& outputDir,
           Graphics graphics);

}  // namespace craw::tui
