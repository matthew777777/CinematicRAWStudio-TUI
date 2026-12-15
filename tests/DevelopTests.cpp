// SPDX-License-Identifier: Apache-2.0
#include "Develop.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace craw::tui;

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("%-6s %s\n", ok ? "PASS" : "FAIL", what);
    failures += !ok;
}
static bool near(double a, double b, double eps) { return std::abs(a - b) <= eps; }

int main() {
    // Transfer functions at reference points.
    check(near(applyTransfer(Transfer::Rec709, 1.0), 1.0, 1e-9), "rec709 maps 1 to 1");
    check(near(applyTransfer(Transfer::Srgb, 0.18), 0.4613, 1e-3), "srgb 18% grey");
    check(near(applyTransfer(Transfer::SLog3, 0.18), 420.0 / 1023.0, 1e-6), "S-Log3 18% grey = 420/1023");
    check(near(applyTransfer(Transfer::LogC3, 0.18), 0.3910, 1e-3), "LogC3 EI800 18% grey ~0.391");
    check(near(applyTransfer(Transfer::Hlg, 0.18), 0.38, 0.01), "HLG 18% grey ~38%");
    check(near(applyTransfer(Transfer::Pq, 1.0), 0.5807, 2e-3), "PQ 203 nit reference white ~0.58");

    // Matrix inverse.
    const Mat3 m{2, 0, 1, 1, 3, 0, 0, 1, 4};
    const Mat3 id = multiply(m, inverse(m));
    bool ok = true;
    for (int i = 0; i < 9; ++i) ok &= near(id[i], i % 4 == 0 ? 1 : 0, 1e-12);
    check(ok, "3x3 inverse");

    // White maps to white: ForwardMatrix of a camera that already sees XYZ D50.
    craw::tools::ClipInfo info;
    info.forwardMatrix1 = {0.4360747, 0.3850649, 0.1430804, 0.2225045, 0.7168786, 0.0606169, 0.0139322, 0.0971045, 0.7141733};
    for (auto g : {Gamut::Rec709, Gamut::Rec2020, Gamut::P3D65, Gamut::AcesAP1}) {
        const Mat3 c = cameraToTarget(info, {0.5, 1.0, 0.7}, g);
        const double r = c[0] + c[1] + c[2], gg = c[3] + c[4] + c[5], b = c[6] + c[7] + c[8];
        char what[64];
        std::snprintf(what, sizeof what, "white-balanced white is neutral in %s", gamutName(g));
        check(near(r, 1, 2e-3) && near(gg, 1, 2e-3) && near(b, 1, 2e-3), what);
    }

    // Develop a flat grey frame: every output pixel neutral; clipped stays neutral.
    craw::tools::RawFrame raw;
    raw.width = 8; raw.height = 8; raw.cfa = 0; raw.black = {64, 64, 64, 64}; raw.white = 1023;
    raw.neutral = {0.5, 1.0, 0.7};
    raw.pixels.resize(64);
    for (uint32_t y = 0; y < 8; ++y)
        for (uint32_t x = 0; x < 8; ++x) {
            const int c = (y & 1) * 2 + (x & 1);  // RGGB
            const double n = c == 0 ? 0.5 : c == 3 ? 0.7 : 1.0;
            raw.pixels[y * 8 + x] = static_cast<uint16_t>(64 + n * 0.2 * (1023 - 64) + 0.5);
        }
    DevelopSettings s;
    s.transfer = Transfer::Linear;
    std::vector<uint16_t> rgb;
    uint32_t w = 0, h = 0;
    develop(raw, info, s, rgb, w, h, 2);
    ok = w == 8 && h == 8;
    for (size_t i = 0; i < rgb.size(); i += 3) ok &= near(rgb[i], rgb[i + 1], 300) && near(rgb[i + 1], rgb[i + 2], 300);
    check(ok, "grey card develops neutral (linear Rec.709)");
    for (auto& v : raw.pixels) v = 1023;  // fully clipped
    develop(raw, info, s, rgb, w, h, 2);
    ok = true;
    for (size_t i = 0; i < rgb.size(); i += 3) ok &= near(rgb[i], rgb[i + 1], 300) && near(rgb[i + 1], rgb[i + 2], 300);
    check(ok, "clipped highlights stay neutral");

    // Recorded hot pixels (SPEC 2.2) are replaced by their same-cell neighbours.
    {
        craw::tools::RawFrame f = raw;
        for (uint32_t y = 0; y < 8; ++y)
            for (uint32_t x = 0; x < 8; ++x) {
                const int c = (y & 1) * 2 + (x & 1);
                const double n = c == 0 ? 0.5 : c == 3 ? 0.7 : 1.0;
                f.pixels[y * 8 + x] = static_cast<uint16_t>(64 + n * 0.2 * (1023 - 64) + 0.5);
            }
        std::vector<uint16_t> clean, fixed, hot;
        develop(f, info, s, clean, w, h, 2);
        f.pixels[3 * 8 + 4] = 1000;  // a hot green
        f.pixels[4 * 8 + 4] = 1000;  // and a hot red next to it
        develop(f, info, s, hot, w, h, 2);
        f.hotPixels = {{4, 3}, {4, 4}};
        develop(f, info, s, fixed, w, h, 2);
        check(fixed == clean && hot != clean, "listed hot pixels are corrected");
        s.hotPixelCorrection = false;
        develop(f, info, s, fixed, w, h, 2);
        check(fixed == hot, "hot-pixel correction can be turned off");
        s.hotPixelCorrection = true;
    }

    // DualGreen demosaic. Colour of each cell position per Bayer phase.
    static const int kPhaseColour[4][4] = {{0, 1, 1, 2}, {1, 0, 2, 1}, {1, 2, 0, 1}, {2, 1, 1, 0}};
    {
        // A constant colour frame develops to the same colour at every pixel
        // (borders included), in all four Bayer phases.
        const double level[3] = {0.62, 0.31, 0.47};
        for (int phase = 0; phase < 4; ++phase) {
            craw::tools::RawFrame f;
            f.width = 32; f.height = 24; f.cfa = phase; f.black = {64, 64, 64, 64}; f.white = 1023;
            f.neutral = {0.5, 1.0, 0.7};
            f.pixels.resize(32 * 24);
            for (uint32_t y = 0; y < 24; ++y)
                for (uint32_t x = 0; x < 32; ++x) {
                    const int c = kPhaseColour[phase][(y & 1) * 2 + (x & 1)];
                    f.pixels[y * 32 + x] = static_cast<uint16_t>(64 + f.neutral[c] * level[c] * (1023 - 64) + 0.5);
                }
            std::vector<uint16_t> out;
            uint32_t ow = 0, oh = 0;
            develop(f, info, s, out, ow, oh, 2);
            bool flat = ow == 32 && oh == 24;
            for (int c = 0; c < 3; ++c) {
                uint16_t lo = out[c], hi = out[c];
                for (size_t i = c; i < out.size(); i += 3) { lo = std::min(lo, out[i]); hi = std::max(hi, out[i]); }
                flat &= hi - lo <= 300;
            }
            char what[64];
            std::snprintf(what, sizeof what, "DualGreen: constant colour is flat in Bayer phase %d", phase);
            check(flat, what);
        }
    }
    {
        // A smooth scene of known colour: the reconstruction (through the
        // known camera->target matrix) tracks the truth in the interior.
        craw::tools::ClipInfo idInfo;
        idInfo.forwardMatrix1 = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        const Mat3 m = cameraToTarget(idInfo, {1, 1, 1}, Gamut::Rec709);
        auto truth = [](uint32_t x, uint32_t y, double t[3]) {
            t[0] = 0.5 + 0.28 * std::sin(x * 0.11 + 1.0) * std::cos(y * 0.09);
            t[1] = 0.45 + 0.22 * std::cos((x + y) * 0.07);
            t[2] = 0.40 + 0.26 * std::sin(y * 0.13 - x * 0.05);
        };
        craw::tools::RawFrame f;
        f.width = 64; f.height = 48; f.cfa = 0; f.black = {0, 0, 0, 0}; f.white = 65535; f.neutral = {1, 1, 1};
        f.pixels.resize(64 * 48);
        for (uint32_t y = 0; y < 48; ++y)
            for (uint32_t x = 0; x < 64; ++x) {
                double t[3];
                truth(x, y, t);
                const int c = kPhaseColour[0][(y & 1) * 2 + (x & 1)];
                f.pixels[y * 64 + x] = static_cast<uint16_t>(t[c] * 65535 + 0.5);
            }
        std::vector<uint16_t> out;
        uint32_t ow = 0, oh = 0;
        develop(f, idInfo, s, out, ow, oh, 2);
        double maxErr = 0;
        for (uint32_t y = 4; y + 4 < 48; ++y)
            for (uint32_t x = 4; x + 4 < 64; ++x) {
                double t[3];
                truth(x, y, t);
                for (int c = 0; c < 3; ++c) {
                    const double expected = std::clamp(m[c * 3] * t[0] + m[c * 3 + 1] * t[1] + m[c * 3 + 2] * t[2], 0.0, 1.0);
                    maxErr = std::max(maxErr, std::abs(out[(size_t(y) * 64 + x) * 3 + c] / 65535.0 - expected));
                }
            }
        check(maxErr < 0.02, "DualGreen tracks a smooth known-colour scene");
    }
    {
        // Moire guard: fine grey stripes (period 4 px, above the R/B lattice
        // rate) stay neutral in the interior instead of false colour.
        craw::tools::RawFrame f;
        f.width = 48; f.height = 40; f.cfa = 0; f.black = {64, 64, 64, 64}; f.white = 1023;
        f.neutral = {0.5, 1.0, 0.7};
        f.pixels.resize(48 * 40);
        for (uint32_t y = 0; y < 40; ++y)
            for (uint32_t x = 0; x < 48; ++x) {
                const int c = kPhaseColour[0][(y & 1) * 2 + (x & 1)];
                const double v = x % 4 < 2 ? 0.8 : 0.2;
                f.pixels[y * 48 + x] = static_cast<uint16_t>(64 + f.neutral[c] * v * (1023 - 64) + 0.5);
            }
        std::vector<uint16_t> out;
        uint32_t ow = 0, oh = 0;
        develop(f, info, s, out, ow, oh, 2);
        bool neutral = ow == 48 && oh == 40;
        for (uint32_t y = 8; y + 8 < 40; ++y)
            for (uint32_t x = 8; x + 8 < 48; ++x) {
                const uint16_t* p = &out[(size_t(y) * 48 + x) * 3];
                const uint16_t hi = std::max({p[0], p[1], p[2]}), lo = std::min({p[0], p[1], p[2]});
                neutral &= hi - lo <= 655;
            }
        check(neutral, "DualGreen moire guard keeps fine grey stripes neutral");
    }
    s.halfResolution = true;
    develop(raw, info, s, rgb, w, h, 2);
    check(w == 4 && h == 4 && rgb.size() == 48, "half resolution is 2x2 superpixel");

    // Grade: neutral settings are an identity; each control moves values the expected way.
    {
        DevelopSettings g;
        double r = 0.3, gg = 0.18, b = 0.05;
        applyGrade(g, r, gg, b);
        check(near(r, 0.3, 1e-12) && near(gg, 0.18, 1e-12) && near(b, 0.05, 1e-12), "neutral grade is identity");
        g.saturation = 0;
        r = 0.3; gg = 0.18; b = 0.05;
        applyGrade(g, r, gg, b);
        check(near(r, gg, 1e-12) && near(gg, b, 1e-12), "saturation 0 is monochrome");
        g = DevelopSettings{};
        g.contrast = 1.5;
        double lo = 0.05, hi = 0.8, mid = 0.18, z = 0;
        applyGrade(g, lo, z, z);
        applyGrade(g, hi, z, z);
        applyGrade(g, mid, z, z);
        check(lo < 0.05 && hi > 0.8 && near(mid, 0.18, 1e-9), "contrast pivots on 18% grey");
        g = DevelopSettings{};
        g.shadows = 0.5;
        double s1 = 0.05, s2 = 0.05, s3 = 0.05;
        applyGrade(g, s1, s2, s3);
        check(s1 > 0.05 && near(s1, s2, 1e-12), "shadows lift keeps neutral");
    }

    std::printf("%d failures\n", failures);
    return failures != 0;
}
