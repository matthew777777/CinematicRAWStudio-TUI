// SPDX-License-Identifier: Apache-2.0
//
// Terminal image output for the preview: the Kitty graphics protocol, iTerm2
// inline images and Sixel, with half-block text as the fallback.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace craw::tui {

enum class Graphics { Blocks, Kitty, Iterm, Sixel, Count };

const char* graphicsName(Graphics g);
bool parseGraphics(const std::string& s, Graphics& out);  // "auto" is not a protocol: false

// The protocol this terminal supports, from its environment (`env` returns a
// variable or nullptr). CRAW_TUI_GRAPHICS=kitty|iterm|sixel|blocks overrides.
// Inside tmux or screen, images are not passed through: Blocks.
Graphics detectGraphics(const std::function<const char*(const char*)>& env);
Graphics detectGraphics();  // from this process's environment

std::string base64(const uint8_t* data, size_t n);

// PNG of 8-bit RGB, uncompressed (stored deflate blocks): no zlib needed.
std::vector<uint8_t> encodePng(const uint8_t* rgb, uint32_t w, uint32_t h);

// Sixel image (DCS ... ST) of 8-bit RGB: a 6x6x6 colour cube with ordered
// dithering, run-length coded. Drawn at the cursor, one image pixel per screen pixel.
std::string encodeSixel(const uint8_t* rgb, uint32_t w, uint32_t h);

// Kitty: transmit `rgb` as image `id` (replacing it), and show it in a
// cols x rows cell box at the cursor below the text (z = -1), without moving
// the cursor. Placing again replaces the earlier placement.
std::string kittyTransmit(uint32_t id, const uint8_t* rgb, uint32_t w, uint32_t h);
std::string kittyPlace(uint32_t id, int cols, int rows);
std::string kittyDelete(uint32_t id);

// iTerm2 (also WezTerm): a PNG scaled into a cols x rows cell box at the cursor.
std::string itermImage(const std::vector<uint8_t>& png, int cols, int rows);

// Cursor to 0-based column x, row y; save and restore around an image.
std::string cursorTo(int x, int y);
inline const char* kSaveCursor = "\0337";
inline const char* kRestoreCursor = "\0338";

// Size of one character cell in screen pixels (for Sixel), from the terminal
// when it reports it, else a conservative 8 x 16.
struct CellSize {
    int width = 8, height = 16;
};
CellSize cellSize();

}  // namespace craw::tui
