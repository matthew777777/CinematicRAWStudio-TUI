// SPDX-License-Identifier: Apache-2.0
#include "Grade.h"

#include "common/Json.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;

namespace craw::tui {
namespace {

struct Field {
    const char* key;
    double Grade::*value;
};
constexpr Field kFields[] = {
    {"exposure_ev", &Grade::exposure}, {"temperature", &Grade::temperature}, {"tint", &Grade::tint},
    {"contrast", &Grade::contrast},    {"saturation", &Grade::saturation},   {"highlights", &Grade::highlights},
    {"shadows", &Grade::shadows},      {"blacks", &Grade::blacks},           {"denoise", &Grade::denoise},
};

std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    return {std::istreambuf_iterator<char>(f), {}};
}

void writeFile(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path tmp = p.string() + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f || !(f << text) || !f.flush()) throw std::runtime_error("cannot write " + p.string());
    }
    fs::rename(tmp, p, ec);
    if (ec) {
        fs::remove(tmp, ec);
        throw std::runtime_error("cannot write " + p.string());
    }
}

// The fallback file of a take: its absolute path, hashed (FNV-1a 64).
fs::path fallbackPath(const std::string& take) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : fs::absolute(take).lexically_normal().string()) h = (h ^ c) * 1099511628211ull;
    char name[40];
    std::snprintf(name, sizeof name, "%016llx.json", static_cast<unsigned long long>(h));
    return fs::path(configDir()) / "grades" / name;
}

bool validPresetName(const std::string& n) {
    if (n.empty() || n.size() > 64 || n.front() == '.' || n.front() == ' ') return false;
    return std::all_of(n.begin(), n.end(), [](unsigned char c) {
        return std::isalnum(c) || c == ' ' || c == '-' || c == '_' || c == '.';
    });
}

}  // namespace

void Grade::applyTo(DevelopSettings& s) const {
    s.exposureEv = exposure; s.temperature = temperature; s.tint = tint; s.contrast = contrast;
    s.saturation = saturation; s.highlights = highlights; s.shadows = shadows; s.blacks = blacks; s.denoise = denoise;
}

Grade Grade::of(const DevelopSettings& s) {
    return {s.exposureEv, s.temperature, s.tint, s.contrast, s.saturation, s.highlights, s.shadows, s.blacks, s.denoise};
}

std::string gradeToJson(const Grade& g) {
    std::string o = "{\n  \"craw_tui_grade\": 1";
    char buf[64];
    for (const Field& f : kFields) {
        std::snprintf(buf, sizeof buf, ",\n  \"%s\": %.6g", f.key, g.*f.value);
        o += buf;
    }
    return o + "\n}\n";
}

bool gradeFromJson(const std::string& json, Grade& out) {
    const auto v = craw::json::parseOrEmpty(json);
    if (!v.isObject()) return false;
    Grade g;
    for (const Field& f : kFields) g.*f.value = v[f.key].num(g.*f.value);
    out = g;
    return true;
}

std::string configDir() {
    if (const char* c = std::getenv("CRAW_TUI_CONFIG"); c && *c) return c;
#if defined(_WIN32)
    if (const char* a = std::getenv("APPDATA"); a && *a) return (fs::path(a) / "craw-tui").string();
#endif
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x) return (fs::path(x) / "craw-tui").string();
    if (const char* h = std::getenv("HOME"); h && *h) return (fs::path(h) / ".config" / "craw-tui").string();
    return (fs::temp_directory_path() / "craw-tui").string();
}

std::string gradeSidecarPath(const std::string& take) { return take + ".grade.json"; }

bool loadGrade(const std::string& take, Grade& out) {
    for (const fs::path& p : {fs::path(gradeSidecarPath(take)), fallbackPath(take)}) {
        const std::string text = readFile(p);
        if (!text.empty() && gradeFromJson(text, out)) return true;
    }
    return false;
}

std::string saveGrade(const std::string& take, const Grade& g) {
    const fs::path side = gradeSidecarPath(take), fallback = fallbackPath(take);
    std::error_code ec;
    if (g.neutral()) {
        fs::remove(side, ec);
        fs::remove(fallback, ec);
        return {};
    }
    try {
        writeFile(side, gradeToJson(g));
        fs::remove(fallback, ec);
        return side.string();
    } catch (const std::exception&) {
        writeFile(fallback, gradeToJson(g));  // read-only folder (e.g. a phone mount)
        return fallback.string();
    }
}

std::vector<std::string> listPresets() {
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(fs::path(configDir()) / "presets", ec))
        if (e.path().extension() == ".json") names.push_back(e.path().stem().string());
    std::sort(names.begin(), names.end());
    return names;
}

bool loadPreset(const std::string& name, Grade& out) {
    if (!validPresetName(name)) return false;
    const std::string text = readFile(fs::path(configDir()) / "presets" / (name + ".json"));
    return !text.empty() && gradeFromJson(text, out);
}

void savePreset(const std::string& name, const Grade& g) {
    if (!validPresetName(name)) throw std::invalid_argument("preset names use letters, digits, space, - _ and .");
    writeFile(fs::path(configDir()) / "presets" / (name + ".json"), gradeToJson(g));
}

}  // namespace craw::tui
