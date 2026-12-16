// Dev-инструмент: ASCII-превью встроенного шрифта (не тест, не в ctest).
//
// Рисует образцы текста в буфер hud::DrawText и печатает его символами
// '#'/'.' с разделителем '|' на границе каждого глифа — так удобно
// проверять форму и выравнивание без окна и без PNG.
// Сборка: цель font_preview (src/hud.cpp, без SDL).
//
// Запуск: font_preview.exe [scale] [substring]

#include "font.h"
#include "hud.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

// Декодирование UTF-8 для разметки границ (в hud.cpp то же самое).
int NextCp(const char* p, uint32_t& cp)
{
    const unsigned char* s = reinterpret_cast<const unsigned char*>(p);
    const unsigned char b0 = s[0];
    if (b0 < 0x80) { cp = b0; return 1; }
    int len = 0;
    uint32_t minCp = 0;
    if ((b0 & 0xE0) == 0xC0) { len = 2; cp = b0 & 0x1F; minCp = 0x80; }
    else if ((b0 & 0xF0) == 0xE0) { len = 3; cp = b0 & 0x0F; minCp = 0x800; }
    else if ((b0 & 0xF8) == 0xF0) { len = 4; cp = b0 & 0x07; minCp = 0x10000; }
    else { cp = 0xFFFD; return 1; }
    for (int i = 1; i < len; ++i) {
        if ((s[i] & 0xC0) != 0x80) { cp = 0xFFFD; return 1; }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    if (cp < minCp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        cp = 0xFFFD;
        return 1;
    }
    return len;
}

void PrintText(const char* text, int scale)
{
    const int pad = 2;
    const int w = hud::TextWidth(text, scale) + pad * 2;
    const int h = hud::TextHeight(text, scale) + pad;
    if (w <= 0 || h <= 0)
        return;

    // Начала глифов в пикселях (для разделителей '|' в выводе).
    std::vector<char> start(static_cast<size_t>(w) + 1, 0);
    {
        int cx = pad;
        for (const char* p = text; *p && cx <= w; ) {
            if (*p == '\n') {
                ++p;
                cx = pad;
                continue;
            }
            uint32_t cp = 0;
            p += NextCp(p, cp);
            if (cx >= 0 && cx <= w)
                start[static_cast<size_t>(cx)] = 1;
            const font::Glyph* g = font::Find(cp);
            cx += ((g ? g->w : 5) + font::kSpace) * scale;
        }
    }

    std::vector<uint32_t> buf(static_cast<size_t>(w) * h, 0);
    hud::DrawText(buf.data(), w, h, text, pad, 1, 0xFFFFFFFFu, scale);
    std::printf("--- \"%s\"  (%dx%d, scale %d)\n", text, w, h, scale);
    for (int y = 0; y < h; ++y) {
        std::string line;
        for (int x = 0; x < w; ++x) {
            if (start[static_cast<size_t>(x)])
                line += '|';
            line += buf[static_cast<size_t>(y) * w + x] ? '#' : '.';
        }
        while (!line.empty() && (line.back() == '.' || line.back() == '|'))
            line.pop_back();
        std::printf("%s\n", line.c_str());
    }
    std::printf("\n");
}

} // namespace

int main(int argc, char** argv)
{
    const int scale = (argc > 1) ? std::atoi(argv[1]) : 1;
    if (scale < 1) {
        std::fprintf(stderr, "scale must be >= 1\n");
        return 1;
    }
    const char* filter = (argc > 2) ? argv[2] : nullptr;

    const char* samples[] = {
        "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ",
        "abcdefghij", "klmnopqrst", "uvwxyz",
        "0123456789", "!?.,:;()[]{}", "<>+-=*/%_|",
        "«»—–…",
        "АБВГДЕЁЖЗ", "ИЙКЛМНОПР", "СТУФХЦЧШЩ", "ЪЫЬЭЮЯ",
        "абвгдеёжз", "ийклмнопр", "стуфхцчшщ", "ъыьэюя",
        "«Привет, мир!»",
        "ЗДОРОВЬЕ: 100",
        "КЛЮЧ: есть",
        "Z: огонь  X: действие",
        "УРОВЕНЬ: нет",
        "Патроны 24/60",
        "Он сказал:",
        "«Иди за мной».",
    };
    for (const char* s : samples) {
        if (filter && !std::strstr(s, filter))
            continue;
        PrintText(s, scale);
    }
    return 0;
}
