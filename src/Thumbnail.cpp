// SPDX-License-Identifier: Apache-2.0
#include "Thumbnail.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <stdexcept>

namespace craw::tui {
namespace {

// Keeps every k-th 2x2 cell (k chosen so the half-resolution result is still
// at least `minWidth` wide), so developing a preview costs what its size does,
// not what the sensor's does. Lens-shading maps are relative and still apply;
// hot pixels are dropped (they would land elsewhere).
void decimate(tools::RawFrame& f, uint32_t minWidth) {
    const uint32_t k = std::max(1u, f.width / 2 / std::max(1u, minWidth));
    if (k < 2) return;
    const uint32_t w = f.width / 2 / k * 2, h = f.height / 2 / k * 2;
    std::vector<uint16_t> out(size_t{w} * h);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x)
            out[size_t{y} * w + x] = f.pixels[(size_t{y / 2} * 2 * k + (y & 1)) * f.width + size_t{x / 2} * 2 * k + (x & 1)];
    f.pixels = std::move(out);
    f.width = w;
    f.height = h;
    f.hotPixels.clear();
}

}  // namespace

Thumbnail Previewer::render(const std::string& path, size_t frame, const DevelopSettings& settings, uint32_t maxW,
                            uint32_t maxH, bool evenHeight, unsigned threads) {
    Thumbnail t;
    const auto start = std::chrono::steady_clock::now();
    try {
        if (!clip_ || path_ != path) {
            clip_.reset();
            clip_ = std::make_unique<tools::Clip>(path);
            path_ = path;
        }
        const tools::Clip& clip = *clip_;
        t.frames = clip.frameCount();
        t.fps = clip.info().fpsDen > 0 ? clip.info().fpsNum / clip.info().fpsDen : 0;
        if (t.frames == 0) throw std::runtime_error("no frames");
        t.frame = std::min(frame, t.frames - 1);
        DevelopSettings s = settings;
        s.halfResolution = true;
        auto raw = clip.frameRaw(t.frame, threads);
        t.noiseModel = raw.noise.valid;
        decimate(raw, maxW);
        std::vector<uint16_t> rgb;
        uint32_t w = 0, h = 0;
        develop(raw, clip.info(), s, rgb, w, h, threads);
        if (w == 0 || h == 0) throw std::runtime_error("empty frame");
        const double scale = std::min({1.0, double(std::max(1u, maxW)) / w, double(std::max(2u, maxH)) / h});
        t.width = std::max(1u, static_cast<uint32_t>(w * scale));
        t.height = std::max(evenHeight ? 2u : 1u, static_cast<uint32_t>(h * scale));
        if (evenHeight) t.height &= ~1u;
        t.rgb.assign(size_t{t.width} * t.height * 3, 0);
        for (uint32_t y = 0; y < t.height; ++y) {
            const uint32_t y0 = y * h / t.height, y1 = std::max(y0 + 1, (y + 1) * h / t.height);
            for (uint32_t x = 0; x < t.width; ++x) {
                const uint32_t x0 = x * w / t.width, x1 = std::max(x0 + 1, (x + 1) * w / t.width);
                uint64_t sum[3] = {0, 0, 0}, n = 0;
                for (uint32_t yy = y0; yy < y1; yy += std::max(1u, (y1 - y0) / 4))
                    for (uint32_t xx = x0; xx < x1; xx += std::max(1u, (x1 - x0) / 4), ++n)
                        for (int c = 0; c < 3; ++c) sum[c] += rgb[(size_t(yy) * w + xx) * 3 + c];
                for (int c = 0; c < 3; ++c) t.rgb[(size_t(y) * t.width + x) * 3 + c] = static_cast<uint8_t>(sum[c] / n >> 8);
            }
        }
    } catch (const std::exception& e) {
        t = Thumbnail{};
        t.error = e.what();
        clip_.reset();
        path_.clear();
    }
    t.developMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return t;
}

Thumbnail makeThumbnail(const std::string& path, size_t frame, const DevelopSettings& settings, uint32_t columns,
                        unsigned threads) {
    Previewer p;
    return p.render(path, frame, settings, columns, UINT32_MAX, true, threads);
}

ScopeData computeScopes(const Thumbnail& t, uint32_t cols) {
    ScopeData s;
    s.columns = std::max(1u, cols);
    s.waveform.assign(size_t{s.columns} * 256, 0);
    if (t.width == 0 || t.height == 0) return s;
    for (uint32_t y = 0; y < t.height; ++y)
        for (uint32_t x = 0; x < t.width; ++x) {
            const uint8_t* p = &t.rgb[(size_t(y) * t.width + x) * 3];
            for (int c = 0; c < 3; ++c) ++s.histogram[c][p[c]];
            const int luma = std::clamp(static_cast<int>(0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2] + 0.5), 0, 255);
            ++s.waveform[size_t{x} * s.columns / t.width * 256 + luma];
            s.clipped += p[0] == 255 || p[1] == 255 || p[2] == 255;
            s.crushed += (p[0] | p[1] | p[2]) == 0;
        }
    s.pixels = t.width * t.height;
    return s;
}

}  // namespace craw::tui
