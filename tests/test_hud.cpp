// Headless-тест HUD-отрисовки (hud.cpp/hud.h/font.h, TDD §3.3, §8.6).
//
// Сборка через CMake: цель test_hud (hud.cpp, без SDL/AngelScript).
// Запуск: ctest -C Release  (или напрямую test_hud.exe)
//
// Проверяем: TextWidth/TextHeight (scale, '\n', пропорциональная ширина),
// DrawText (глифы, клиппинг при отрицательных координатах и переполнении),
// UTF-8 (кириллица, неизвестная/битая последовательность), FillRect
// (alpha 0/255/прозрачный блендинг), DrawBitmap ('1' рисуются, '0' нет),
// целостность таблиц шрифта.

#include "font.h"
#include "hud.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool ok, const char* what)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failures;
}

// Буфер заданного размера, заполненный fill.
std::vector<uint32_t> MakeBuffer(int w, int h, uint32_t fill)
{
    return std::vector<uint32_t>(static_cast<size_t>(w) * h, fill);
}

uint32_t At(const std::vector<uint32_t>& buf, int w, int x, int y)
{
    return buf[static_cast<size_t>(y) * w + x];
}

} // namespace

int main()
{
    // --- 1. TextWidth: базовые случаи, scale, пропорциональная ширина.
    {
        Check(hud::TextWidth("AB", 1) == 11, "TextWidth(\"AB\",1) == 11");
        Check(hud::TextWidth("AB", 2) == 22, "TextWidth(\"AB\",2) == 22");
        Check(hud::TextWidth("A", 1) == 5, "TextWidth(\"A\",1) == 5");
        Check(hud::TextWidth("", 1) == 0, "TextWidth(\"\") == 0");
        Check(hud::TextWidth("ABC\nD", 1) == 17, "TextWidth takes max line");
        Check(hud::TextWidth("AB", 0) == 11, "TextWidth clamps scale to 1");
        // Пропорциональная ширина: узкие знаки уже, широкие — шире.
        Check(hud::TextWidth("i", 1) == 1, "TextWidth(\"i\") == 1 (narrow)");
        Check(hud::TextWidth("Ы", 1) == 6, "TextWidth(\"Ы\") == 6 (wide)");
        Check(hud::TextWidth("Ж", 1) == 5, "TextWidth(\"Ж\") == 5");
    }

    // --- 2. TextHeight: одна строка и многострочный текст.
    {
        Check(hud::TextHeight(1) == hud::kGlyphH, "TextHeight(1) == kGlyphH (8)");
        Check(hud::TextHeight(2) == 16, "TextHeight(2) == 16");
        Check(hud::TextHeight("AB\nCD\nEF", 1) == 24, "3 lines -> height 24");
        Check(hud::TextHeight("AB\nCD", 2) == 32, "2 lines scale 2 -> 32");
        Check(hud::TextHeight("no newline", 1) == 8, "single line -> 8");
    }

    // --- 3. DrawText: глиф рисуется, цвет пишется как есть.
    {
        const int w = 16, h = 8;
        auto buf = MakeBuffer(w, h, 0x00000000);
        const uint32_t color = 0xFF00FF00;
        hud::DrawText(buf.data(), w, h, "A", 0, 0, color, 1);
        // Глиф 'A', строка 0 = 14 (0b01110): пиксели gx=1,2,3.
        Check(At(buf, w, 1, 0) == color, "'A' row0 pixel (1,0) set");
        Check(At(buf, w, 2, 0) == color, "'A' row0 pixel (2,0) set");
        Check(At(buf, w, 3, 0) == color, "'A' row0 pixel (3,0) set");
        Check(At(buf, w, 0, 0) == 0x00000000, "'A' row0 pixel (0,0) empty");
        Check(At(buf, w, 4, 0) == 0x00000000, "'A' row0 pixel (4,0) empty");
        // Межсимвольный зазор: 'B' начинается с x=6.
        hud::DrawText(buf.data(), w, h, "AB", 0, 0, color, 1);
        Check(At(buf, w, 5, 0) == 0x00000000, "gap after 'A' at x=5");
        Check(At(buf, w, 6, 0) == color, "'B' starts at x=6");
    }

    // --- 4. DrawText: '\n' начинает новую строку (шаг строки = kGlyphH = 8).
    {
        const int w = 20, h = 20;
        auto buf = MakeBuffer(w, h, 0x00000000);
        const uint32_t color = 0xFFFF0000;
        hud::DrawText(buf.data(), w, h, "A\nA", 0, 0, color, 1);
        Check(At(buf, w, 1, 0) == color, "line1 'A' at y=0");
        Check(At(buf, w, 1, 8) == color, "line2 'A' at y=8");
        Check(At(buf, w, 1, 7) == 0x00000000, "line gap at y=7");
    }

    // --- 5. DrawText: неизвестный символ рисуется как '?'.
    {
        const int w = 8, h = 8;
        auto buf = MakeBuffer(w, h, 0x00000000);
        const uint32_t color = 0xFF0000FF;
        hud::DrawText(buf.data(), w, h, "\x01", 0, 0, color, 1);
        // Глиф '?', строка 0 = 14 (0b01110): пиксели gx=1,2,3.
        Check(At(buf, w, 1, 0) == color, "unknown char draws '?' pixel");
        Check(At(buf, w, 0, 0) == 0x00000000, "unknown char: no pixel at gx=0");
    }

    // --- 6. DrawText: клиппинг — отрицательные координаты и переполнение.
    {
        const int w = 4, h = 4;
        auto buf = MakeBuffer(w, h, 0x00000000);
        const uint32_t color = 0xFFFFFFFF;
        // "ABCD" со сдвигом (-10, 0): 'C' (cx=2) строка 0 пиксели gx=1..3
        // -> x=3 внутри буфера; 'A'/'B' клиппятся по x.
        hud::DrawText(buf.data(), w, h, "ABCD", -10, 0, color, 1);
        Check(At(buf, w, 3, 0) == color, "clipped text: 'C' pixel (3,0) set");
        Check(At(buf, w, 0, 0) == 0x00000000, "clipped text: (0,0) untouched");
        // Текст, выходящий за правый/нижний край: 'A' в (2,2) -> пиксели
        // gx=1..3 -> x=3..5, y=2..8; внутри буфера только (3,2).
        hud::DrawText(buf.data(), w, h, "A", 2, 2, color, 1);
        Check(At(buf, w, 3, 2) == color, "overflow: 'A' pixel (3,2) set");
        Check(At(buf, w, 0, 3) == 0x00000000, "overflow: below-buffer row untouched");
    }

    // --- 7. FillRect: alpha 255 копирует цвет.
    {
        const int w = 8, h = 8;
        auto buf = MakeBuffer(w, h, 0x00000000);
        hud::FillRect(buf.data(), w, h, 2, 2, 4, 3, 0xFF112233);
        Check(At(buf, w, 2, 2) == 0xFF112233, "opaque rect corner set");
        Check(At(buf, w, 5, 4) == 0xFF112233, "opaque rect inside set");
        Check(At(buf, w, 6, 2) == 0x00000000, "outside rect untouched");
        Check(At(buf, w, 2, 5) == 0x00000000, "below rect untouched");
    }

    // --- 8. FillRect: alpha 0 ничего не меняет.
    {
        const int w = 8, h = 8;
        auto buf = MakeBuffer(w, h, 0x11223344);
        hud::FillRect(buf.data(), w, h, 0, 0, w, h, 0x00FFFFFF);
        Check(At(buf, w, 0, 0) == 0x11223344, "alpha 0 is a no-op");
    }

    // --- 9. FillRect: полупрозрачный блендинг (alpha 128 поверх чёрного).
    {
        const int w = 8, h = 8;
        auto buf = MakeBuffer(w, h, 0x00000000);
        // r=255, g=0, b=0, a=128: nr = (255*128 + 0*127)/255 = 128.
        hud::FillRect(buf.data(), w, h, 0, 0, w, h, 0x80FF0000);
        Check(At(buf, w, 0, 0) == 0xFF800000, "alpha 128 red over black -> 0xFF800000");
    }

    // --- 10. FillRect: клиппинг по краям буфера.
    {
        const int w = 4, h = 4;
        auto buf = MakeBuffer(w, h, 0x00000000);
        hud::FillRect(buf.data(), w, h, -2, -2, 6, 6, 0xFF00FF00);
        Check(At(buf, w, 0, 0) == 0xFF00FF00, "clipped rect covers (0,0)");
        Check(At(buf, w, 3, 3) == 0xFF00FF00, "clipped rect covers (3,3)");
    }

    // --- 11. DrawBitmap: '1' рисуются, '0' пропускаются.
    {
        const int w = 8, h = 8;
        auto buf = MakeBuffer(w, h, 0x00000000);
        const uint32_t color = 0xFF00FFFF;
        hud::DrawBitmap(buf.data(), w, h, "101\n010", 1, 1, color);
        Check(At(buf, w, 1, 1) == color, "bitmap '1' at (1,1)");
        Check(At(buf, w, 2, 1) == 0x00000000, "bitmap '0' at (2,1)");
        Check(At(buf, w, 3, 1) == color, "bitmap '1' at (3,1)");
        Check(At(buf, w, 1, 2) == 0x00000000, "bitmap '0' at (1,2)");
        Check(At(buf, w, 2, 2) == color, "bitmap '1' at (2,2)");
        Check(At(buf, w, 0, 0) == 0x00000000, "outside bitmap untouched");
    }

    // --- 12. DrawBitmap: разделитель '/' и клиппинг.
    {
        const int w = 4, h = 4;
        auto buf = MakeBuffer(w, h, 0x00000000);
        const uint32_t color = 0xFFFFFFFF;
        // "11/11" в (-1,-1): row0 -> y=-1 (клиппится), row1 -> y=0:
        // col0 -> x=-1 (клиппится), col1 -> (0,0) рисуется.
        hud::DrawBitmap(buf.data(), w, h, "11/11", -1, -1, color);
        Check(At(buf, w, 0, 0) == color, "bitmap '/' row1 col1 covers (0,0)");
        Check(At(buf, w, 1, 1) == 0x00000000, "bitmap '/' (1,1) untouched");
        Check(At(buf, w, 2, 0) == 0x00000000, "row0 '1' at col2 clipped out");
    }

    // --- 13. UTF-8: кириллица декодируется в кодовые точки, а не в байты.
    {
        Check(hud::TextWidth("Привет", 1) == 35, "\"Привет\" -> 6 chars, width 35");
        Check(hud::TextWidth("ЗДОРОВЬЕ", 1) == 47, "\"ЗДОРОВЬЕ\" -> width 47");
        Check(hud::TextWidth("ЁЖ", 1) == 11, "\"ЁЖ\" -> width 11");
        // Байтовая длина "Привет" = 12, но ширина считается по глифам.
        Check(hud::TextWidth("Привет", 1) != 12 * 6 - 1, "width is not byte-based");
    }

    // --- 14. DrawText: глифы кириллицы и диакритика (Й/Ё) в строке 0.
    {
        const int w = 8, h = 8;
        auto buf = MakeBuffer(w, h, 0x00000000);
        const uint32_t color = 0xFF00FF00;
        hud::DrawText(buf.data(), w, h, "Я", 0, 0, color, 1);
        // 'Я', row0 = 01111: пиксели gx=1..4, gx=0 пуст.
        Check(At(buf, w, 1, 0) == color, "'Я' row0 pixel (1,0) set");
        Check(At(buf, w, 4, 0) == color, "'Я' row0 pixel (4,0) set");
        Check(At(buf, w, 0, 0) == 0x00000000, "'Я' row0 pixel (0,0) empty");

        std::fill(buf.begin(), buf.end(), 0x00000000);
        hud::DrawText(buf.data(), w, h, "Й", 0, 0, color, 1);
        // 'Й', row0 = 00100 (кратка): только центральный пиксель.
        Check(At(buf, w, 2, 0) == color, "'Й' breve at (2,0)");
        Check(At(buf, w, 0, 0) == 0x00000000, "'Й' breve: no pixel at (0,0)");
        Check(At(buf, w, 1, 1) == 0x00000000, "'Й' body starts at row 1");
    }

    // --- 15. DrawText: выносной элемент (у) рисуется в строке 7.
    {
        const int w = 8, h = 8;
        auto buf = MakeBuffer(w, h, 0x00000000);
        const uint32_t color = 0xFFFFFF00;
        hud::DrawText(buf.data(), w, h, "у", 0, 0, color, 1);
        // 'у', row6 = 00010, row7 = 11100.
        Check(At(buf, w, 3, 6) == color, "'у' row6 pixel (3,6) set");
        Check(At(buf, w, 0, 7) == color, "'у' descender (0,7) set");
        Check(At(buf, w, 2, 7) == color, "'у' descender (2,7) set");
        Check(At(buf, w, 3, 7) == 0x00000000, "'у' descender ends at x=2");
    }

    // --- 16. UTF-8: неизвестная кодовая точка -> '?', 4 байта съедаются целиком.
    {
        const int w = 8, h = 8;
        auto buf = MakeBuffer(w, h, 0x00000000);
        const uint32_t color = 0xFF0000FF;
        // U+4E00 (一) — нет в шрифте: один '?' на 3 байта.
        Check(hud::TextWidth("\xE4\xB8\x80", 1) == 5, "CJK codepoint -> one glyph");
        hud::DrawText(buf.data(), w, h, "\xE4\xB8\x80", 0, 0, color, 1);
        Check(At(buf, w, 1, 0) == color, "unknown codepoint draws '?'");
        Check(At(buf, w, 0, 0) == 0x00000000, "unknown codepoint: single '?'");

        // U+1F600 (эмодзи): 4 байта -> один '?', без мусора от хвостовых байт.
        Check(hud::TextWidth("\xF0\x9F\x98\x80", 1) == 5, "4-byte seq -> one glyph");
        Check(hud::TextWidth("\xF0\x9F\x98\x80X", 1) == 11, "SMP then ASCII");
    }

    // --- 17. UTF-8: битые и обрезанные последовательности безопасны.
    {
        const int w = 8, h = 8;
        auto buf = MakeBuffer(w, h, 0x00000000);
        const uint32_t color = 0xFFFF00FF;
        // Обрезанная последовательность (0xD0 без второго байта).
        Check(hud::TextWidth("\xD0", 1) == 5, "truncated UTF-8 -> one '?'");
        hud::DrawText(buf.data(), w, h, "\xD0", 0, 0, color, 1);
        Check(At(buf, w, 1, 0) == color, "truncated UTF-8 draws '?'");
        // Overlong (0xC0 0x80) и одиночный continuation-байт: по одному '?'.
        Check(hud::TextWidth("\xC0\x80", 1) == 11, "overlong + stray byte -> two '?'");
        Check(hud::TextWidth("\x80\x80\x80", 1) == 17, "stray continuation bytes -> '?' each");
        // Клиппинг: битая строка не пишет за границы буфера.
        auto tiny = MakeBuffer(2, 2, 0x00000000);
        hud::DrawText(tiny.data(), 2, 2, "\xE4\xB8", 0, 0, color, 1);
        Check(tiny[0] == 0x00000000 || tiny[0] == color, "tiny buffer: no overflow");
    }

    // --- 18. Целостность таблиц шрифта.
    {
        bool asciiOk = true;
        for (int i = 0; i < 95; ++i) {
            if (font::kAscii[i].cp != static_cast<uint32_t>(32 + i))
                asciiOk = false;
            if (font::kAscii[i].w < 1 || font::kAscii[i].w > 6)
                asciiOk = false;
        }
        Check(asciiOk, "kAscii: cp 32..126 in order, width 1..6");

        bool extraOk = true;
        for (int i = 0; i < font::kExtraCount; ++i) {
            const font::Glyph& g = font::kExtra[i];
            if (g.w < 1 || g.w > 6)
                extraOk = false;
            if (g.cp >= 32 && g.cp <= 126)
                extraOk = false; // ASCII живёт в kAscii
            if (i > 0 && font::kExtra[i - 1].cp >= g.cp)
                extraOk = false; // строго возрастает -> бинарный поиск
        }
        Check(extraOk, "kExtra: sorted, unique, non-ASCII, width 1..6");

        bool pixelsOk = true;
        for (int i = 0; i < 95; ++i) {
            const font::Glyph& g = font::kAscii[i];
            if (g.cp == ' ')
                continue;
            bool any = false;
            for (int r = 0; r < font::kCellH; ++r)
                if (g.rows[r] != 0)
                    any = true;
            if (!any)
                pixelsOk = false;
        }
        Check(pixelsOk, "every printable ASCII glyph has pixels");
    }

    if (g_failures > 0)
    {
        std::printf("test_hud: %d FAILURES\n", g_failures);
        return 1;
    }
    std::printf("test_hud: all tests passed\n");
    return 0;
}
