// SPDX-License-Identifier: Apache-2.0
#include "Lite.h"

#include "Subprocess.h"

#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace craw::tui {
namespace {

fs::path programDir;

std::string tool() {
#ifdef _WIN32
    const char* name = "craw_lite.exe";
#else
    const char* name = "craw_lite";
#endif
    std::error_code ec;
    if (!programDir.empty() && fs::is_regular_file(programDir / name, ec)) return (programDir / name).string();
    return name;
}

std::string freeName(const fs::path& take) {
    std::string stem = take.stem().string();
    if (stem.size() > 5 && stem.compare(stem.size() - 5, 5, "_LITE") == 0) stem.resize(stem.size() - 5);
    for (int n = 1;; ++n) {
        const fs::path p = take.parent_path() / (stem + "_CRAW" + (n > 1 ? "-" + std::to_string(n) : "") + ".craw");
        std::error_code ec;
        if (!fs::exists(p, ec)) return p.string();
    }
}

}  // namespace

void setProgramPath(const std::string& argv0) {
    std::error_code ec;
    if (argv0.find_first_of("/\\") == std::string::npos) {  // found through PATH, and so is the tool
#ifdef __linux__
        programDir = fs::read_symlink("/proc/self/exe", ec).parent_path();
#endif
        return;
    }
    programDir = fs::weakly_canonical(argv0, ec).parent_path();  // follows a link to the real folder
}

LiteResult convertLite(const std::string& input, std::string output) {
    LiteResult r;
    try {
        if (output.empty()) output = freeName(fs::absolute(input));
        const std::string log = output + ".log";
        std::FILE* pipe = process::open(process::quote(tool()) + " " + process::quote(input) + " " + process::quote(output), false, log);
        int status = -1;
        if (pipe) {
            char ignored[256];
            while (std::fread(ignored, 1, sizeof ignored, pipe) > 0) {}
            status = process::close(pipe);
        }
        std::string last;
        if (std::FILE* f = std::fopen(log.c_str(), "r")) {
            char line[1024];
            while (std::fgets(line, sizeof line, f))
                if (std::string s(line); s.find("craw_lite: ") != std::string::npos) last = s.substr(s.find("craw_lite: ") + 11);
            std::fclose(f);
        }
        std::error_code ec;
        fs::remove(log, ec);
        while (!last.empty() && (last.back() == '\n' || last.back() == '\r')) last.pop_back();
        r.ok = status == 0 && fs::exists(output, ec);
        r.output = r.ok ? output : "";
        r.message = r.ok ? "converted" : !last.empty() ? last : "the craw_lite tool is missing; it belongs beside craw-tui";
    } catch (const std::exception& e) {
        r.message = e.what();
    }
    return r;
}

}  // namespace craw::tui
