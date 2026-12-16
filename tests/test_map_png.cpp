// test_map_png.cpp — headless-проверка загрузки карты из map.png (Phase 4c).
//
// Сборка через CMake: цель test_map_png (src/map_png.cpp + src/texture.cpp).
// Запуск: ctest -C Release.
//
// Проверяем: синтетический PNG -> WorldMap (квантизация в Sweetie16),
// приоритет map.png над __map__ (ApplyMapPng), ошибки (размер > 256, цвет
// вне палитры), fallback на __map__ при невалидном map.png.
//
// ВАЖНО: «нет стены» = палитровый индекс 0 (цвет 0xFF1A1C2C), НЕ чёрный.
// Пустые клетки PNG заполняем цветом палитры 0, иначе они уйдут в
// "outside palette" (чёрный далёк от (26,28,44)).

#include "map_png.h"

// Только объявления stb_image: реализация уже в texture.cpp.
#include "stb_image.h"

#include "palette.h"

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool ok, const char* what)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failures;
}

bool Contains(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

// ---------------------------------------------------------------------------
// Минимальный PNG-энкодер (RGBA8, один фиксированный Huffman-блок).
// Переиспользует приём из tests/test_atlas.cpp: чтобы проверить квантизацию
// и порядок пикселей на синтетическом PNG (в реальном map.png таких нет).
// ---------------------------------------------------------------------------

uint32_t Crc32(const uint8_t* d, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= d[i];
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (-(c & 1u)));
    }
    return c ^ 0xFFFFFFFFu;
}

uint32_t Adler32(const uint8_t* d, size_t n)
{
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; ++i) {
        a = (a + d[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

void PutBE32(std::vector<uint8_t>& v, uint32_t x)
{
    v.push_back(uint8_t(x >> 24)); v.push_back(uint8_t(x >> 16));
    v.push_back(uint8_t(x >> 8));  v.push_back(uint8_t(x));
}

void PushChunk(std::vector<uint8_t>& v, const char type[4],
                const uint8_t* data, size_t n)
{
    PutBE32(v, uint32_t(n));
    for (int i = 0; i < 4; ++i)
        v.push_back(uint8_t(type[i]));
    std::vector<uint8_t> crcin;
    crcin.insert(crcin.end(), v.end() - 4, v.end()); // тип
    crcin.insert(crcin.end(), data, data + n);
    v.insert(v.end(), data, data + n);
    PutBE32(v, Crc32(crcin.data(), crcin.size()));
}

// RGBA -> PNG-байты. rgba: w*h*4, row-major (R,G,B,A).
std::vector<uint8_t> MakePng(int w, int h, const std::vector<uint8_t>& rgba)
{
    // Сканлайны с байтом фильтра 0.
    std::vector<uint8_t> raw;
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        const uint8_t* row = rgba.data() + size_t(y) * w * 4;
        raw.insert(raw.end(), row, row + w * 4);
    }

    std::vector<uint8_t> out;
    const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    out.insert(out.end(), sig, sig + 8);

    std::vector<uint8_t> ihdr;
    PutBE32(ihdr, uint32_t(w));
    PutBE32(ihdr, uint32_t(h));
    ihdr.push_back(8); // глубина 8 бит
    ihdr.push_back(6); // color type: RGBA
    ihdr.push_back(0); // сжатие
    ihdr.push_back(0); // фильтр
    ihdr.push_back(0); // interlace
    PushChunk(out, "IHDR", ihdr.data(), ihdr.size());

    // IDAT: zlib-обёртка + один фиксированный Huffman-блок (BFINAL=1, BTYPE=01).
    // Коды фиксированной таблицы RFC 1951: литералы 0..143 -> 8 бит
    // (0x30+лит), 144..255 -> 9 бит (0x190+(лит-144)), EOB (256) -> 7 бит (0).
    struct BitWriter {
        std::vector<uint8_t> out;
        int bits = 0;
        uint8_t cur = 0;
        void PutBit(int b) {
            cur |= uint8_t(b & 1) << bits;
            if (++bits == 8) { out.push_back(cur); cur = 0; bits = 0; }
        }
        void PutHeader(uint32_t code, int n) {
            for (int i = 0; i < n; ++i)
                PutBit((code >> i) & 1u);
        }
        void PutCode(uint32_t code, int n) {
            for (int i = n - 1; i >= 0; --i)
                PutBit((code >> i) & 1u);
        }
        void Flush() {
            if (bits > 0) { out.push_back(cur); cur = 0; bits = 0; }
        }
    };
    std::vector<uint8_t> idat;
    idat.push_back(0x78); idat.push_back(0x01);
    BitWriter bw;
    bw.PutHeader(0x03, 3); // BFINAL=1, BTYPE=01 -> биты 1,1,0
    for (uint8_t b : raw) {
        if (b <= 143) bw.PutCode(uint32_t(0x30 + b), 8);
        else          bw.PutCode(uint32_t(0x190 + (b - 144)), 9);
    }
    bw.PutCode(0, 7); // EOB
    bw.Flush();
    idat.insert(idat.end(), bw.out.begin(), bw.out.end());
    PutBE32(idat, Adler32(raw.data(), raw.size()));
    PushChunk(out, "IDAT", idat.data(), idat.size());

    PushChunk(out, "IEND", nullptr, 0);
    return out;
}

// ---------------------------------------------------------------------------
// Вспомогательные функции для тестов.
// ---------------------------------------------------------------------------

// Палитровый цвет Sweetie16[i] в RGBA-байты (альфа 255).
void PaletteRgba(int i, uint8_t& r, uint8_t& g, uint8_t& b)
{
    const uint32_t c = kSweetie16[i];
    r = uint8_t((c >> 16) & 0xFF);
    g = uint8_t((c >> 8) & 0xFF);
    b = uint8_t(c & 0xFF);
}

// Заполнить весь буфер RGBA цветом палитры palIdx (альфа 255).
// rgba.size() == w*h*4 байт; i — индекс пикселя (0..w*h-1).
void FillPalette(std::vector<uint8_t>& rgba, int palIdx)
{
    uint8_t r, g, b;
    PaletteRgba(palIdx, r, g, b);
    const size_t pixels = rgba.size() / 4;
    for (size_t i = 0; i < pixels; ++i) {
        rgba[i * 4 + 0] = r;
        rgba[i * 4 + 1] = g;
        rgba[i * 4 + 2] = b;
        rgba[i * 4 + 3] = 255;
    }
}

// Поставить один пиксель (x,y) цветом палитры palIdx.
void SetPixel(std::vector<uint8_t>& rgba, int w, int x, int y, int palIdx)
{
    uint8_t r, g, b;
    PaletteRgba(palIdx, r, g, b);
    const size_t i = size_t(y) * w + x;
    rgba[i * 4 + 0] = r;
    rgba[i * 4 + 1] = g;
    rgba[i * 4 + 2] = b;
    rgba[i * 4 + 3] = 255;
}

// Поставить один пиксель (x,y) произвольным RGB (альфа 255).
void SetPixelRaw(std::vector<uint8_t>& rgba, int w, int x, int y,
                  uint8_t r, uint8_t g, uint8_t b)
{
    const size_t i = size_t(y) * w + x;
    rgba[i * 4 + 0] = r;
    rgba[i * 4 + 1] = g;
    rgba[i * 4 + 2] = b;
    rgba[i * 4 + 3] = 255;
}

// Записать PNG-байты во временный файл; возвращает путь.
std::string WriteTempPng(const std::string& name, const std::vector<uint8_t>& png)
{
    const std::string path = "map_png_test_" + name;
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(png.data()), png.size());
    f.close();
    return path;
}

void RemoveTemp(const std::string& path)
{
    std::remove(path.c_str());
}

} // namespace

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0); // без буфера: вывод виден до краха

    // --- 1. Валидный map.png: квантизация в Sweetie16 -> WorldMap.
    {
        const int w = 4, h = 4;
        std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
        FillPalette(rgba, 0); // всё = «нет стены» (палитра 0)
        SetPixel(rgba, w, 1, 0, 1); // (1,0) стена ID 1
        SetPixel(rgba, w, 2, 0, 2); // (2,0) стена ID 2
        SetPixel(rgba, w, 3, 0, 5); // (3,0) стена ID 5
        // (0,1) — цвет чуть смещён от палитры 3 (в пределах допуска):
        // должен квантизироваться к ближайшему (индекс 3).
        {
            uint8_t r, g, b;
            PaletteRgba(3, r, g, b);
            SetPixelRaw(rgba, w, 0, 1, uint8_t(r + 5), g, b);
        }

        const std::string path = WriteTempPng("valid.png", MakePng(w, h, rgba));
        WorldMap map;
        std::string error;
        Check(LoadMapPng(path.c_str(), map, error), "valid map.png loads");
        Check(map.w == 4 && map.h == 4, "map is 4x4");
        Check(map.cells.size() == 16, "map has 16 cells");
        Check(map.cells[0] == 0, "cell (0,0) = 0 (no wall)");
        Check(map.cells[1] == 1, "cell (1,0) = 1");
        Check(map.cells[2] == 2, "cell (2,0) = 2");
        Check(map.cells[3] == 5, "cell (3,0) = 5");
        Check(map.cells[size_t(w) + 0] == 3, "cell (0,1) quantized to 3");
        RemoveTemp(path);
    }

    // --- 2. Ошибка размера: > 256 (проверка до квантизации).
    {
        const int w = 257, h = 1; // валидный PNG, но w > 256 -> reject
        std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
        FillPalette(rgba, 0);
        const std::string path = WriteTempPng("big.png", MakePng(w, h, rgba));
        WorldMap map;
        std::string error;
        Check(!LoadMapPng(path.c_str(), map, error), "oversized map.png rejected");
        Check(Contains(error, "out of range"), "size error mentions range");
        RemoveTemp(path);
    }

    // --- 2b. Граничный валидный размер: 256x256 (максимум для map.png).
    {
        const int w = 256, h = 256;
        std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
        FillPalette(rgba, 0);
        SetPixel(rgba, w, 0, 0, 3); // одна стена в углу
        const std::string path = WriteTempPng("max.png", MakePng(w, h, rgba));
        WorldMap map;
        std::string error;
        Check(LoadMapPng(path.c_str(), map, error), "256x256 map.png loads");
        Check(map.w == 256 && map.h == 256, "256x256 map is right size");
        Check(map.cells.size() == size_t(256) * 256, "256x256 map has 65536 cells");
        Check(map.cells[0] == 3, "corner cell = 3");
        Check(map.cells[1] == 0, "adjacent cell = 0");
        RemoveTemp(path);
    }

    // --- 3. Ошибка цвета вне палитры.
    {
        const int w = 2, h = 1;
        std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
        FillPalette(rgba, 0);
        // (0,0) — чистый маджента (255,0,255): далеко от всех Sweetie16.
        SetPixelRaw(rgba, w, 0, 0, 255, 0, 255);
        // (1,0) — палитровый цвет 0.
        SetPixel(rgba, w, 1, 0, 0);
        const std::string path = WriteTempPng("badcolor.png", MakePng(w, h, rgba));
        WorldMap map;
        std::string error;
        const bool ok = LoadMapPng(path.c_str(), map, error);
        Check(!ok, "out-of-palette map.png rejected");
        Check(Contains(error, "outside Sweetie16 palette"),
              "color error mentions palette");
        RemoveTemp(path);
    }

    // --- 4. Приоритет map.png над __map__ (ApplyMapPng).
    {
        Cartridge c;
        c.map.w = 4; c.map.h = 4;
        c.map.cells.assign(16, 0);
        c.map.cells[1] = 9; // __map__: стена ID 9 в (1,0)
        c.mapFromDemo = false;

        const int w = 4, h = 4;
        std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
        FillPalette(rgba, 0);
        SetPixel(rgba, w, 1, 0, 7); // map.png: стена ID 7 в (1,0)

        const std::string path = WriteTempPng("override.png", MakePng(w, h, rgba));
        std::string logError;
        Check(ApplyMapPng(c, path.c_str(), logError),
              "map.png applied (overrides __map__)");
        Check(logError.empty(), "no error on valid map.png");
        Check(c.map.cells[1] == 7, "__map__ cell overridden by map.png");
        Check(!c.mapFromDemo, "mapFromDemo cleared");
        Check(c.warnings.size() >= 1 &&
              Contains(c.warnings.back(), "map.png overrides __map__"),
              "override warning added");
        RemoveTemp(path);
    }

    // --- 5. Нет map.png -> no-op (карта из __map__).
    {
        Cartridge c;
        c.map.w = 4; c.map.h = 4;
        c.map.cells.assign(16, 0);
        c.map.cells[1] = 9;
        const size_t warningsBefore = c.warnings.size();
        std::string logError;
        Check(!ApplyMapPng(c, "map_png_test_missing.png", logError),
              "absent map.png is a no-op");
        Check(logError.empty(), "no error for absent map.png");
        Check(c.map.cells[1] == 9, "__map__ untouched when map.png absent");
        Check(c.warnings.size() == warningsBefore,
              "no warning added when map.png absent");
    }

    // --- 6. Невалидный map.png -> fallback на __map__.
    {
        Cartridge c;
        c.map.w = 4; c.map.h = 4;
        c.map.cells.assign(16, 0);
        c.map.cells[1] = 9;

        const int w = 300, h = 300;
        std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
        FillPalette(rgba, 0);
        const std::string path = WriteTempPng("badsize.png", MakePng(w, h, rgba));
        std::string logError;
        Check(!ApplyMapPng(c, path.c_str(), logError),
              "invalid map.png not applied");
        Check(!logError.empty(), "error reported for invalid map.png");
        Check(c.map.cells[1] == 9, "__map__ kept on invalid map.png (fallback)");
        RemoveTemp(path);
    }

    std::printf("\n%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
