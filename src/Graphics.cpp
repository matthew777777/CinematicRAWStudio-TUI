// SPDX-License-Identifier: Apache-2.0
#include "Graphics.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if !defined(_WIN32)
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace craw::tui {

const char* graphicsName(Graphics g) {
    static const char* n[] = {"blocks", "kitty", "iterm", "sixel"};
    return n[static_cast<int>(g)];
}

bool parseGraphics(const std::string& s, Graphics& out) {
    for (int i = 0; i < static_cast<int>(Graphics::Count); ++i)
        if (s == graphicsName(static_cast<Graphics>(i))) { out = static_cast<Graphics>(i); return true; }
    return false;
}

Graphics detectGraphics(const std::function<const char*(const char*)>& env) {
    auto get = [&](const char* k) { const char* v = env(k); return std::string(v ? v : ""); };
    Graphics forced;
    if (parseGraphics(get("CRAW_TUI_GRAPHICS"), forced)) return forced;
    if (!get("TMUX").empty() || !get("STY").empty()) return Graphics::Blocks;
    const std::string term = get("TERM"), program = get("TERM_PROGRAM");
    if (!get("KITTY_WINDOW_ID").empty() || term == "xterm-kitty" || program == "ghostty" || term == "xterm-ghostty")
        return Graphics::Kitty;
    if (program == "iTerm.app" || get("LC_TERMINAL") == "iTerm2" || program == "WezTerm") return Graphics::Iterm;
    // Windows Terminal draws Sixel since 1.22; foot, mlterm and contour always.
    if (!get("WT_SESSION").empty() || term.rfind("foot", 0) == 0 || term.rfind("mlterm", 0) == 0 ||
        term.rfind("contour", 0) == 0)
        return Graphics::Sixel;
    return Graphics::Blocks;
}

Graphics detectGraphics() {
    return detectGraphics([](const char* k) -> const char* { return std::getenv(k); });
}

std::string base64(const uint8_t* d, size_t n) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    o.reserve((n + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 3 <= n; i += 3) {
        const uint32_t v = uint32_t{d[i]} << 16 | uint32_t{d[i + 1]} << 8 | d[i + 2];
        o += {t[v >> 18], t[v >> 12 & 63], t[v >> 6 & 63], t[v & 63]};
    }
    if (n - i == 1) {
        const uint32_t v = uint32_t{d[i]} << 16;
        o += {t[v >> 18], t[v >> 12 & 63], '=', '='};
    } else if (n - i == 2) {
        const uint32_t v = uint32_t{d[i]} << 16 | uint32_t{d[i + 1]} << 8;
        o += {t[v >> 18], t[v >> 12 & 63], t[v >> 6 & 63], '='};
    }
    return o;
}

namespace {

uint32_t crc32(const uint8_t* d, size_t n, uint32_t c = 0) {
    static const auto table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (int k = 0; k < 8; ++k) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            t[i] = v;
        }
        return t;
    }();
    c = ~c;
    for (size_t i = 0; i < n; ++i) c = table[(c ^ d[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}

void put32(std::vector<uint8_t>& o, uint32_t v) {
    o.insert(o.end(), {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)});
}

void chunk(std::vector<uint8_t>& o, const char* type, const std::vector<uint8_t>& data) {
    put32(o, static_cast<uint32_t>(data.size()));
    const size_t start = o.size();
    o.insert(o.end(), type, type + 4);
    o.insert(o.end(), data.begin(), data.end());
    put32(o, crc32(o.data() + start, o.size() - start));
}

}  // namespace

std::vector<uint8_t> encodePng(const uint8_t* rgb, uint32_t w, uint32_t h) {
    std::vector<uint8_t> o = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<uint8_t> ihdr;
    put32(ihdr, w);
    put32(ihdr, h);
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});  // 8-bit RGB, deflate, no filter, no interlace
    chunk(o, "IHDR", ihdr);
    // Scanlines with filter byte 0, in stored deflate blocks of up to 65535 bytes.
    std::vector<uint8_t> raw;
    raw.reserve(size_t{h} * (3 * size_t{w} + 1));
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), rgb + size_t{y} * w * 3, rgb + size_t{y + 1} * w * 3);
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    size_t pos = 0;
    do {
        const size_t len = std::min<size_t>(65535, raw.size() - pos);
        z.push_back(pos + len == raw.size() ? 1 : 0);
        z.insert(z.end(), {uint8_t(len), uint8_t(len >> 8), uint8_t(~len), uint8_t(~len >> 8)});
        z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + len);
        pos += len;
    } while (pos < raw.size());
    uint32_t a = 1, b = 0;  // Adler-32
    for (uint8_t v : raw) { a = (a + v) % 65521; b = (b + a) % 65521; }
    put32(z, b << 16 | a);
    chunk(o, "IDAT", z);
    chunk(o, "IEND", {});
    return o;
}

std::string encodeSixel(const uint8_t* rgb, uint32_t w, uint32_t h) {
    static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    // Quantise to the 6x6x6 cube with a 4x4 ordered dither (steps of 51).
    std::vector<uint8_t> idx(size_t{w} * h);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            const uint8_t* p = rgb + (size_t{y} * w + x) * 3;
            const int d = bayer[y & 3][x & 3] * 51 / 16;
            int c[3];
            for (int k = 0; k < 3; ++k) c[k] = std::min(5, (p[k] + d) / 51);
            idx[size_t{y} * w + x] = static_cast<uint8_t>(c[0] * 36 + c[1] * 6 + c[2]);
        }
    std::string o = "\033P0;1;0q\"1;1;" + std::to_string(w) + ";" + std::to_string(h);
    char buf[32];
    for (int i = 0; i < 216; ++i) {
        std::snprintf(buf, sizeof buf, "#%d;2;%d;%d;%d", i, i / 36 * 20, i / 6 % 6 * 20, i % 6 * 20);
        o += buf;
    }
    std::vector<uint8_t> bits(w);
    for (uint32_t y0 = 0; y0 < h; y0 += 6) {
        bool used[216] = {};
        for (uint32_t y = y0; y < std::min(h, y0 + 6); ++y)
            for (uint32_t x = 0; x < w; ++x) used[idx[size_t{y} * w + x]] = true;
        bool first = true;
        for (int c = 0; c < 216; ++c) {
            if (!used[c]) continue;
            std::fill(bits.begin(), bits.end(), 0);
            for (uint32_t y = y0; y < std::min(h, y0 + 6); ++y)
                for (uint32_t x = 0; x < w; ++x)
                    if (idx[size_t{y} * w + x] == c) bits[x] |= uint8_t(1u << (y - y0));
            if (!first) o += '$';
            first = false;
            o += '#' + std::to_string(c);
            for (uint32_t x = 0; x < w;) {
                uint32_t run = 1;
                while (x + run < w && bits[x + run] == bits[x]) ++run;
                const char ch = static_cast<char>(63 + bits[x]);
                if (run > 3) o += '!' + std::to_string(run) + ch;
                else o.append(run, ch);
                x += run;
            }
        }
        o += '-';
    }
    return o + "\033\\";
}

std::string kittyTransmit(uint32_t id, const uint8_t* rgb, uint32_t w, uint32_t h) {
    const std::string data = base64(rgb, size_t{w} * h * 3);
    std::string o;
    char head[96];
    std::snprintf(head, sizeof head, "a=t,f=24,s=%u,v=%u,i=%u,q=2,", w, h, id);
    for (size_t pos = 0; pos < data.size() || pos == 0; pos += 4096) {
        const bool more = pos + 4096 < data.size();
        o += "\033_G";
        if (pos == 0) o += head;
        o += more ? "m=1;" : "m=0;";
        o.append(data, pos, 4096);
        o += "\033\\";
        if (data.empty()) break;
    }
    return o;
}

std::string kittyPlace(uint32_t id, int cols, int rows) {
    char b[96];
    std::snprintf(b, sizeof b, "\033_Ga=p,i=%u,p=1,c=%d,r=%d,z=-1,C=1,q=2\033\\", id, cols, rows);
    return b;
}

std::string kittyDelete(uint32_t id) {
    char b[48];
    std::snprintf(b, sizeof b, "\033_Ga=d,d=I,i=%u,q=2\033\\", id);
    return b;
}

std::string itermImage(const std::vector<uint8_t>& png, int cols, int rows) {
    return "\033]1337;File=inline=1;size=" + std::to_string(png.size()) + ";width=" + std::to_string(cols) +
           ";height=" + std::to_string(rows) + ";preserveAspectRatio=1:" + base64(png.data(), png.size()) + "\a";
}

std::string cursorTo(int x, int y) { return "\033[" + std::to_string(y + 1) + ";" + std::to_string(x + 1) + "H"; }

CellSize cellSize() {
    CellSize c;
#if !defined(_WIN32)
    winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col && ws.ws_row && ws.ws_xpixel && ws.ws_ypixel) {
        c.width = std::max(1, ws.ws_xpixel / ws.ws_col);
        c.height = std::max(1, ws.ws_ypixel / ws.ws_row);
    }
#endif
    return c;
}

}  // namespace craw::tui
