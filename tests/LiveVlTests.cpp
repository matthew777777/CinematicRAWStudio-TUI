// SPDX-License-Identifier: Apache-2.0
// A codec 6 (visually lossless) take opens, is labelled, and reaches the
// CinemaDNG export with exactly the samples the spec's decoder produces.
#include "ClipSummary.h"
#include "Crc32c.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

static void check(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }
static void le(Bytes& b, uint64_t v, int n) { for (int i = 0; i < n; ++i) b.push_back(uint8_t(v >> (8 * i))); }
static void chunk(Bytes& b, const char* tag, const Bytes& p) {
    b.insert(b.end(), tag, tag + 4);
    le(b, 0, 4);
    le(b, p.size(), 8);
    b.insert(b.end(), p.begin(), p.end());
    le(b, craw::detail::crc32c(p.data(), p.size()), 4);
}
static Bytes slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

int main() {
    const fs::path vectors = CRAW_VECTORS_DIR, path = fs::temp_directory_path() / "craw_live_vl_test.craw";
    int status = 0;
    try {
        for (const std::string name : {"vl_iso50_10", "vl_iso4653_10"}) {
            const Bytes payload = slurp(vectors / (name + ".payload")), expected = slurp(vectors / (name + ".decoded"));
            check(!payload.empty() && !expected.empty(), "missing codec 6 vectors: update CinematicRAWStudio-Spec");
            Bytes b{'C', 'R', 'A', 'W', 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0};
            const std::string meta = R"({"sensor":{"cfa":"GBRG","white_level":1023,"black_level":[64,64,64,64]}})";
            chunk(b, "META", {meta.begin(), meta.end()});
            Bytes f;
            le(f, 0, 8);
            le(f, 0, 8);
            le(f, 2, 4);
            f.insert(f.end(), {'{', '}'});
            f.insert(f.end(), payload.begin(), payload.end());
            chunk(b, "FRAM", f);
            std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), b.size());

            const auto summary = craw::tui::ClipSummary::load(path.string());
            check(summary.error.empty(), "summary failed");
            check(summary.codec == "CRAW Live VL — Visually Lossless", "wrong codec name");
            craw::tools::Clip clip(path.string());
            const auto raw = clip.frameRaw(0);
            check(raw.width == 148 && raw.height == 96 && raw.pixels.size() * 2 == expected.size(), "wrong geometry");
            for (size_t i = 0; i < raw.pixels.size(); ++i)
                check(raw.pixels[i] == (expected[2 * i] | expected[2 * i + 1] << 8), "wrong samples");
            check(clip.frameDng(0, 4096, 1).size() > raw.pixels.size(), "DNG export failed");
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        status = 1;
    }
    std::error_code ec;
    fs::remove(path, ec);
    return status;
}
