// SPDX-License-Identifier: Apache-2.0
// RAW Lite takes are recognised, refused by export and converted by the craw_lite tool.
// lite_tests [craw_lite folder]: the conversion part runs when the tool and ffmpeg are there.
#include "ClipSummary.h"
#include "Export.h"
#include "Lite.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace craw::tui;

static void check(bool ok, const std::string& what) { if (!ok) throw std::runtime_error(what); }

int main() {
    const fs::path dir = fs::temp_directory_path() / "craw tui lite test";
    try {
        const auto lite = ClipSummary::load(LITE_TAKE);
        check(lite.error.empty(), lite.error);
        check(lite.rawLite && lite.frames == 6 && lite.width == 160, "RAW Lite take not recognised");
        fs::remove_all(dir);
        fs::create_directories(dir);
        ExportOptions o;
        o.input = LITE_TAKE;
        o.outputDir = (dir / "export").string();
        o.profile = findProfile("cinemadng");
        const auto refused = runExport(o, [](size_t, size_t) {});
        check(!refused.ok && refused.message.find("craw-tui convert") != std::string::npos, "export must refuse: " + refused.message);

        const char* tool = std::getenv("CRAW_LITE_DIR");
        if (!tool || !ffmpegAvailable()) {
            std::puts("SKIP: conversion needs CRAW_LITE_DIR and ffmpeg");
            fs::remove_all(dir);
            return 77;
        }
        setProgramPath((fs::path(tool) / "craw-tui").string());
        fs::copy_file(LITE_TAKE, dir / "take_LITE.craw");
        const auto r = convertLite((dir / "take_LITE.craw").string());
        check(r.ok, "conversion failed: " + r.message);
        check(fs::path(r.output).filename() == "take_CRAW.craw", r.output);
        const auto normal = ClipSummary::load(r.output);
        check(normal.error.empty() && !normal.rawLite && normal.frames == 6, "converted take is not normal");
        o.input = r.output;
        const auto done = runExport(o, [](size_t, size_t) {});
        check(done.ok && done.frames == 6, "converted take does not export: " + done.message);
        const auto twice = convertLite((dir / "take_LITE.craw").string());
        check(twice.ok && fs::path(twice.output).filename() == "take_CRAW-2.craw", "second conversion: " + twice.message);
        const auto wrong = convertLite(r.output);
        check(!wrong.ok && wrong.message == "not a RAW Lite take", "normal take must be refused: " + wrong.message);
        fs::remove_all(dir);
        std::puts("PASS: RAW Lite takes are recognised, converted and exported");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
