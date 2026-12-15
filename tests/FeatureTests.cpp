// SPDX-License-Identifier: Apache-2.0
//
// Terminal graphics encoders and detection, saved grades and presets, the
// noise-model denoise and the scopes.
#include "Develop.h"
#include "Grade.h"
#include "Graphics.h"
#include "Thumbnail.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <string>

#if !defined(_WIN32)
#include <unistd.h>
#endif

using namespace craw::tui;
namespace fs = std::filesystem;

static int failures = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%-6s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    failures += !ok;
}

static uint32_t be32(const std::vector<uint8_t>& d, size_t at) {
    return uint32_t{d[at]} << 24 | uint32_t{d[at + 1]} << 16 | uint32_t{d[at + 2]} << 8 | d[at + 3];
}

static void graphicsTests() {
    const std::string hello = "hello world";
    check(base64(reinterpret_cast<const uint8_t*>(hello.data()), hello.size()) == "aGVsbG8gd29ybGQ=", "base64 (padding 1)");
    check(base64(reinterpret_cast<const uint8_t*>("ab"), 2) == "YWI=" && base64(reinterpret_cast<const uint8_t*>("abc"), 3) == "YWJj",
          "base64 (padding 2 and 0)");

    // PNG: signature, IHDR, one IDAT of stored blocks, IEND; CRC of IEND is the well-known constant.
    std::vector<uint8_t> rgb(70 * 1000 * 3);  // > 65535 bytes of scanlines: several stored blocks
    for (size_t i = 0; i < rgb.size(); ++i) rgb[i] = static_cast<uint8_t>(i * 7);
    const auto png = encodePng(rgb.data(), 70, 1000);
    const bool sig = png.size() > 33 && png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G';
    const bool ihdr = be32(png, 8) == 13 && std::string(png.begin() + 12, png.begin() + 16) == "IHDR" && be32(png, 16) == 70 &&
                      be32(png, 20) == 1000;
    const size_t iend = png.size() - 12;
    const bool tail = std::string(png.begin() + iend + 4, png.begin() + iend + 8) == "IEND" && be32(png, iend + 8) == 0xAE426082;
    const uint32_t idat = be32(png, 33);
    const size_t expected = 2 + (1000 * (70 * 3 + 1) + 65534) / 65535 * 5 + 1000 * (70 * 3 + 1) + 4;
    check(sig && ihdr && tail && idat == expected, "PNG structure (" + std::to_string(png.size()) + " bytes)");

    // Sixel: header with the size, run-length coded bands, terminator.
    std::vector<uint8_t> red(12 * 7 * 3, 0);
    for (size_t i = 0; i < red.size(); i += 3) red[i] = 255;
    const std::string six = encodeSixel(red.data(), 12, 7);
    check(six.rfind("\033P0;1;0q\"1;1;12;7", 0) == 0 && six.size() > 2 && six.substr(six.size() - 2) == "\033\\" &&
              six.find("#180!12~") != std::string::npos && six.find("#180!12@") != std::string::npos,
          "Sixel: pure red = colour 180, one 6-row band and one 1-row band");

    const std::string kitty = kittyTransmit(7, rgb.data(), 70, 1000);
    check(kitty.rfind("\033_Ga=t,f=24,s=70,v=1000,i=7,q=2,m=1;", 0) == 0 && kitty.find("m=0;") != std::string::npos &&
              kittyPlace(7, 40, 12) == "\033_Ga=p,i=7,p=1,c=40,r=12,z=-1,C=1,q=2\033\\",
          "Kitty: chunked transmit and placement");
    check(itermImage({1, 2, 3}, 40, 12) == "\033]1337;File=inline=1;size=3;width=40;height=12;preserveAspectRatio=1:AQID\a",
          "iTerm2 inline image");

    auto detect = [](std::map<std::string, std::string> vars) {
        return detectGraphics([&](const char* k) -> const char* {
            auto it = vars.find(k);
            return it == vars.end() ? nullptr : it->second.c_str();
        });
    };
    check(detect({{"TERM", "xterm-kitty"}}) == Graphics::Kitty && detect({{"TERM_PROGRAM", "ghostty"}}) == Graphics::Kitty &&
              detect({{"TERM_PROGRAM", "iTerm.app"}}) == Graphics::Iterm && detect({{"TERM_PROGRAM", "WezTerm"}}) == Graphics::Iterm &&
              detect({{"WT_SESSION", "x"}}) == Graphics::Sixel && detect({{"TERM", "foot"}}) == Graphics::Sixel &&
              detect({{"TERM_PROGRAM", "Apple_Terminal"}}) == Graphics::Blocks && detect({}) == Graphics::Blocks,
          "graphics detection per terminal");
    check(detect({{"TERM", "xterm-kitty"}, {"TMUX", "/tmp/x"}}) == Graphics::Blocks &&
              detect({{"TMUX", "/tmp/x"}, {"CRAW_TUI_GRAPHICS", "sixel"}}) == Graphics::Sixel,
          "tmux falls back to blocks; CRAW_TUI_GRAPHICS overrides");
}

static void gradeTests() {
    const fs::path dir = fs::temp_directory_path() / "craw_tui_grade_test";
    fs::remove_all(dir);
    fs::create_directories(dir / "takes");
    const std::string config = (dir / "config").string();
#if defined(_WIN32)
    _putenv_s("CRAW_TUI_CONFIG", config.c_str());
#else
    setenv("CRAW_TUI_CONFIG", config.c_str(), 1);
#endif
    check(configDir() == config, "CRAW_TUI_CONFIG sets the config folder");

    Grade g;
    g.exposure = 0.7;
    g.temperature = -12;
    g.contrast = 1.25;
    g.denoise = 1;
    Grade back;
    check(gradeFromJson(gradeToJson(g), back) && back == g, "grade JSON round trip");
    check(gradeFromJson(R"({"tint": 8})", back) && back.tint == 8 && back.contrast == 1 && !gradeFromJson("[1]", back),
          "missing keys stay neutral; non-objects are rejected");

    const std::string take = (dir / "takes" / "a.craw").string();
    std::ofstream(take) << "x";
    check(!loadGrade(take, back), "no grade before saving");
    check(saveGrade(take, g) == take + ".grade.json" && loadGrade(take, back) && back == g, "grade saved beside the take");
    check(saveGrade(take, Grade{}).empty() && !fs::exists(take + ".grade.json") && !loadGrade(take, back),
          "a neutral grade removes the sidecar");

#if !defined(_WIN32)
    if (geteuid() != 0) {  // root ignores permissions
        fs::permissions(dir / "takes", fs::perms::owner_read | fs::perms::owner_exec);
        const std::string where = saveGrade(take, g);
        check(where.rfind(config, 0) == 0 && loadGrade(take, back) && back == g, "read-only folder: grade kept in the config folder");
        fs::permissions(dir / "takes", fs::perms::owner_all);
    }
#endif

    savePreset("Warm look", g);
    savePreset("cool-1", Grade{});
    const auto names = listPresets();
    check(names.size() == 2 && names[0] == "Warm look" && names[1] == "cool-1" && loadPreset("Warm look", back) && back == g,
          "presets saved, listed and loaded");
    bool rejected = false;
    try {
        savePreset("../escape", g);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && !loadPreset("../escape", back), "preset names cannot leave the presets folder");
    fs::remove_all(dir);
}

static void denoiseTests() {
    // Flat field on the left, a step on the right; noise drawn from the frame's own model.
    craw::tools::RawFrame raw;
    raw.width = raw.height = 64;
    raw.black = {64, 64, 64, 64};
    raw.white = 4095;
    raw.noise.valid = true;
    raw.noise.readVar = {25, 25, 25, 25};
    raw.noise.gain = {1, 1, 1, 1};
    raw.noise.black = raw.black;
    std::mt19937 rng(3);
    raw.pixels.resize(64 * 64);
    for (uint32_t y = 0; y < 64; ++y)
        for (uint32_t x = 0; x < 64; ++x) {
            const double v = x < 40 ? 1000 : 3000;
            std::normal_distribution<double> n(0, std::sqrt(raw.noise.variance(v, 0)));
            raw.pixels[y * 64 + x] = static_cast<uint16_t>(std::clamp(v + n(rng) + 0.5, 0.0, 4095.0));
        }
    craw::tools::ClipInfo info;
    info.forwardMatrix1 = {0.4360747, 0.3850649, 0.1430804, 0.2225045, 0.7168786, 0.0606169, 0.0139322, 0.0971045, 0.7141733};
    DevelopSettings s;
    s.transfer = Transfer::Linear;
    s.halfResolution = true;
    auto stats = [&](double strength, double& flatVar, double& step) {
        s.denoise = strength;
        std::vector<uint16_t> rgb;
        uint32_t w = 0, h = 0;
        develop(raw, info, s, rgb, w, h, 2);
        double sum = 0, sq = 0, left = 0, right = 0;
        int n = 0;
        for (uint32_t y = 2; y < h - 2; ++y) {
            for (uint32_t x = 2; x < 16; ++x) {
                const double g = rgb[(y * w + x) * 3 + 1];
                sum += g;
                sq += g * g;
                ++n;
            }
            left += rgb[(y * w + 17) * 3 + 1];
            right += rgb[(y * w + 22) * 3 + 1];
        }
        flatVar = sq / n - (sum / n) * (sum / n);
        step = (right - left) / (h - 4);
    };
    double var0, step0, var1, step1;
    stats(0, var0, step0);
    stats(1, var1, step1);
    char what[160];
    std::snprintf(what, sizeof what, "denoise: flat-area variance %.0f -> %.0f, edge step %.0f -> %.0f", var0, var1, step0, step1);
    check(var1 < 0.35 * var0 && std::abs(step1 - step0) < 0.1 * step0, what);
    raw.noise.valid = false;
    double var2, step2;
    stats(1, var2, step2);
    check(var2 == var0, "denoise does nothing without a noise model");
}

static void scopeTests() {
    Thumbnail t;
    t.width = 4;
    t.height = 2;
    t.rgb = {255, 255, 255, 0, 0, 0, 128, 128, 128, 255, 0, 0, 0, 0, 0, 10, 20, 30, 255, 255, 255, 1, 1, 1};
    const ScopeData d = computeScopes(t, 2);
    check(d.pixels == 8 && d.clipped == 3 && d.crushed == 2 && d.histogram[0][255] == 3 && d.histogram[1][128] == 1,
          "scopes: histogram and clipped / crushed counts");
    check(d.waveform[0 * 256 + 255] == 1 && d.waveform[0 * 256 + 0] == 2 && d.waveform[1 * 256 + 128] == 1 && d.columns == 2,
          "scopes: waveform columns and luma");
}

int main() {
    graphicsTests();
    gradeTests();
    denoiseTests();
    scopeTests();
    return failures ? 1 : 0;
}
