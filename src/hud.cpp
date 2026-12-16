#include "hud.h"

#include "font.h"

#include <cstddef>

namespace {

// ---------------------------------------------------------------------------
// UTF-8 (TDD §8.6): строки в картридже — UTF-8, AngelScript передаёт байты
// как есть. Декодируем вручную: без locale, без wchar_t/codecvt и без
// аллокаций — одинаково на MSVC, GCC, ARM и в libretro-ядре.
//
// Возвращает длину последовательности в байтах (1..4). Битая, неполная,
// overlong-последовательность, суррогат или значение > U+10FFFF дают
// U+FFFD и длину 1 (ресинхронизация на следующем байте).
// ---------------------------------------------------------------------------
int NextCodepoint(const char* p, uint32_t& cp)
{
    const unsigned char* s = reinterpret_cast<const unsigned char*>(p);
    const unsigned char b0 = s[0];
    if (b0 < 0x80) {
        cp = b0;
        return 1;
    }

    int len = 0;
    uint32_t minCp = 0;
    if ((b0 & 0xE0) == 0xC0) { len = 2; cp = b0 & 0x1F; minCp = 0x80; }
    else if ((b0 & 0xF0) == 0xE0) { len = 3; cp = b0 & 0x0F; minCp = 0x800; }
    else if ((b0 & 0xF8) == 0xF0) { len = 4; cp = b0 & 0x07; minCp = 0x10000; }
    else { cp = 0xFFFD; return 1; }

    for (int i = 1; i < len; ++i) {
        // s[i] == 0 (конец строки) тоже сюда попадает: за буфер не читаем.
        if ((s[i] & 0xC0) != 0x80) { cp = 0xFFFD; return 1; }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    if (cp < minCp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        cp = 0xFFFD;
        return 1;
    }
    return len;
}

const font::Glyph& GlyphFor(uint32_t cp)
{
    const font::Glyph* g = font::Find(cp);
    return g ? *g : font::Fallback();
}

inline void PutPixel(uint32_t* pixels, int w, int h, int x, int y, uint32_t color)
{
    if (x < 0 || y < 0 || x >= w || y >= h)
        return;
    pixels[static_cast<size_t>(y) * w + x] = color;
}

} // namespace

namespace hud {

int TextWidth(const char* text, int scale)
{
    if (scale < 1)
        scale = 1;
    int maxLine = 0;   // ширина строки в px (без последнего зазора)
    int line = 0;
    for (const char* p = text; p && *p; ) {
        if (*p == '\n') {
            if (line > maxLine)
                maxLine = line;
            line = 0;
            ++p;
            continue;
        }
        uint32_t cp = 0;
        p += NextCodepoint(p, cp);
        line += GlyphFor(cp).w + kGlyphSpacing;
    }
    if (line > maxLine)
        maxLine = line;
    if (maxLine == 0)
        return 0;
    return (maxLine - kGlyphSpacing) * scale;
}

int TextHeight(int scale)
{
    if (scale < 1)
        scale = 1;
    return kGlyphH * scale;
}

int TextHeight(const char* text, int scale)
{
    if (scale < 1)
        scale = 1;
    int lines = 1;
    for (const char* p = text; p && *p; ++p)
        if (*p == '\n')
            ++lines;
    return lines * kGlyphH * scale;
}

void DrawText(uint32_t* pixels, int w, int h, const char* text,
              int x, int y, uint32_t color, int scale)
{
    if (!pixels || !text || w <= 0 || h <= 0)
        return;
    if (scale < 1)
        scale = 1;
    int cx = x;
    int cy = y;
    for (const char* p = text; *p; ) {
        if (*p == '\n') {
            cx = x;
            cy += kGlyphH * scale;
            ++p;
            continue;
        }
        uint32_t cp = 0;
        const int len = NextCodepoint(p, cp);
        p += len;
        const font::Glyph& glyph = GlyphFor(cp);
        for (int gy = 0; gy < kGlyphH; ++gy) {
            const uint8_t row = glyph.rows[gy];
            if (row == 0)
                continue;
            for (int gx = 0; gx < glyph.w; ++gx) {
                if ((row & (1 << (glyph.w - 1 - gx))) == 0)
                    continue;
                // Масштабируемый пиксель: блок scale x scale.
                for (int dy = 0; dy < scale; ++dy)
                    for (int dx = 0; dx < scale; ++dx)
                        PutPixel(pixels, w, h, cx + gx * scale + dx,
                                 cy + gy * scale + dy, color);
            }
        }
        cx += (glyph.w + kGlyphSpacing) * scale;
    }
}

void FillRect(uint32_t* pixels, int w, int h,
              int x, int y, int rw, int rh, uint32_t color)
{
    if (!pixels || w <= 0 || h <= 0 || rw <= 0 || rh <= 0)
        return;
    const uint8_t a = static_cast<uint8_t>((color >> 24) & 0xFF);
    if (a == 0)
        return; // прозрачный — ничего не меняем
    if (a == 255) {
        for (int py = y; py < y + rh; ++py) {
            if (py < 0 || py >= h)
                continue;
            for (int px = x; px < x + rw; ++px) {
                if (px < 0 || px >= w)
                    continue;
                pixels[static_cast<size_t>(py) * w + px] = color;
            }
        }
        return;
    }
    // Полупрозрачный: RGB смешиваем, итог A=255.
    const uint32_t r = (color >> 16) & 0xFF;
    const uint32_t g = (color >> 8) & 0xFF;
    const uint32_t b = color & 0xFF;
    for (int py = y; py < y + rh; ++py) {
        if (py < 0 || py >= h)
            continue;
        for (int px = x; px < x + rw; ++px) {
            if (px < 0 || px >= w)
                continue;
            uint32_t dst = pixels[static_cast<size_t>(py) * w + px];
            const uint32_t dr = (dst >> 16) & 0xFF;
            const uint32_t dg = (dst >> 8) & 0xFF;
            const uint32_t db = dst & 0xFF;
            const uint32_t nr = (r * a + dr * (255 - a)) / 255;
            const uint32_t ng = (g * a + dg * (255 - a)) / 255;
            const uint32_t nb = (b * a + db * (255 - a)) / 255;
            pixels[static_cast<size_t>(py) * w + px] =
                0xFF000000u | (nr << 16) | (ng << 8) | nb;
        }
    }
}

void DrawBitmap(uint32_t* pixels, int w, int h,
                const char* bits, int x, int y, uint32_t color)
{
    if (!pixels || !bits || w <= 0 || h <= 0)
        return;
    int row = 0;
    int col = 0;
    for (const char* p = bits; *p; ++p) {
        switch (*p) {
        case '0':
            ++col;
            break;
        case '1':
            PutPixel(pixels, w, h, x + col, y + row, color);
            ++col;
            break;
        case '/':
        case '\n':
            row += 1;
            col = 0;
            break;
        default:
            break; // прочие символы игнорируем
        }
    }
}

} // namespace hud
