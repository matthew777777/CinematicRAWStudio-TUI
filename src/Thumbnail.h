// SPDX-License-Identifier: Apache-2.0
//
// Developed previews for the terminal (8-bit display RGB), and the data the
// scopes draw from them.
#pragma once

#include "Develop.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace craw::tui {

struct Thumbnail {
    uint32_t width = 0, height = 0;  // pixels
    std::vector<uint8_t> rgb;        // 8-bit display values, row-major
    size_t frame = 0, frames = 0;
    double fps = 0;                  // the take's frame rate
    double developMs = 0;            // decode + develop + scale time
    bool noiseModel = false;         // the frame records a SPEC 2.1 noise model (denoise works)
    std::string error;
};

// Keeps the last take open, so stepping and playback do not re-read its index.
// Not thread-safe: use one per thread.
class Previewer {
public:
    // Develops `frame` at half resolution and box-filters it to fit inside
    // maxWidth x maxHeight, keeping the aspect ratio and never enlarging;
    // `evenHeight` rounds the height down to an even number (two pixels per
    // half-block text row).
    Thumbnail render(const std::string& path, size_t frame, const DevelopSettings& settings, uint32_t maxWidth,
                     uint32_t maxHeight, bool evenHeight, unsigned threads);

private:
    std::string path_;
    std::unique_ptr<tools::Clip> clip_;
};

// Develops `frame` of `path` and box-filters it to `columns` pixels wide.
Thumbnail makeThumbnail(const std::string& path, size_t frame, const DevelopSettings& settings, uint32_t columns,
                        unsigned threads);

// Scopes of a preview, in display values 0..255.
struct ScopeData {
    std::array<std::array<uint32_t, 256>, 3> histogram{};  // R, G, B
    uint32_t columns = 0;                                    // waveform columns
    std::vector<uint32_t> waveform;                          // columns x 256 luma counts (Rec.709 weights)
    uint32_t clipped = 0, crushed = 0, pixels = 0;           // any channel at 255 / all at 0
};
ScopeData computeScopes(const Thumbnail& t, uint32_t waveformColumns);

}  // namespace craw::tui
