// SPDX-License-Identifier: Apache-2.0
// Hardware codec profiles: metadata is checked structurally (no GPU needed
// here); availability itself is probed at runtime in availableProfiles().
#include "Export.h"

#include <cstdio>
#include <cstring>

using namespace craw::tui;

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("%-6s %s\n", ok ? "PASS" : "FAIL", what);
    failures += !ok;
}

static void checkProfile(const char* id, const char* encoder, const char* pixfmt, bool hardware) {
    const CodecProfile* p = findProfile(id);
    char what[96];
    std::snprintf(what, sizeof what, "profile %s (%s, %s, hardware=%d)", id, encoder, pixfmt, hardware);
    check(p && std::strcmp(p->encoder, encoder) == 0 && std::strcmp(p->pixfmt, pixfmt) == 0 && p->hardware == hardware, what);
}

int main() {
    checkProfile("av1_amf", "av1_amf", "p010le", true);
    checkProfile("hevc10_amf", "hevc_amf", "p010le", true);
    checkProfile("h264_amf", "h264_amf", "yuv420p", true);
    checkProfile("av1_nvenc", "av1_nvenc", "p010le", true);
    checkProfile("hevc10_nvenc", "hevc_nvenc", "p010le", true);
    checkProfile("h264_nvenc", "h264_nvenc", "yuv420p", true);
    checkProfile("av1", "libsvtav1", "yuv420p10le", false);
    checkProfile("cinemadng", "", "", false);

    const auto available = availableProfiles();
    bool cinema = false;
    for (const auto* p : available) cinema |= p == findProfile("cinemadng");
    check(cinema, "CinemaDNG is always available");
#if defined(__APPLE__)
    // No AMF/NVENC device can exist on macOS: encoders are absent from the
    // build or fail the one-frame probe, so they must not be offered.
    bool hwOffered = false;
    for (const auto* p : available) hwOffered |= std::strstr(p->encoder, "_amf") || std::strstr(p->encoder, "_nvenc");
    check(!hwOffered, "no AMF/NVENC profiles offered on macOS");
#endif
    std::printf("%d failures\n", failures);
    return failures != 0;
}
