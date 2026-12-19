// test_atlas.cpp — headless-проверка production-кода TextureTable +
// BlitTexture (без SDL, без копии алгоритма из renderer.cpp).
//
// Сборка через CMake: цель test_atlas (src/texture.cpp).
// Запуск: ctest -C Release  (путь к атласу передаётся аргументом).

#include "texture.h"

// Только объявления stb: реализация уже в texture.cpp.
#include "stb_image.h"

#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

constexpr int kWidth  = 320;
constexpr int kHeight = 200;
constexpr int kTile   = 64;

int g_fails = 0;

void Check(bool ok, const char* name)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        ++g_fails;
}

void CheckEq(uint32_t got, uint32_t expect, const char* name)
{
    if (got != expect) {
        std::printf("FAIL %s: got %08X expect %08X\n", name, got, expect);
        ++g_fails;
    } else {
        std::printf("PASS: %s\n", name);
    }
}

// --- Минимальный PNG-энкодер (RGBA8, фиксированный Huffman-блок) ---
// Нужен, чтобы проверить порядок каналов на синтетическом PNG: в реальном
// атласе нет чисто красных/синих пикселей.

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

// Чанк PNG: длина (BE), тип, данные, CRC32(тип+данные).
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

// 8x8 RGBA-PNG: (0,0) — чисто красный, (1,0) — чисто синий,
// остальные пиксели прозрачные.
std::vector<uint8_t> MakeTestPng(int w, int h)
{
    std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
    rgba[0 * 4 + 0] = 255; rgba[0 * 4 + 3] = 255; // (0,0) красный
    rgba[1 * 4 + 2] = 255; rgba[1 * 4 + 3] = 255; // (1,0) синий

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
    // Биты кода пишутся старшим первым — так их читает декодер stb_image
    // (его fast-таблица индексирована по bit_reverse(code, len)).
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

} // namespace

int main(int argc, char** argv)
{
    const char* atlasPath = (argc > 1) ? argv[1] : "atlases/atlas.png";

    // --- 1. Порядок каналов через production LoadAtlasFromMemory.
    // 8x8 PNG, tileSize=8 -> ровно одна текстура ID 1.
    {
        std::vector<uint8_t> png = MakeTestPng(8, 8);
        TextureTable tt;
        Check(tt.LoadAtlasFromMemory(png.data(), int(png.size()), 8, 1),
              "synthetic PNG loaded as atlas");
        Check(tt.Width(1) == 8 && tt.Height(1) == 8, "synthetic tile is 8x8");
        const Texture* t = tt.Get(1);
        Check(t != nullptr, "synthetic texture ID 1 exists");
        if (t) {
            CheckEq(t->rgba[0], 0xFFFF0000, "pure red -> 0xFFFF0000");
            CheckEq(t->rgba[1], 0xFF0000FF, "pure blue -> 0xFF0000FF");

            std::vector<uint32_t> buf(kWidth * kHeight, 0);
            BlitTexture(buf.data(), kWidth, kHeight, *t, 0, 0);
            CheckEq(buf[0], 0xFFFF0000, "red pixel in frame buffer");
            CheckEq(buf[1], 0xFF0000FF, "blue pixel in frame buffer");
        }
    }

    // --- 2. Реальный атлас: ID 1..100, BlitTexture по нативному размеру.
    TextureTable tt;
    Check(tt.LoadAtlas(atlasPath, kTile, 1), "real atlas loaded (IDs 1..100)");
    Check(tt.Count() == 100, "real atlas: 100 textures");
    const Texture* t0 = tt.Get(1);
    const Texture* t1 = tt.Get(2);
    Check(t0 && t1, "real atlas: textures 1 and 2 exist");
    if (!t0 || !t1)
        return 1;

    std::vector<uint32_t> buf(kWidth * kHeight, 0);
    BlitTexture(buf.data(), kWidth, kHeight, *t0, 10, 10);
    BlitTexture(buf.data(), kWidth, kHeight, *t1, 80, 10);

    CheckEq(buf[(10 + 0)  * kWidth + (10 + 0)],  t0->rgba[0],  "tile 1 topleft");
    CheckEq(buf[(10 + 63) * kWidth + (10 + 63)], t0->rgba[63 * kTile + 63],
            "tile 1 botright");
    CheckEq(buf[(10 + 32) * kWidth + (10 + 32)], t0->rgba[32 * kTile + 32],
            "tile 1 center");
    CheckEq(buf[(10 + 0)  * kWidth + (80 + 0)],  t1->rgba[0],  "tile 2 topleft");
    CheckEq(buf[(10 + 63) * kWidth + (80 + 63)], t1->rgba[63 * kTile + 63],
            "tile 2 botright");

    // Нерисованная область остаётся чёрной.
    CheckEq(buf[0], 0u, "origin untouched");
    CheckEq(buf[199 * kWidth + 319], 0u, "bottom-right untouched");

    // Клиппинг справа: тайл при x=300 рисуется только 20 колонок.
    std::vector<uint32_t> buf2(kWidth * kHeight, 0);
    BlitTexture(buf2.data(), kWidth, kHeight, *t0, 300, 0);
    CheckEq(buf2[0 * kWidth + 300], t0->rgba[0],  "clip-right first col");
    CheckEq(buf2[0 * kWidth + 319], t0->rgba[19], "clip-right last col");
    CheckEq(buf2[63 * kWidth + 319], t0->rgba[63 * kTile + 19], "clip-right bottom");

    // Клиппинг сверху/слева: тайл при x=-10, y=-10 — рисуется с (0,0).
    std::vector<uint32_t> buf3(kWidth * kHeight, 0);
    BlitTexture(buf3.data(), kWidth, kHeight, *t0, -10, -10);
    CheckEq(buf3[0], t0->rgba[10 * kTile + 10], "clip-topleft origin");

    // Нет текстуры по ID — no-op.
    std::vector<uint32_t> buf4(kWidth * kHeight, 0);
    const Texture* missing = tt.Get(100 + 1);
    Check(missing == nullptr, "ID 101 missing");
    if (missing)
        BlitTexture(buf4.data(), kWidth, kHeight, *missing, 0, 0);
    CheckEq(buf4[0], 0u, "missing texture is no-op");

    std::printf("\n%s: %d failure(s)\n", g_fails == 0 ? "PASS" : "FAIL", g_fails);
    return g_fails == 0 ? 0 : 1;
}
