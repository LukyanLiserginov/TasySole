// Headless-тест TextureTable (без SDL): атлас, ASCII-текстуры, палитра,
// конфликты ID, валидация и BlitTexture (production-код, а не копия).
//
// Сборка через CMake: цель test_texture (src/texture.cpp).
// Запуск: ctest -C Release  (путь к атласу передаётся аргументом).

#include "texture.h"

#include "palette.h"

// Только объявления stb: реализация уже в texture.cpp.
#include "stb_image.h"

#include <cstdint>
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

void CheckEq(int got, int expect, const char* what)
{
    char msg[256];
    std::snprintf(msg, sizeof(msg), "%s: got %d expect %d", what, got, expect);
    Check(got == expect, msg);
}

void CheckEq(uint32_t got, uint32_t expect, const char* what)
{
    char msg[256];
    std::snprintf(msg, sizeof(msg), "%s: got %08X expect %08X", what, got, expect);
    Check(got == expect, msg);
}

std::vector<unsigned char> ReadFile(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    return std::vector<unsigned char>(std::istreambuf_iterator<char>(in),
                                      std::istreambuf_iterator<char>());
}

bool ReadInts(const std::vector<unsigned char>& data, int& w, int& h)
{
    int comp = 0;
    return stbi_info_from_memory(data.data(), int(data.size()), &w, &h, &comp) != 0;
}

// ASCII-текстура size x size: символ в (x,y) = digits[(x+y) % 16].
std::string MakeAscii(int size)
{
    const char digits[] = "0123456789ABCDEF";
    std::string s;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x)
            s.push_back(digits[(x + y) % 16]);
        s.push_back('\n');
    }
    return s;
}

uint32_t AsciiColor(int x, int y)
{
    return kSweetie16[(x + y) % 16];
}

} // namespace

int main(int argc, char** argv)
{
    const char* atlasPath = (argc > 1) ? argv[1] : "atlases/atlas.png";
    const std::vector<unsigned char> atlasBytes = ReadFile(atlasPath);
    if (atlasBytes.empty()) {
        std::printf("FAIL: cannot read atlas %s\n", atlasPath);
        return 1;
    }
    int fileW = 0, fileH = 0;
    if (!ReadInts(atlasBytes, fileW, fileH)) {
        std::printf("FAIL: atlas is not a readable PNG\n");
        return 1;
    }

    // --- 1. Атлас: ID 1..100, нативный размер 64x64, ID 0 и 101 свободны
    // (атлас AtlasPNG — 640x640, сетка 10x10).
    TextureTable tt;
    Check(tt.LoadAtlas(atlasPath, 64, 1), "LoadAtlas(64, startId=1)");
    CheckEq(tt.Count(), 100, "LoadAtlas: count 100");
    CheckEq(tt.Width(1), 64, "Width(1)");
    CheckEq(tt.Height(1), 64, "Height(1)");
    CheckEq(tt.Width(100), 64, "Width(100)");
    Check(!tt.Get(0), "ID 0 reserved (not set)");
    Check(!tt.Get(101), "ID 101 not set after atlas 1..100");

    // Сверка нарезки/каналов с прямым stbi_load (RGBA -> ARGB8888).
    {
        int w = 0, h = 0, comp = 0;
        unsigned char* raw = stbi_load(atlasPath, &w, &h, &comp, 4);
        Check(raw != nullptr && w == fileW && h == fileH, "reference stbi_load");
        if (raw) {
            const int gridX = w / 64; // число тайлов по горизонтали
            auto expected = [raw, w](int x, int y) {
                const unsigned char* p = raw + ((size_t)y * w + x) * 4;
                return (uint32_t(p[3]) << 24) | (uint32_t(p[0]) << 16) |
                       (uint32_t(p[1]) << 8) | uint32_t(p[2]);
            };
            const Texture* t1 = tt.Get(1);
            const Texture* t100 = tt.Get(100);
            Check(t1 && t100, "atlas textures 1 and 100 exist");
            if (t1 && t100) {
                CheckEq(t1->rgba[0], expected(0, 0), "ID 1 pixel (0,0) matches PNG");
                CheckEq(t1->rgba[63 * 64 + 63], expected(63, 63),
                        "ID 1 pixel (63,63) matches PNG");
                // Тайл ID 100 — последний в сетке (строка gridY-1, колонка gridX-1).
                const int tx = 99 % gridX, ty = 99 / gridX;
                CheckEq(t100->rgba[0], expected(tx * 64, ty * 64),
                        "ID 100 pixel (0,0) matches PNG tile (last)");
                CheckEq(t100->rgba[63 * 64 + 63], expected(tx * 64 + 63, ty * 64 + 63),
                        "ID 100 pixel (63,63) matches PNG");
            }
            stbi_image_free(raw);
        }
    }

    // --- 2. Конфликт ID: второй LoadAtlas в те же ID — ошибка, старая
    // текстура не изменилась.
    {
        const uint32_t before = tt.Get(1)->rgba[0];
        Check(!tt.LoadAtlas(atlasPath, 64, 1), "LoadAtlas conflict -> false");
        CheckEq(tt.Count(), 100, "conflict: count unchanged");
        CheckEq(tt.Get(1)->rgba[0], before, "conflict: old texture intact");
        Check(!tt.LastError().empty(), "conflict: LastError is set");
    }

    // --- 3. Валидация LoadAtlas.
    Check(!tt.LoadAtlas(atlasPath, 24, 1), "tileSize 24 rejected");
    Check(!tt.LoadAtlas(atlasPath, 64, 200), "IDs 200..263 rejected (>255)");

    // --- 4. LoadAtlasFromMemory: тот же PNG в ID 101..200.
    Check(tt.LoadAtlasFromMemory(atlasBytes.data(), int(atlasBytes.size()), 64, 101),
          "LoadAtlasFromMemory(startId=101)");
    CheckEq(tt.Count(), 200, "memory atlas: count 200");
    CheckEq(tt.Width(101), 64, "memory atlas: Width(101)");
    CheckEq(tt.Width(200), 64, "memory atlas: Width(200)");

    // --- 5. ASCII 16x16: символы -> палитра Sweetie16.
    {
        Check(tt.SetFromAscii(220, MakeAscii(16)), "SetFromAscii(220, 16x16)");
        const Texture* t = tt.Get(220);
        Check(t && t->w == 16 && t->h == 16, "ASCII: 16x16 size");
        Check(t && t->source == TextureSource::Code, "ASCII: source == Code");
        if (t) {
            CheckEq(t->rgba[0], AsciiColor(0, 0), "ASCII pixel (0,0) = palette[0]");
            CheckEq(t->rgba[3 * 16 + 3], AsciiColor(3, 3), "ASCII pixel (3,3) = palette[6]");
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x)
                    if (t->rgba[y * 16 + x] != AsciiColor(x, y)) {
                        Check(false, "ASCII: every pixel maps to palette");
                        y = 16;
                        break;
                    }
        }
    }

    // --- 6. ASCII 32x32 + строчные буквы: 'f' -> palette[15].
    {
        std::string s;
        for (int y = 0; y < 32; ++y) {
            s.append(32, 'f');
            s.push_back('\n');
        }
        Check(tt.SetFromAscii(221, s), "SetFromAscii(221, 32x32 lowercase)");
        const Texture* t = tt.Get(221);
        Check(t && t->w == 32 && t->h == 32, "ASCII 32x32 size");
        Check(t && t->rgba[0] == kSweetie16[15], "ASCII lowercase 'f' -> palette[15]");
    }

    // --- 7. ASCII с пустыми строками по краям — допустимо.
    {
        const std::string body = MakeAscii(16);
        Check(tt.SetFromAscii(222, "\n\n" + body + "\n\n"),
              "ASCII: empty lines at edges allowed");
    }

    // --- 8. Ошибки ASCII: 15 строк, разная ширина, символ G, конфликт ID.
    {
        std::string rows15;
        for (int y = 0; y < 15; ++y) {
            rows15.append(16, '0');
            rows15.push_back('\n');
        }
        Check(!tt.SetFromAscii(230, rows15), "ASCII: 15 rows rejected");

        std::string ragged = MakeAscii(16);
        ragged.insert(16, 1, '0'); // первая строка длиннее на 1
        Check(!tt.SetFromAscii(231, ragged), "ASCII: ragged rows rejected");

        std::string bad = MakeAscii(16);
        bad[5] = 'G';
        Check(!tt.SetFromAscii(232, bad), "ASCII: symbol 'G' rejected");

        Check(!tt.SetFromAscii(0, MakeAscii(16)), "ASCII: id 0 rejected");
        Check(!tt.SetFromAscii(256, MakeAscii(16)), "ASCII: id 256 rejected");

        const uint32_t before = tt.Get(220)->rgba[0];
        Check(!tt.SetFromAscii(220, MakeAscii(32)), "ASCII: conflict id 220 -> false");
        CheckEq(tt.Get(220)->rgba[0], before, "ASCII conflict: old texture intact");
        CheckEq(tt.Count(), 203, "errors did not change count (200 + 3)");
    }

    // --- 8b. ASCII 'T' — прозрачный пиксель (0x00000000): фон спрайтов
    //     без рамки; строчное 't' то же.
    {
        std::string s;
        for (int y = 0; y < 16; ++y) {
            for (int x = 0; x < 16; ++x)
                s.push_back((x >= 6 && x <= 9 && y >= 6 && y <= 9) ? 'F' : 'T');
            s.push_back('\n');
        }
        Check(tt.SetFromAscii(233, s), "ASCII 'T': accepted");
        const Texture* t = tt.Get(233);
        Check(t && t->rgba[0] == 0x00000000u, "ASCII 'T': corner is transparent");
        Check(t && t->rgba[6 * 16 + 6] == kSweetie16[15],
              "ASCII 'T': center is palette[15]");

        std::string sl;
        for (int y = 0; y < 16; ++y) {
            sl.append(16, 't');
            sl.push_back('\n');
        }
        Check(tt.SetFromAscii(234, sl), "ASCII 't': accepted");
        Check(tt.Get(234) && tt.Get(234)->rgba[0] == 0x00000000u,
              "ASCII 't': transparent");
    }

    // --- 8c. ASCII 8x8 (Phase 5c-5a: спрайты меню/взрывов из assets/*.txt).
    {
        Check(tt.SetFromAscii(235, MakeAscii(8)), "SetFromAscii(235, 8x8)");
        const Texture* t = tt.Get(235);
        Check(t && t->w == 8 && t->h == 8, "ASCII: 8x8 size");
        if (t) {
            CheckEq(t->rgba[0], AsciiColor(0, 0), "ASCII 8x8 pixel (0,0)");
            CheckEq(t->rgba[7 * 8 + 7], AsciiColor(7, 7),
                    "ASCII 8x8 pixel (7,7)");
        }
        // 7 строк — по-прежнему отклоняется.
        std::string rows7;
        for (int y = 0; y < 7; ++y) {
            rows7.append(8, '0');
            rows7.push_back('\n');
        }
        Check(!tt.SetFromAscii(236, rows7), "ASCII: 7 rows rejected");
    }

    // --- 9. RemoveBySource: убираем только Code, атлас остаётся.
    {
        tt.RemoveBySource(TextureSource::Code);
        Check(!tt.Get(220) && !tt.Get(221) && !tt.Get(222), "RemoveBySource(Code): removed");
        Check(tt.Get(1) && tt.Get(101) && tt.Get(200), "RemoveBySource(Code): atlas intact");
        CheckEq(tt.Count(), 200, "RemoveBySource(Code): count 200");
    }

    // --- 10. BlitTexture (production-код): клиппинг слева/сверху и справа.
    {
        Check(tt.SetFromAscii(237, MakeAscii(16)), "prepare texture 237 for blit");
        const Texture* t = tt.Get(237);

        std::vector<uint32_t> buf(32 * 32, 0);
        BlitTexture(buf.data(), 32, 32, *t, -2, -3);
        CheckEq(buf[0], t->rgba[3 * 16 + 2], "BlitTexture: clip top-left maps to (2,3)");
        CheckEq(buf[12 * 32 + 13], t->rgba[15 * 16 + 15], "BlitTexture: last full pixel");

        // Клиппинг справа/снизу: видны только 2x2 пикселя (30,30)-(31,31).
        std::vector<uint32_t> buf2(32 * 32, 0);
        BlitTexture(buf2.data(), 32, 32, *t, 30, 30);
        CheckEq(buf2[30 * 32 + 30], t->rgba[0], "BlitTexture: clip right/bottom (0,0)");
        CheckEq(buf2[31 * 32 + 31], t->rgba[1 * 16 + 1], "BlitTexture: clip right/bottom (1,1)");
        CheckEq(buf2[0], 0u, "BlitTexture: untouched pixel stays 0");

        // Полностью за экраном — no-op.
        std::vector<uint32_t> buf3(32 * 32, 0);
        BlitTexture(buf3.data(), 32, 32, *t, -16, 0);
        CheckEq(buf3[0], 0u, "BlitTexture: fully off-screen is no-op");
    }

    // --- 10b. BlitTextureMasked: пиксели с alpha < 255 не пишутся.
    {
        // Ручная 4x4 текстура: 'A' (A=255) и 'B' (A=0) по диагонали.
        Texture t;
        t.w = 4;
        t.h = 4;
        t.source = TextureSource::Code;
        t.rgba.resize(16);
        const uint32_t opaque = 0xFF112233;
        const uint32_t clear = 0x00445566; // alpha 0 — не должен писаться
        for (int i = 0; i < 4; ++i)
            t.rgba[i * 4 + i] = (i % 2 == 0) ? opaque : clear;
        // Остальные пиксели — opaque.
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                if (x != y)
                    t.rgba[y * 4 + x] = opaque;

        std::vector<uint32_t> buf(8 * 8, 0xAABBCCDD);
        BlitTextureMasked(buf.data(), 8, 8, t, 2, 2);
        // Прозрачные пиксели текстуры (1,1) и (3,3) -> dst (3,3), (5,5).
        CheckEq(buf[3 * 8 + 3], 0xAABBCCDD, "masked: alpha<255 leaves dst untouched");
        CheckEq(buf[5 * 8 + 5], 0xAABBCCDD, "masked: alpha<255 (3,3) leaves dst untouched");
        // Оpaque-пиксели пишутся.
        CheckEq(buf[2 * 8 + 2], opaque, "masked: opaque pixel written");
        CheckEq(buf[4 * 8 + 4], opaque, "masked: opaque pixel (2,2) written");
        // Вне спрайта dst не тронут.
        CheckEq(buf[0], 0xAABBCCDD, "masked: outside sprite untouched");

        // Клиппинг: спрайт выходит за правый/нижний край.
        std::vector<uint32_t> buf2(8 * 8, 0);
        BlitTextureMasked(buf2.data(), 8, 8, t, 6, 6);
        CheckEq(buf2[6 * 8 + 6], opaque, "masked: clipped corner (0,0) written");
        CheckEq(buf2[7 * 8 + 7], 0u, "masked: clipped (1,1) is alpha 0 -> not written");
        CheckEq(buf2[0], 0u, "masked: clipped region untouched");
    }

    // --- 11. Именованные атласы (__atlases__, TDD §5.6): тот же PNG
    // через LoadAtlasFromMemory с разными startId, ASCII рядом,
    // конфликты не трогают таблицу.
    {
        TextureTable tt;
        // "walls": PNG-атлас в ID 1..100 (как 'walls = atlas.png').
        Check(tt.LoadAtlasFromMemory(atlasBytes.data(), int(atlasBytes.size()), 64, 1),
              "named: walls at 1..100");
        CheckEq(tt.Count(), 100, "named: walls count 100");

        // "brick": ASCII-атлас — последовательные SetFromAscii с
        // авто-ID (101, 102), как делает движок.
        Check(tt.SetFromAscii(101, MakeAscii(16)), "named: brick tile 1 -> 101");
        Check(tt.SetFromAscii(102, MakeAscii(16)), "named: brick tile 2 -> 102");
        const Texture* b1 = tt.Get(101);
        Check(b1 && b1->source == TextureSource::Code,
              "named: brick is Code source");

        // Второй PNG-атлас "extra" с startId 103 -> 103..202.
        Check(tt.LoadAtlasFromMemory(atlasBytes.data(), int(atlasBytes.size()), 64, 103),
              "named: extra at 103..202");
        CheckEq(tt.Count(), 202, "named: total count 202");

        // Конфликт: startId пересекает занятый ID (101 = brick) -> ошибка,
        // таблица не изменилась.
        const uint32_t before = tt.Get(1)->rgba[0];
        Check(!tt.LoadAtlasFromMemory(atlasBytes.data(), int(atlasBytes.size()), 64, 101),
              "named: startId=101 conflicts -> false");
        CheckEq(tt.Count(), 202, "named: conflict left count unchanged");
        CheckEq(tt.Get(1)->rgba[0], before, "named: conflict left walls intact");
        Check(tt.Get(101) && tt.Get(101)->source == TextureSource::Code,
              "named: brick still Code after failed load");

        // tile 32 -> 400 тайлов: 128..527 выходит за 255 -> ошибка.
        Check(!tt.LoadAtlasFromMemory(atlasBytes.data(), int(atlasBytes.size()), 32, 128),
              "named: tile 32 from startId 128 exceeds 255");
        CheckEq(tt.Count(), 202, "named: out-of-range left count unchanged");

        // RemoveBySource(Atlas): PNG-атласы уходят, ASCII-атлас живёт.
        tt.RemoveBySource(TextureSource::Atlas);
        CheckEq(tt.Count(), 2, "named: only ASCII remains");
        Check(tt.Get(101) && tt.Get(102),
              "named: brick intact after atlas removal");
    }

    // --- 12. Источники текстур: ASCII-атласы (AsciiAtlas) не должны
    // сниматься ApplyCodeTextures (RemoveBySource(Code)).
    {
        TextureTable tt;
        Check(tt.SetFromAscii(10, MakeAscii(8)),
              "source: ascii default (Code)");
        Check(tt.SetFromAscii(11, MakeAscii(8), TextureSource::AsciiAtlas),
              "source: ascii atlas (AsciiAtlas)");
        Check(tt.Get(10) && tt.Get(10)->source == TextureSource::Code,
              "source: default is Code");
        Check(tt.Get(11) && tt.Get(11)->source == TextureSource::AsciiAtlas,
              "source: explicit is AsciiAtlas");

        tt.RemoveBySource(TextureSource::Code);
        Check(!tt.Get(10), "source: Code removed");
        Check(tt.Get(11) != nullptr,
              "source: AsciiAtlas survives RemoveBySource(Code)");

        tt.RemoveBySource(TextureSource::AsciiAtlas);
        Check(!tt.Get(11), "source: AsciiAtlas removed on atlas reload");
    }

    std::printf("\n%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
