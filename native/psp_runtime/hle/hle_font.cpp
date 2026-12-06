// Clean-room MIT implementation of PSP sceLibFont HLE for Peace Walker Native.
// Supports SceFontInfo, SceFontCharInfo, and SceFontGlyphImage across all five
// PSP FontPixelFormat modes (4, 4Reversed, 8, 24, 32) using a built-in 8x8
// clean-room ASCII bitmap font scaled 2x to a 16x16 cell (no external TTF
// dependency and zero game-specific memory patches).
#include "psp_runtime/hle/hle_common.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace pw::hle {
namespace {

constexpr std::uint32_t kPixelFormat4 = 0u;
constexpr std::uint32_t kPixelFormat4Reversed = 1u;
constexpr std::uint32_t kPixelFormat8 = 2u;
constexpr std::uint32_t kPixelFormat24 = 3u;
constexpr std::uint32_t kPixelFormat32 = 4u;

constexpr std::uint32_t kLibraryHandle = 0x00F0F000u;
constexpr std::uint32_t kFontHandle = 0x00F0F100u;

constexpr int kCell = 16;
constexpr int kAscender = 13;
constexpr int kGlyphWidth = 14;
constexpr int kGlyphHeight = 16;
constexpr int kBaseWidth = 8;
constexpr int kBaseHeight = 8;

// Clean-room 8x8 bitmap rows (MSB = leftmost pixel) for printable ASCII 0x20..0x7E
// plus a fallback hollow box for non-ASCII / unknown glyphs.
using GlyphRows = std::array<std::uint8_t, 8>;

constexpr GlyphRows kFallbackGlyph = {0x7Eu, 0x42u, 0x42u, 0x42u, 0x42u, 0x42u, 0x7Eu, 0x00u};

constexpr std::array<GlyphRows, 95> kAscii8x8 = {{
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, // ' ' (0x20)
    {0x18, 0x18, 0x18, 0x18, 0x18, 0x00, 0x18, 0x00}, // '!'
    {0x66, 0x66, 0x24, 0x00, 0x00, 0x00, 0x00, 0x00}, // '"'
    {0x24, 0x7E, 0x24, 0x24, 0x7E, 0x24, 0x00, 0x00}, // '#'
    {0x18, 0x3E, 0x58, 0x3C, 0x1A, 0x7C, 0x18, 0x00}, // '$'
    {0x62, 0x64, 0x08, 0x10, 0x26, 0x46, 0x00, 0x00}, // '%'
    {0x38, 0x44, 0x38, 0x4A, 0x44, 0x3A, 0x00, 0x00}, // '&'
    {0x18, 0x18, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00}, // '\''
    {0x0C, 0x18, 0x30, 0x30, 0x30, 0x18, 0x0C, 0x00}, // '('
    {0x30, 0x18, 0x0C, 0x0C, 0x0C, 0x18, 0x30, 0x00}, // ')'
    {0x00, 0x24, 0x18, 0x7E, 0x18, 0x24, 0x00, 0x00}, // '*'
    {0x00, 0x18, 0x18, 0x7E, 0x18, 0x18, 0x00, 0x00}, // '+'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x30}, // ','
    {0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00}, // '-'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00}, // '.'
    {0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x00, 0x00}, // '/'
    {0x3C, 0x46, 0x4A, 0x52, 0x62, 0x3C, 0x00, 0x00}, // '0'
    {0x18, 0x38, 0x18, 0x18, 0x18, 0x7E, 0x00, 0x00}, // '1'
    {0x3C, 0x42, 0x0C, 0x30, 0x40, 0x7E, 0x00, 0x00}, // '2'
    {0x3C, 0x42, 0x1C, 0x02, 0x42, 0x3C, 0x00, 0x00}, // '3'
    {0x0C, 0x1C, 0x2C, 0x4C, 0x7E, 0x0C, 0x00, 0x00}, // '4'
    {0x7E, 0x40, 0x7C, 0x02, 0x42, 0x3C, 0x00, 0x00}, // '5'
    {0x3C, 0x40, 0x7C, 0x42, 0x42, 0x3C, 0x00, 0x00}, // '6'
    {0x7E, 0x02, 0x04, 0x08, 0x10, 0x10, 0x00, 0x00}, // '7'
    {0x3C, 0x42, 0x3C, 0x42, 0x42, 0x3C, 0x00, 0x00}, // '8'
    {0x3C, 0x42, 0x3E, 0x02, 0x04, 0x38, 0x00, 0x00}, // '9'
    {0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00, 0x00}, // ':'
    {0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x30, 0x00}, // ';'
    {0x06, 0x18, 0x60, 0x18, 0x06, 0x00, 0x00, 0x00}, // '<'
    {0x00, 0x00, 0x7E, 0x00, 0x7E, 0x00, 0x00, 0x00}, // '='
    {0x60, 0x18, 0x06, 0x18, 0x60, 0x00, 0x00, 0x00}, // '>'
    {0x3C, 0x42, 0x0C, 0x18, 0x00, 0x18, 0x00, 0x00}, // '?'
    {0x3C, 0x42, 0x5E, 0x56, 0x5E, 0x40, 0x3C, 0x00}, // '@'
    {0x18, 0x24, 0x42, 0x7E, 0x42, 0x42, 0x00, 0x00}, // 'A'
    {0x7C, 0x42, 0x7C, 0x42, 0x42, 0x7C, 0x00, 0x00}, // 'B'
    {0x3C, 0x42, 0x40, 0x40, 0x42, 0x3C, 0x00, 0x00}, // 'C'
    {0x78, 0x44, 0x42, 0x42, 0x44, 0x78, 0x00, 0x00}, // 'D'
    {0x7E, 0x40, 0x7C, 0x40, 0x40, 0x7E, 0x00, 0x00}, // 'E'
    {0x7E, 0x40, 0x7C, 0x40, 0x40, 0x40, 0x00, 0x00}, // 'F'
    {0x3C, 0x42, 0x40, 0x4E, 0x42, 0x3E, 0x00, 0x00}, // 'G'
    {0x42, 0x42, 0x7E, 0x42, 0x42, 0x42, 0x00, 0x00}, // 'H'
    {0x3C, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00, 0x00}, // 'I'
    {0x1E, 0x08, 0x08, 0x48, 0x48, 0x30, 0x00, 0x00}, // 'J'
    {0x42, 0x44, 0x78, 0x44, 0x42, 0x42, 0x00, 0x00}, // 'K'
    {0x40, 0x40, 0x40, 0x40, 0x40, 0x7E, 0x00, 0x00}, // 'L'
    {0x42, 0x66, 0x5A, 0x42, 0x42, 0x42, 0x00, 0x00}, // 'M'
    {0x42, 0x62, 0x52, 0x4A, 0x46, 0x42, 0x00, 0x00}, // 'N'
    {0x3C, 0x42, 0x42, 0x42, 0x42, 0x3C, 0x00, 0x00}, // 'O'
    {0x7C, 0x42, 0x7C, 0x40, 0x40, 0x40, 0x00, 0x00}, // 'P'
    {0x3C, 0x42, 0x42, 0x4A, 0x44, 0x3A, 0x00, 0x00}, // 'Q'
    {0x7C, 0x42, 0x7C, 0x48, 0x44, 0x42, 0x00, 0x00}, // 'R'
    {0x3C, 0x40, 0x3C, 0x02, 0x42, 0x3C, 0x00, 0x00}, // 'S'
    {0x7E, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00, 0x00}, // 'T'
    {0x42, 0x42, 0x42, 0x42, 0x42, 0x3C, 0x00, 0x00}, // 'U'
    {0x42, 0x42, 0x42, 0x24, 0x24, 0x18, 0x00, 0x00}, // 'V'
    {0x42, 0x42, 0x42, 0x5A, 0x66, 0x42, 0x00, 0x00}, // 'W'
    {0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x00, 0x00}, // 'X'
    {0x42, 0x24, 0x18, 0x18, 0x18, 0x18, 0x00, 0x00}, // 'Y'
    {0x7E, 0x04, 0x08, 0x10, 0x20, 0x7E, 0x00, 0x00}, // 'Z'
    {0x3C, 0x30, 0x30, 0x30, 0x30, 0x30, 0x3C, 0x00}, // '['
    {0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x00, 0x00}, // '\\'
    {0x3C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x3C, 0x00}, // ']'
    {0x18, 0x24, 0x42, 0x00, 0x00, 0x00, 0x00, 0x00}, // '^'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7E, 0x00}, // '_'
    {0x30, 0x18, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x00}, // '`'
    {0x00, 0x00, 0x3C, 0x02, 0x3E, 0x42, 0x3E, 0x00}, // 'a'
    {0x40, 0x40, 0x7C, 0x42, 0x42, 0x42, 0x7C, 0x00}, // 'b'
    {0x00, 0x00, 0x3C, 0x40, 0x40, 0x42, 0x3C, 0x00}, // 'c'
    {0x02, 0x02, 0x3E, 0x42, 0x42, 0x42, 0x3E, 0x00}, // 'd'
    {0x00, 0x00, 0x3C, 0x42, 0x7E, 0x40, 0x3C, 0x00}, // 'e'
    {0x0C, 0x10, 0x3C, 0x10, 0x10, 0x10, 0x10, 0x00}, // 'f'
    {0x00, 0x00, 0x3E, 0x42, 0x3E, 0x02, 0x3C, 0x00}, // 'g'
    {0x40, 0x40, 0x7C, 0x42, 0x42, 0x42, 0x42, 0x00}, // 'h'
    {0x18, 0x00, 0x38, 0x18, 0x18, 0x18, 0x3C, 0x00}, // 'i'
    {0x0C, 0x00, 0x1C, 0x0C, 0x0C, 0x4C, 0x38, 0x00}, // 'j'
    {0x40, 0x40, 0x44, 0x48, 0x70, 0x48, 0x44, 0x00}, // 'k'
    {0x38, 0x18, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00}, // 'l'
    {0x00, 0x00, 0x76, 0x49, 0x49, 0x49, 0x49, 0x00}, // 'm'
    {0x00, 0x00, 0x7C, 0x42, 0x42, 0x42, 0x42, 0x00}, // 'n'
    {0x00, 0x00, 0x3C, 0x42, 0x42, 0x42, 0x3C, 0x00}, // 'o'
    {0x00, 0x00, 0x7C, 0x42, 0x7C, 0x40, 0x40, 0x00}, // 'p'
    {0x00, 0x00, 0x3E, 0x42, 0x3E, 0x02, 0x02, 0x00}, // 'q'
    {0x00, 0x00, 0x5C, 0x62, 0x40, 0x40, 0x40, 0x00}, // 'r'
    {0x00, 0x00, 0x3E, 0x40, 0x3C, 0x02, 0x7C, 0x00}, // 's'
    {0x10, 0x10, 0x7C, 0x10, 0x10, 0x12, 0x0C, 0x00}, // 't'
    {0x00, 0x00, 0x42, 0x42, 0x42, 0x42, 0x3E, 0x00}, // 'u'
    {0x00, 0x00, 0x42, 0x42, 0x24, 0x24, 0x18, 0x00}, // 'v'
    {0x00, 0x00, 0x49, 0x49, 0x49, 0x49, 0x36, 0x00}, // 'w'
    {0x00, 0x00, 0x42, 0x24, 0x18, 0x24, 0x42, 0x00}, // 'x'
    {0x00, 0x00, 0x42, 0x42, 0x3E, 0x02, 0x3C, 0x00}, // 'y'
    {0x00, 0x00, 0x7E, 0x08, 0x10, 0x20, 0x7E, 0x00}, // 'z'
    {0x0C, 0x18, 0x18, 0x30, 0x18, 0x18, 0x0C, 0x00}, // '{'
    {0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00}, // '|'
    {0x30, 0x18, 0x18, 0x0C, 0x18, 0x18, 0x30, 0x00}, // '}'
    {0x00, 0x32, 0x4C, 0x00, 0x00, 0x00, 0x00, 0x00}, // '~'
}};

const GlyphRows &lookup_glyph(std::uint32_t code) {
    if (code >= 0x20u && code <= 0x7Eu) return kAscii8x8[code - 0x20u];
    return kFallbackGlyph;
}

void store_float(GuestMemory &memory, std::uint32_t address, float value) {
    std::uint32_t bits{};
    std::memcpy(&bits, &value, sizeof(bits));
    memory.store32(address, bits);
}

std::uint32_t to_fixed26(float value) {
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(value * 64.0f));
}

std::int32_t floor_div64(std::int32_t value) {
    return value >= 0 ? value / 64 : -((-value + 63) / 64);
}

void write_font_info(GuestMemory &memory, std::uint32_t address) {
    const float cell = static_cast<float>(kCell);
    const float ascender = static_cast<float>(kAscender);
    const float values[10] = {
        cell,            // max glyph width
        cell,            // max glyph height
        ascender,        // max ascender
        ascender - cell, // max descender
        0.0f,            // max left X
        ascender,        // max base Y
        cell / 2.0f,     // min centre X
        ascender,        // max top Y
        cell,            // max advance X
        cell,            // max advance Y
    };
    for (std::uint32_t i = 0; i < 10u; ++i) {
        memory.store32(address + i * 4u, to_fixed26(values[i]));
        store_float(memory, address + 40u + i * 4u, values[i]);
    }
    memory.store16(address + 80u, static_cast<std::uint16_t>(kCell));
    memory.store16(address + 82u, static_cast<std::uint16_t>(kCell));
    memory.store32(address + 84u, 0x10000u);
    memory.store32(address + 88u, 0u);
}

void write_char_info(GuestMemory &memory, std::uint32_t address, std::uint32_t code) {
    const int width = code == 0x20u ? 0 : kGlyphWidth;
    const int height = code == 0x20u ? 0 : kGlyphHeight;
    const float advance = code == 0x20u ? 8.0f : static_cast<float>(kCell);
    const auto put = [&](std::uint32_t offset, std::uint32_t value) { memory.store32(address + offset, value); };
    put(0u, static_cast<std::uint32_t>(width));
    put(4u, static_cast<std::uint32_t>(height));
    put(8u, 0u);                                                 // bitmap left
    put(12u, static_cast<std::uint32_t>(kAscender));             // bitmap top
    put(16u, to_fixed26(static_cast<float>(width)));
    put(20u, to_fixed26(static_cast<float>(height)));
    put(24u, to_fixed26(static_cast<float>(kAscender)));         // ascender
    put(28u, to_fixed26(static_cast<float>(kAscender - kCell))); // descender
    put(32u, 0u);                                                // bearing HX
    put(36u, to_fixed26(static_cast<float>(kAscender)));         // bearing HY
    put(40u, 0u);                                                // bearing VX
    put(44u, to_fixed26(static_cast<float>(kAscender)));         // bearing VY
    put(48u, to_fixed26(advance));                               // advance H
    put(52u, to_fixed26(static_cast<float>(kCell)));             // advance V
    memory.store16(address + 56u, 0u);                           // shadow flags
    memory.store16(address + 58u, 0u);                           // shadow id
}

void blit_glyph(GuestMemory &memory, std::uint32_t image_address, std::uint32_t code) {
    const std::uint32_t pixel_format = memory.load32(image_address);
    const auto x64 = static_cast<std::int32_t>(memory.load32(image_address + 4u));
    const auto y64 = static_cast<std::int32_t>(memory.load32(image_address + 8u));
    const std::uint32_t buffer_width = memory.load16(image_address + 12u);
    const std::uint32_t buffer_height = memory.load16(image_address + 14u);
    const std::uint32_t bytes_per_line = memory.load16(image_address + 16u);
    const std::uint32_t buffer = memory.load32(image_address + 20u);
    if (buffer == 0u || code == 0x20u) return;

    const std::int32_t x_origin = floor_div64(x64);
    const std::int32_t y_origin = floor_div64(y64) - kAscender;
    const GlyphRows &rows = lookup_glyph(code);

    for (int src_y = 0; src_y < kBaseHeight; ++src_y) {
        const std::uint8_t bits = rows[static_cast<std::size_t>(src_y)];
        if (bits == 0u) continue;
        for (int scale_y = 0; scale_y < 2; ++scale_y) {
            const std::int32_t y = y_origin + src_y * 2 + scale_y;
            if (y < 0 || static_cast<std::uint32_t>(y) >= buffer_height) continue;
            const std::uint32_t line = buffer + static_cast<std::uint32_t>(y) * bytes_per_line;
            for (int src_x = 0; src_x < kBaseWidth; ++src_x) {
                if ((bits & (0x80u >> src_x)) == 0u) continue;
                for (int scale_x = 0; scale_x < 2; ++scale_x) {
                    const std::int32_t x = x_origin + src_x * 2 + scale_x;
                    if (x < 0 || static_cast<std::uint32_t>(x) >= buffer_width) continue;
                    constexpr std::uint8_t kInk = 0xFFu;
                    switch (pixel_format) {
                    case kPixelFormat4:
                    case kPixelFormat4Reversed: {
                        const std::uint32_t at = line + static_cast<std::uint32_t>(x) / 2u;
                        const std::uint8_t existing = memory.load8(at);
                        const bool high = pixel_format == kPixelFormat4 ? ((x & 1) != 0) : ((x & 1) == 0);
                        const std::uint8_t old = high ? static_cast<std::uint8_t>(existing >> 4u) : (existing & 0x0Fu);
                        const std::uint8_t nibble = std::max(old, static_cast<std::uint8_t>(kInk >> 4u));
                        memory.store8(at,
                            high ? static_cast<std::uint8_t>((existing & 0x0Fu) | (nibble << 4u))
                                 : static_cast<std::uint8_t>((existing & 0xF0u) | nibble));
                        break;
                    }
                    case kPixelFormat8: {
                        const std::uint32_t at = line + static_cast<std::uint32_t>(x);
                        memory.store8(at, std::max(memory.load8(at), kInk));
                        break;
                    }
                    case kPixelFormat24: {
                        const std::uint32_t at = line + static_cast<std::uint32_t>(x) * 3u;
                        const std::uint8_t merged = std::max(memory.load8(at), kInk);
                        memory.store8(at, merged);
                        memory.store8(at + 1u, merged);
                        memory.store8(at + 2u, merged);
                        break;
                    }
                    case kPixelFormat32:
                    default: {
                        const std::uint32_t at = line + static_cast<std::uint32_t>(x) * 4u;
                        const std::uint8_t merged = std::max(static_cast<std::uint8_t>(memory.load32(at) >> 24u), kInk);
                        memory.store32(at, (static_cast<std::uint32_t>(merged) << 24u) | 0x00FFFFFFu);
                        break;
                    }
                    }
                }
            }
        }
    }
}

} // namespace

void register_font(HleRegistrar &hle) {
    hle.add("sceLibFont", "sceFontNewLib", [](Runtime &rt, AllegrexContext &ctx) {
        if (arg(ctx, 1) != 0u) rt.memory().store32(arg(ctx, 1), 0u);
        finish_hle(ctx, kLibraryHandle);
    });
    hle.add("sceLibFont", "sceFontDoneLib", [](Runtime &, AllegrexContext &ctx) { finish_hle(ctx, 0u); });
    hle.add("sceLibFont", "sceFontGetNumFontList", [](Runtime &rt, AllegrexContext &ctx) {
        if (arg(ctx, 1) != 0u) rt.memory().store32(arg(ctx, 1), 0u);
        finish_hle(ctx, 1u);
    });
    hle.add("sceLibFont", "sceFontFindOptimumFont", [](Runtime &rt, AllegrexContext &ctx) {
        if (arg(ctx, 2) != 0u) rt.memory().store32(arg(ctx, 2), 0u);
        finish_hle(ctx, 0u);
    });
    hle.add("sceLibFont", "sceFontOpen", [](Runtime &rt, AllegrexContext &ctx) {
        if (arg(ctx, 3) != 0u) rt.memory().store32(arg(ctx, 3), 0u);
        finish_hle(ctx, kFontHandle);
    });
    hle.add("sceLibFont", "sceFontClose", [](Runtime &, AllegrexContext &ctx) { finish_hle(ctx, 0u); });
    hle.add("sceLibFont", "sceFontGetFontInfo", [](Runtime &rt, AllegrexContext &ctx) {
        if (arg(ctx, 1) != 0u) write_font_info(rt.memory(), arg(ctx, 1));
        finish_hle(ctx, 0u);
    });
    hle.add("sceLibFont", "sceFontGetCharInfo", [](Runtime &rt, AllegrexContext &ctx) {
        if (arg(ctx, 2) != 0u) write_char_info(rt.memory(), arg(ctx, 2), arg(ctx, 1));
        finish_hle(ctx, 0u);
    });
    hle.add("sceLibFont", "sceFontGetCharGlyphImage", [](Runtime &rt, AllegrexContext &ctx) {
        if (arg(ctx, 2) != 0u) blit_glyph(rt.memory(), arg(ctx, 2), arg(ctx, 1));
        finish_hle(ctx, 0u);
    });
}

void reset_font_state() {}

} // namespace pw::hle
