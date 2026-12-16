// Headless-тест математики рейкастера (без SDL).
//
// Сборка через CMake: цель test_raycaster (src/raycast.cpp + src/texture.cpp).
// Запуск: ctest -C Release  (или напрямую test_raycaster.exe)
//
// Проверяем DDA по LodeV: перпендикулярное расстояние (проекция на
// направление взгляда, НЕ euclidean — иначе fish-eye), плоскость стен,
// граничные случаи (стена вплотную, игрок в стене), колонны как отдельные
// блоки, пол/потолок (сетки __floors__/__ceilings__ TDD §5.4, default'ы
// kSweetie16[0]/kSweetie16[8] без сеток), мини-карту с точками сущностей,
// API движения/поворота из world.h и per-texture сэмплирование из
// TextureTable (texX с зеркалом, texY с шагом/обёрткой, затемнение side==1,
// смешанная карта: атлас 8x8 + ASCII 16x16) и ориентацию биллборда
// (face: billboard/static-x/static-y/two, зеркалирование с «за»).

#include "raycast.h"
#include "texture.h"
#include "palette.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

constexpr int kW = 320;
constexpr int kH = 200;
constexpr float kPi = 3.14159265358979f;

// Бывшая g_map: демо-карта 8x8 из map.h (динамический WorldMap).
WorldMap g_map = MakeDemoMap();

constexpr int kTile = 4; // размер синтетических текстур (как старый атлас)

constexpr uint32_t kRed     = 0xFFFF0000;
constexpr uint32_t kBlue    = 0xFF0000FF;
constexpr uint32_t kGreen   = 0xFF00FF00;
constexpr uint32_t kOrange  = 0xFFFF8000;
constexpr uint32_t kCyan    = 0xFF00FFFF;

// Затемнённые (R,G,B пополам, alpha не трогать) варианты — для side==1.
constexpr uint32_t kRedDark     = 0xFF7F0000;
constexpr uint32_t kBlueDark    = 0xFF00007F;
constexpr uint32_t kOrangeDark  = 0xFF7F4000;
constexpr uint32_t kCyanDark    = 0xFF007FFF;

int g_failures = 0;

void Check(bool ok, const char* what)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failures;
}

void CheckEq(uint32_t got, uint32_t expected, const char* what)
{
    char msg[256];
    std::snprintf(msg, sizeof(msg), "%s: got %08X expect %08X", what, got, expected);
    Check(got == expected, msg);
}

bool Near(float a, float b, float eps = 1e-3f)
{
    return std::fabsf(a - b) <= eps;
}

template <typename F>
Texture MakeTexture(int size, TextureSource source, F colorAt)
{
    Texture t;
    t.w = size;
    t.h = size;
    t.source = source;
    t.rgba.resize(static_cast<size_t>(size) * size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
            t.rgba[static_cast<size_t>(y) * size + x] = colorAt(x, y);
    return t;
}

// Синтетическая таблица, заменяющая старый атлас 8x8 из тайлов 4x4:
// ID 1 — асимметричная (левая половина красная, правая синяя) — ловит
// ошибки зеркалирования; ID 5 — колонны (оранжевый); ID 17 — двухтоновый
// циан; ID 46 — зелёный. Пол/потолок теперь берутся из сеток
// __floors__/__ceilings__ (TDD §5.4), а без сеток — палитровые default'ы.
TextureTable MakeTextures()
{
    TextureTable tt;
    const bool ok =
        tt.SetTexture(1, MakeTexture(kTile, TextureSource::Atlas,
            [](int x, int) { return x < kTile / 2 ? kRed : kBlue; })) &&
        tt.SetTexture(5, MakeTexture(kTile, TextureSource::Atlas,
            [](int, int) { return kOrange; })) &&
        tt.SetTexture(17, MakeTexture(kTile, TextureSource::Atlas,
            [](int x, int) { return x < kTile / 2 ? kCyan : kCyanDark; })) &&
        tt.SetTexture(46, MakeTexture(kTile, TextureSource::Atlas,
            [](int, int) { return kGreen; }));
    if (!ok)
        std::printf("FAIL: cannot build synthetic TextureTable: %s\n",
                    tt.LastError().c_str());
    return tt;
}

// Прямоугольная карта: периметр — стены wallId, внутри — пол.
WorldMap MakeRectMap(int w, int h, uint8_t wallId = 1)
{
    WorldMap map;
    map.w = w;
    map.h = h;
    map.cells.assign(static_cast<size_t>(w) * h, 0);
    for (int x = 0; x < w; ++x) {
        map.Set(x, 0, wallId);
        map.Set(x, h - 1, wallId);
    }
    for (int y = 0; y < h; ++y) {
        map.Set(0, y, wallId);
        map.Set(w - 1, y, wallId);
    }
    return map;
}

// Пустые сущности/сетки: пол и потолок — палитровые default'ы
// kSweetie16[0] / kSweetie16[8] (TDD §5.4).
std::vector<uint32_t> Render(const PlayerState& p, const TextureTable& textures,
                             const WorldMap& map = g_map)
{
    std::vector<uint32_t> buf(kW * kH, 0);
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures,
                         std::vector<Entity>{}, std::vector<uint8_t>{},
                         std::vector<uint8_t>{});
    return buf;
}

// Сущности + сетки пола/потолка (TDD §5.3/§5.4).
std::vector<uint32_t> RenderWithPlanes(const PlayerState& p,
                                       const TextureTable& textures,
                                       const WorldMap& map,
                                       const std::vector<Entity>& entities,
                                       const std::vector<uint8_t>& floors,
                                       const std::vector<uint8_t>& ceilings)
{
    std::vector<uint32_t> buf(kW * kH, 0);
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures,
                         entities, floors, ceilings);
    return buf;
}

// Спрайты-биллборды (TDD §5.7): сущности + маппинг спрайтов по типу.
std::vector<uint32_t> RenderWithSprites(const PlayerState& p,
                                        const TextureTable& textures,
                                        const WorldMap& map,
                                        const std::vector<Entity>& entities,
                                        const std::vector<SpriteDecl>& sprites)
{
    std::vector<uint32_t> buf(kW * kH, 0);
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures,
                         entities, std::vector<uint8_t>{},
                         std::vector<uint8_t>{}, sprites);
    return buf;
}

// Fallback без текстур: однотонные стены, палитровый пол/потолок.
std::vector<uint32_t> RenderSolid(const PlayerState& p)
{
    TextureTable empty;
    std::vector<uint32_t> buf(kW * kH, 0);
    raycast::RenderWorld(buf.data(), kW, kH, p, g_map, empty,
                         std::vector<Entity>{}, std::vector<uint8_t>{},
                         std::vector<uint8_t>{});
    return buf;
}

uint32_t Px(const std::vector<uint32_t>& buf, int x, int y)
{
    return buf[y * kW + x];
}

// texY для всех y в [drawStart, drawEnd) должен попасть в [0, texH) —
// та же формула, что в raycast.cpp (mod, а не & (tileSize-1)).
bool TexYInBounds(int lineHeight, int drawStart, int drawEnd, int texH)
{
    const float step = (float)texH / (float)lineHeight;
    float texPos = (drawStart - kH / 2.0f + lineHeight / 2.0f) * step;
    for (int y = drawStart; y < drawEnd; ++y) {
        int texY = (int)texPos % texH;
        if (texY < 0)
            texY += texH;
        if (texY < 0 || texY >= texH)
            return false;
        texPos += step;
    }
    return true;
}

} // namespace

int main()
{
    const TextureTable textures = MakeTextures();
    Check(textures.Count() == 4, "synthetic TextureTable: 4 textures (IDs 1,5,17,46)");
    Check(textures.Width(1) == kTile && textures.Height(1) == kTile,
          "synthetic TextureTable: ID 1 is 4x4");

    // --- 0. Sanity: карта — периметр (ID 1) + колонны (x=3,y=4) и (x=5,y=2)
    // (ID 5). Пол/потолок текстурируются в raycast.cpp ID 46 и 17.
    Check(g_map.At(0, 0) == 1 && g_map.At(7, 7) == 1 &&
          g_map.At(7, 0) == 1 && g_map.At(0, 7) == 1,
          "map: perimeter is walls (id 1)");
    Check(g_map.At(3, 4) == 5 && g_map.At(5, 2) == 5,
          "map: columns (3,4)=5 and (5,2)=5 (id 5)");
    Check(g_map.At(1, 1) == 0 && g_map.At(4, 4) == 0 && g_map.At(4, 2) == 0,
          "map: interior is floor");

    // --- 1. Центральный луч: игрок (1.5,1.5), angle=0 -> попадает в
    // периметр столбца 7, perpDist = 5.5, side=0, rayDirX>0 -> зеркала НЕТ.
    // wallX = 1.5 -> дробная 0.5 -> texX = 2 -> синяя половина ID 1. lineHeight = int(200/5.5) = 36, drawStart = 82,
    // drawEnd = 118.
    {
        PlayerState p{1.5f, 1.5f, 0.0f};
        auto buf = Render(p, textures);
        CheckEq(Px(buf, 160, 82),  kBlue, "center ray: wall top — texture 1 blue (no mirror)");
        CheckEq(Px(buf, 160, 117), kBlue, "center ray: wall bottom — texture 1 blue");
        // Без сеток __floors__/__ceilings__ — палитровые default'ы
        // (TDD §5.4): потолок kSweetie16[8], пол kSweetie16[0].
        CheckEq(Px(buf, 160, 81),  kSweetie16[8], "center ray: ceiling — palette default");
        CheckEq(Px(buf, 160, 118), kSweetie16[0], "center ray: floor — palette default");
        CheckEq(Px(buf, 160, 60),  kSweetie16[8], "ceiling: palette default");
        CheckEq(Px(buf, 160, 190), kSweetie16[0], "floor: palette default");
    }

    // --- 2. Плоскость стены (нет fish-eye): все лучи, попадающие в плоскость
    // x=7, дают одинаковый perpDist = 5.5 -> одинаковая высота стены;
    // текстура «скроллит» вдоль колонны (texX зависит от cameraX), но верх
    // всегда из ID 1 (красный или синий, не серый).
    {
        PlayerState p{1.5f, 1.5f, 0.0f};
        auto buf = Render(p, textures);
        const int xs[4] = {140, 150, 280, 300};
        for (int x : xs) {
            const uint32_t c = Px(buf, x, 82);
            Check(c == kRed || c == kBlue, "flat wall: top is texture 1 (red or blue), not gray");
            CheckEq(Px(buf, x, 118), kSweetie16[0],
                    "flat wall: floor starts at y=118 (palette default)");
        }
    }

    // --- 3. Стена вплотную: игрок (6.5,1.5), angle=0 -> perpDist = 0.5,
    // lineHeight = 400 -> стена во весь экран; texY остаётся в [0, texH).
    {
        PlayerState p{6.5f, 1.5f, 0.0f};
        auto buf = Render(p, textures);
        CheckEq(Px(buf, 160, 0),   kBlue, "close wall: top of screen (texture 1)");
        CheckEq(Px(buf, 160, 199), kBlue, "close wall: bottom of screen (texture 1)");
        Check(TexYInBounds(400, 0, kH, kTile), "close wall: texY stays in [0, texH)");
    }

    // --- 4. Стена под 90° (по Y): игрок (1.25,1.5), angle=pi/2 -> попадает
    // в периметр строки 7, side=1, rayDirY>0 -> зеркало ЕСТЬ.
    // wallX = 1.25 -> дробная 0.25 -> texX = 1 -> зеркало -> 2 -> синяя половина,
    // затемнённая (side==1).
    {
        PlayerState p{1.25f, 1.5f, kPi / 2.0f};
        auto buf = Render(p, textures);
        CheckEq(Px(buf, 160, 100), kBlueDark, "Y-side wall: mirrored -> blue, darkened (side==1)");
        CheckEq(Px(buf, 160, 81),  kSweetie16[8], "ceiling above Y-side wall — palette default");
        CheckEq(Px(buf, 160, 118), kSweetie16[0], "floor below Y-side wall — palette default");
    }

    // --- 5. Луч под 45°: попадает в колонну (col=3, row=4) — ID 5
    // (оранжевый). perpDist = 3.5355, side=1 -> затемнённый оранжевый.
    // lineHeight = int(200/3.5355) = 56, drawStart = 72, drawEnd = 128.
    {
        PlayerState p{1.5f, 1.5f, kPi / 4.0f};
        auto buf = Render(p, textures);
        CheckEq(Px(buf, 160, 72),  kOrangeDark, "45-degree ray: column top — texture 5, darkened");
        CheckEq(Px(buf, 160, 127), kOrangeDark, "45-degree ray: column bottom");
        CheckEq(Px(buf, 160, 71),  kSweetie16[8], "45-degree ray: ceiling (palette default)");
        CheckEq(Px(buf, 160, 128), kSweetie16[0], "45-degree ray: floor (palette default)");
    }

    // --- 6. Колонна [4][3] как отдельный блок (ID 5 — оранжевый).
    {
        PlayerState p{3.5f, 2.5f, kPi / 2.0f};
        auto buf = Render(p, textures);
        CheckEq(Px(buf, 160, 34),  kOrangeDark, "column from front: top (darkened)");
        CheckEq(Px(buf, 160, 165), kOrangeDark, "column from front: bottom");
        CheckEq(Px(buf, 160, 33),  kSweetie16[8], "column from front: ceiling (palette default)");
        CheckEq(Px(buf, 160, 166), kSweetie16[0], "column from front: floor (palette default)");
    }
    // «Сбоку»: игрок (2.5,4.5), angle=0 -> попадает в x=3.0, perpDist = 0.5
    // -> колонна во весь экран, side=0 -> без затемнения.
    {
        PlayerState p{2.5f, 4.5f, 0.0f};
        auto buf = Render(p, textures);
        CheckEq(Px(buf, 160, 0),   kOrange, "column from side: top of screen (bright)");
        CheckEq(Px(buf, 160, 199), kOrange, "column from side: bottom of screen");
    }

    // --- 7. Колонна [2][5] (ID 5 — оранжевый): клетка x=5, y=2.
    {
        PlayerState p{5.5f, 1.5f, kPi / 2.0f};
        auto buf = Render(p, textures);
        CheckEq(Px(buf, 160, 0),   kOrangeDark, "column [2][5]: top of screen (texture 5, darkened)");
        CheckEq(Px(buf, 160, 199), kOrangeDark, "column [2][5]: bottom of screen");
        auto bufPerim = Render(PlayerState{1.5f, 1.5f, 0.0f}, textures);
        Check(Px(buf, 160, 100) != Px(bufPerim, 160, 100),
              "column [2][5] and perimeter have different textures");
    }

    // --- 8. Матрица зеркалирования.
    //  side==0, rayDirX>0 — зеркала НЕТ: игрок (1.5,1.25), angle=0 ->
    //  столбец 7, perpDist=5.5, texX=1 -> красная.
    {
        PlayerState p{1.5f, 1.25f, 0.0f};
        auto buf = Render(p, textures);
        CheckEq(Px(buf, 160, 100), kRed, "mirror: side0 rayDirX>0 — no mirror (red)");
    }
    //  side==0, rayDirX<0 — зеркало ЕСТЬ: игрок (1.5,1.25), angle=pi ->
    //  столбец 0, perpDist=0.5, texX=1 -> зеркало -> 2 -> синяя.
    {
        PlayerState p{1.5f, 1.25f, kPi};
        auto buf = Render(p, textures);
        CheckEq(Px(buf, 160, 100), kBlue, "mirror: side0 rayDirX<0 — mirrored (blue)");
    }
    //  side==1, rayDirY>0 — зеркало ЕСТЬ: затемнённая синяя.
    {
        PlayerState p{1.25f, 1.5f, kPi / 2.0f};
        auto buf = Render(p, textures);
        CheckEq(Px(buf, 160, 100), kBlueDark, "mirror: side1 rayDirY>0 — mirrored (blue, darkened)");
    }
    //  side==1, rayDirY<0 — зеркала НЕТ: затемнённая красная.
    {
        PlayerState p{1.25f, 1.5f, kPi * 1.5f};
        auto buf = Render(p, textures);
        CheckEq(Px(buf, 160, 100), kRedDark, "mirror: side1 rayDirY<0 — no mirror (red, darkened)");
    }

    // --- 9. Игрок стоит в стене: perpDist < 0.001 -> нет inf/NaN, стена во
    // весь экран из текстуры клетки, где стоит игрок (ID 1, синяя половина).
    {
        PlayerState p{7.5f, 1.5f, 0.0f}; // внутри периметрной клетки (7,1)
        auto buf = Render(p, textures);
        const uint32_t c = Px(buf, 160, 100);
        Check(c == kBlue, "inside wall: pixel is texture color (ID 1, blue)");
        Check(Px(buf, 160, 0) == c && Px(buf, 160, 199) == c,
              "inside wall: whole column is one color (no inf/NaN)");
        Check(TexYInBounds(kH, 0, kH, kTile), "inside wall: texY stays in [0, texH)");
    }

    // --- 10. База без текстур: стены — Sweetie16 по ID клетки (id & 15),
    // потолок/пол — палитровые default'ы. Демо-карта: периметр ID 1.
    {
        PlayerState p{1.5f, 1.5f, 0.0f};
        auto buf = RenderSolid(p);
        CheckEq(Px(buf, 160, 82), kSweetie16[1], "no textures: X-side wall = Sweetie16[id]");
        CheckEq(Px(buf, 160, 10), kSweetie16[8], "no textures: ceiling palette default");
        CheckEq(Px(buf, 160, 190), kSweetie16[0], "no textures: floor palette default");
        PlayerState q{1.5f, 1.5f, kPi / 2.0f};
        auto buf2 = RenderSolid(q);
        // Y-сторона затемнена (R,G,B пополам): 0xFF5D275D -> 0xFF2E132E.
        CheckEq(Px(buf2, 160, 100), 0xFF2E132E, "no textures: Y-side wall darkened");
    }

    // --- 11. Мини-карта: правый верхний угол, 8x8 клеток по 8px.
    {
        PlayerState p{1.5f, 1.5f, 0.0f};
        auto buf = Render(p, textures);
        const int mmX0 = kW - 64; // 256
        CheckEq(Px(buf, mmX0 + 0 * 8, 0 * 8), 0xFFFF0000, "minimap: perimeter wall (red)");
        CheckEq(Px(buf, mmX0 + 3 * 8, 3 * 8), 0xFF000040, "minimap: floor (dark blue)");
        CheckEq(Px(buf, mmX0 + 3 * 8, 4 * 8), 0xFFFF0000, "minimap: column [4][3] (red)");
        CheckEq(Px(buf, mmX0 + 5 * 8, 2 * 8), 0xFFFF0000, "minimap: column [2][5] (red)");
        CheckEq(Px(buf, mmX0 + 12, 12), 0xFFFFFF00, "minimap: player pixel (yellow)");
        CheckEq(Px(buf, mmX0 + 13, 12), 0xFFFFFF00, "minimap: direction line (+X)");
    }

    // --- 12. Per-texture sampler на смешанной карте: атлас 8x8 (ID 100) и
    // ASCII 16x16 (ID 101). Цвет колонки кодирует её индекс: 0xFF000000 | x.
    // Если сэмплер ошибочно возьмёт чужой размер, ожидаемый индекс не совпадёт.
    {
        TextureTable mixedTex = textures;
        mixedTex.SetTexture(100, MakeTexture(8, TextureSource::Atlas,
            [](int x, int) { return 0xFF000000u | (uint32_t(x) * 0x00010101u); }));
        mixedTex.SetTexture(101, MakeTexture(16, TextureSource::Code,
            [](int x, int) { return 0xFF000000u | (uint32_t(x) * 0x00010101u); }));

        // Атласная текстура 8x8: (7,4)=100, игрок (1.5,4.25), angle=0.
        // wallX = 4.25 -> frac 0.25 -> texX=2 -> колонка 2.
        WorldMap mapAtlas = g_map;
        mapAtlas.Set(3, 4, 0);   // убрать колонну на пути луча
        mapAtlas.Set(7, 4, 100);
        auto bufA = Render(PlayerState{1.5f, 4.25f, 0.0f}, mixedTex, mapAtlas);
        CheckEq(Px(bufA, 160, 100), 0xFF020202,
                "mixed map: atlas 8x8 uses native width (column 2)");

        // ASCII 16x16: (3,4)=101, игрок (2.5,4.5), angle=0, стена вплотную.
        // wallX = 4.5 -> frac 0.5 -> texX=8 -> колонка 8.
        WorldMap mapAscii = g_map;
        mapAscii.Set(3, 4, 101);
        auto bufB = Render(PlayerState{2.5f, 4.5f, 0.0f}, mixedTex, mapAscii);
        CheckEq(Px(bufB, 160, 100), 0xFF080808,
                "mixed map: ASCII 16x16 uses native width (column 8)");
    }

    // --- 13. API движения/поворота (world.h).
    {
        PlayerState p{0.0f, 0.0f, 0.0f};
        MoveForward(p, 1.0f);
        Check(Near(p.x, 1.0f) && Near(p.y, 0.0f), "MoveForward(+X): (1,0)");
        MoveBackward(p, 1.0f);
        Check(Near(p.x, 0.0f) && Near(p.y, 0.0f), "MoveBackward: back to (0,0)");

        Rotate(p, kPi / 2.0f);
        Check(Near(p.angle, kPi / 2.0f), "Rotate(pi/2)");
        MoveForward(p, 2.0f);
        Check(Near(p.x, 0.0f, 1e-4f) && Near(p.y, 2.0f), "MoveForward at pi/2: (0,2)");

        Rotate(p, kPi * 3.0f); // pi/2 + 3pi = 7pi/2 -> fmod -> 3pi/2
        Check(Near(p.angle, kPi * 1.5f), "Rotate(3pi): normalized to [0, 2pi)");
        Rotate(p, -1.0f);       // 3pi/2 - 1 > 0 — без wrap-around
        Check(Near(p.angle, kPi * 1.5f - 1.0f, 1e-4f), "Rotate(-1): stays in [0, 2pi)");

        PlayerState q{0.0f, 0.0f, 0.0f};
        Rotate(q, -0.5f);       // отрицательный -> 2pi - 0.5
        Check(Near(q.angle, kPi * 2.0f - 0.5f, 1e-4f), "Rotate(-0.5): wrapped to [0, 2pi)");
    }

    // --- 14. Динамическая карта не 8x8: 12x6, периметр ID 1.
    // Игрок (1.5,1.5), angle=0 -> стена x=11, perpDist=9.5.
    // lineHeight=int(200/9.5)=21, drawStart=89, drawEnd=110.
    // wallX=1.5 -> texX=2 -> синяя половина ID 1.
    {
        const WorldMap map = MakeRectMap(12, 6);
        Check(map.w == 12 && map.h == 6 && map.At(0, 0) == 1 && map.At(6, 3) == 0,
              "12x6 map: perimeter wall, interior floor");
        auto buf = Render(PlayerState{1.5f, 1.5f, 0.0f}, textures, map);
        CheckEq(Px(buf, 160, 90),  kBlue, "12x6: far wall top — texture ID 1");
        CheckEq(Px(buf, 160, 100), kBlue, "12x6: far wall center — texture ID 1");
        CheckEq(Px(buf, 160, 109), kBlue, "12x6: far wall bottom — texture ID 1");
        CheckEq(Px(buf, 160, 88),  kSweetie16[8], "12x6: ceiling above wall (palette default)");
        CheckEq(Px(buf, 160, 110), kSweetie16[0], "12x6: floor below wall (palette default)");

        // Мини-карта: max(12,6)=12 -> cellPx = 64/12 = 5,
        // 60x30 px, правый верхний угол (x0=260, y0=0).
        CheckEq(Px(buf, 260, 0), 0xFFFF0000, "12x6 minimap: (0,0) wall");
        CheckEq(Px(buf, 265, 5), 0xFF000040, "12x6 minimap: (1,1) floor");
        CheckEq(Px(buf, 315, 25), 0xFFFF0000, "12x6 minimap: (11,5) wall");
    }

    // --- 15. DDA-границы: карта 1x1 (пол). Игрок в центре, луч выходит за
    // карту -> считается стеной, wallId=0 -> Sweetie16[0] (без чтения за
    // пределами cells). Мини-карта 1x1 масштабируется до 64x64.
    {
        WorldMap map;
        map.w = 1;
        map.h = 1;
        map.cells = {0};
        auto buf = Render(PlayerState{0.5f, 0.5f, 0.0f}, textures, map);
        CheckEq(Px(buf, 160, 100), kSweetie16[0],
                "1x1 map: ray out of bounds -> Sweetie16[0] wall fallback");
        CheckEq(Px(buf, 288, 32), 0xFFFFFF00, "1x1 minimap: player pixel (64 px cell)");
        CheckEq(Px(buf, 257, 1), 0xFF000040, "1x1 minimap: floor cell");
        CheckEq(Px(buf, 256, 0), 0xFF000040, "1x1 minimap: top-left floor cell");
    }

    // --- 16. Мини-карта 256x256: cellPx=1 (64/256 -> 0 -> max 1),
    // mmW/mmH=256, mmX0=64, нижние строки клиппируются по высоте экрана.
    {
        const WorldMap map = MakeRectMap(256, 256);
        Check(map.w == 256 && map.h == 256, "256x256 map allocated");
        auto buf = Render(PlayerState{1.5f, 1.5f, 0.0f}, textures, map);
        CheckEq(Px(buf, 64, 0), 0xFFFF0000, "256x256 minimap: (0,0) wall");
        CheckEq(Px(buf, 66, 2), 0xFF000040, "256x256 minimap: (2,2) floor");
        CheckEq(Px(buf, 65, 1), 0xFFFFFF00, "256x256 minimap: player at (1,1)");
        CheckEq(Px(buf, 319, 0), 0xFFFF0000, "256x256 minimap: (255,0) wall");
        CheckEq(Px(buf, 318, 199), 0xFF000040,
                "256x256 minimap: (254,199) floor on last visible row");
        CheckEq(Px(buf, 319, 199), 0xFFFF0000,
                "256x256 minimap: (255,199) wall");
    }

    // --- 17. Per-cell сэмплирование пола/потолка (TDD §5.4): карта 8x8,
    // игрок (1.5,1.5), angle=0 -> центральный луч в x=7, perpDist=5.5,
    // lineHeight=36, drawStart=82, drawEnd=118. Строка y=118 (первая
    // «полная»): dirZ = camY * 0.5 (согласовано с lineHeight = height/perpDist),
    // t = 0.5/(0.185*0.5) = 5.4054, wx = 6.9054 -> cx=6;
    // wy = 1.5 + 5.4054*tan33*cameraX:
    //   x=160 (cameraX=0)  -> wy=1.5   -> клетка (6,1);
    //   x=319 (cameraX~1)  -> wy=4.988 -> клетка (6,4);
    //   x=0   (cameraX=-1) -> wy=-2.01  -> вне карты -> default kSweetie16[0].
    {
        TextureTable tt = MakeTextures();
        // ID 1 уже занят в MakeTextures (конфликт SetTexture — ошибка),
        // поэтому берём свободные ID: 2 — зелёный, 3 — циан.
        tt.SetTexture(2, MakeTexture(kTile, TextureSource::Code,
            [](int, int) { return kGreen; }));
        tt.SetTexture(3, MakeTexture(kTile, TextureSource::Code,
            [](int, int) { return kCyan; }));

        const WorldMap map = MakeRectMap(8, 8);
        // Сетка хранит числовые ID 0-15 (как парсер __floors__/__ceilings__).
        std::vector<uint8_t> floors(64, 0);
        floors[1 * 8 + 6] = 2; // клетка (6,1) -> текстура 2 (зелёная)
        floors[4 * 8 + 6] = 3; // клетка (6,4) -> текстура 3 (циан)
        std::vector<uint8_t> ceilings(64, 5); // везде текстура 5 (оранжевая)

        auto buf = RenderWithPlanes(PlayerState{1.5f, 1.5f, 0.0f}, tt, map,
                                    std::vector<Entity>{}, floors, ceilings);
        CheckEq(Px(buf, 160, 118), kGreen, "per-cell floor: cell (6,1) -> texture 2");
        CheckEq(Px(buf, 319, 118), kCyan, "per-cell floor: cell (6,4) -> texture 3");
        // Клетка с ID 0 (нет текстуры) -> палитровый default. y=150:
        // t=1.9802, wx=3.4802 -> клетка (3,1), floors там 0.
        CheckEq(Px(buf, 160, 150), kSweetie16[0],
                "per-cell floor: cell id 0 -> palette default");
        // Потолок: y=0 -> t=1.0050, wx=2.5050, wy=1.5 -> клетка (2,1), id 5.
        CheckEq(Px(buf, 160, 0), kOrange, "per-cell ceiling: cell (2,1) -> texture 5");
    }

    // --- 18. Сущности на мини-карте (TDD §5.3): guard в (3.5,4.5) ->
    // точка 2x2 px в (284,36), цвет kSweetie16[minimapColor] (minimapColor=2).
    {
        std::vector<Entity> ents;
        Entity g;
        g.id = 1;
        g.type = "guard";
        g.x = 3.5f;
        g.y = 4.5f;
        g.minimapColor = 2; // red (kSweetie16[2])
        ents.push_back(g);
        auto buf = RenderWithPlanes(PlayerState{1.5f, 1.5f, 0.0f}, textures,
                                    g_map, ents,
                                    std::vector<uint8_t>{}, std::vector<uint8_t>{});
        // Точка: ex = mmX0 + (int)(3.5*8) = 284, ey = (int)(4.5*8) = 36,
        // размер 2x2 (cellPx=8 >= 2).
        CheckEq(Px(buf, 284, 36), 0xFFB13E53, "minimap: guard dot (284,36)");
        CheckEq(Px(buf, 285, 37), 0xFFB13E53,
                "minimap: guard dot second pixel (285,37)");
        CheckEq(Px(buf, 272, 32), 0xFF000040,
                "minimap: neighbouring floor cell untouched");
    }

    // --- 19. ID > 15 без текстуры (легенда даёт 0..255): fallback
    // kSweetie16[id & 15]. Клетка (6,1) -> y=118, x=160 (геометрия теста 17).
    {
        TextureTable tt = MakeTextures(); // 20 свободно (заняты 1, 5, 17, 46)
        const WorldMap map = MakeRectMap(8, 8);
        std::vector<uint8_t> floors(64, 0);
        floors[1 * 8 + 6] = 20; // текстуры 20 нет -> kSweetie16[20 & 15]
        std::vector<uint8_t> ceilings(64, 0);

        auto buf = RenderWithPlanes(PlayerState{1.5f, 1.5f, 0.0f}, tt, map,
                                    std::vector<Entity>{}, floors, ceilings);
        CheckEq(Px(buf, 160, 118), kSweetie16[4],
                "per-cell floor: id 20 without texture -> kSweetie16[4]");
    }

    // --- 20. Закрытая дверь (TDD §8.4): DDA останавливается на клетке
    // двери, колонна рисуется спрайтом door из __sprites__.
    {
        const WorldMap map = MakeRectMap(8, 8, 5);
        TextureTable tt = MakeTextures();
        // Спрайт двери: 2x2 одного цвета (ID 7).
        tt.SetTexture(7, MakeTexture(2, TextureSource::Code,
            [](int, int) { return 0xFF123456u; }));
        std::vector<SpriteDecl> sprites;
        SpriteDecl d;
        d.type = "door";
        d.textureId = 7;
        sprites.push_back(d);

        std::vector<Entity> ents;
        Entity door;
        door.id = 1;
        door.type = "door";
        door.kind = kEntityWall; // declarative preset: wall
        door.minimapColor = 9; // fallback-цвет колонны без спрайта
        door.x = 1.5f;
        door.y = 4.5f;
        door.state = 0.0f; // закрыта
        ents.push_back(door);

        const PlayerState p{4.5f, 4.5f, kPi}; // взгляд на запад
        auto buf = RenderWithSprites(p, tt, map, ents, sprites);
        // DDA останавливается на клетке (1,4): perpDist = 2.5, lineHeight = 80,
        // drawStart = 60, drawEnd = 140; side = 0, rayDirX<0 -> зеркало, текстура одноцветная.
        CheckEq(Px(buf, 160, 100), 0xFF123456,
                "closed door: column uses door sprite texture");
        CheckEq(Px(buf, 160, 60), 0xFF123456,
                "closed door: column top (y=60)");
        CheckEq(Px(buf, 160, 139), 0xFF123456,
                "closed door: column bottom (y=139)");
        // Без двери луч дошёл бы до периметра x=0 (perpDist 4.5, drawStart 78):
        // y=50 там потолок.
        CheckEq(Px(buf, 160, 50), kSweetie16[8],
                "closed door: ceiling above the door column");
        // Мини-карта: клетка закрытой двери (1,4) рисуется как стена.
        CheckEq(Px(buf, 264, 32), 0xFFFF0000,
                "closed door: minimap cell (1,4) is a wall");

        // Та же дверь без спрайта в __sprites__: fallback-цвет колонны.
        auto buf2 = RenderWithSprites(p, tt, map, ents, std::vector<SpriteDecl>{});
        CheckEq(Px(buf2, 160, 100), 0xFF3B5DC9,
                "closed door without sprite: fallback column color");
    }

    // --- 21. Открытая дверь (TDD §8.4): проходима — DDA проходит сквозь
    // клетку до периметра; дверь не рисуется биллбордом.
    {
        const WorldMap map = MakeRectMap(8, 8, 5);
        TextureTable tt = MakeTextures();
        tt.SetTexture(7, MakeTexture(2, TextureSource::Code,
            [](int, int) { return 0xFF123456u; }));
        std::vector<SpriteDecl> sprites;
        SpriteDecl d;
        d.type = "door";
        d.textureId = 7;
        sprites.push_back(d);

        std::vector<Entity> ents;
        Entity door;
        door.id = 1;
        door.type = "door";
        door.kind = kEntityWall; // declarative preset: wall
        door.x = 1.5f;
        door.y = 4.5f;
        door.state = 1.0f; // открыта
        ents.push_back(door);

        const PlayerState p{4.5f, 4.5f, kPi};
        auto buf = RenderWithSprites(p, tt, map, ents, sprites);
        // DDA проходит (1,4) и бьёт в периметр x=0: perpDist 4.5,
        // lineHeight 44, drawStart 78..122; side = 0, wallX = 4.5 -> texX = 2.
        CheckEq(Px(buf, 160, 100), kOrange,
                "open door: ray passes through to the perimeter wall");
        // Если бы дверь рисовалась биллбордом (глубина 3.0, ширина ~103 px
        // вокруг x=160), (160,100) было бы 0xFF123456 — оно не такое.
        Check(Px(buf, 160, 100) != 0xFF123456,
              "open door: no billboard for the door itself");
        // Мини-карта: клетка открытой двери — пол.
        CheckEq(Px(buf, 264, 32), 0xFF000040,
                "open door: minimap cell (1,4) is floor");
    }

    // --- 22. Биллборд за стеной: Z-буфер скрывает guard.
    {
        WorldMap map = MakeRectMap(8, 8, 5);
        map.Set(3, 4, 5); // внутренняя колонна на пути луча
        TextureTable tt = MakeTextures();
        tt.SetTexture(8, MakeTexture(4, TextureSource::Code,
            [](int, int) { return kGreen; }));
        std::vector<SpriteDecl> sprites;
        SpriteDecl s;
        s.type = "guard";
        s.textureId = 8;
        sprites.push_back(s);

        std::vector<Entity> ents;
        Entity g;
        g.id = 1;
        g.type = "guard";
        g.x = 1.5f;
        g.y = 4.5f; // глубина 3.0
        ents.push_back(g);

        const PlayerState p{4.5f, 4.5f, kPi};
        auto buf = RenderWithSprites(p, tt, map, ents, sprites);
        // DDA останавливается на колонне (3,4): perpDist 1.5 -> zbuffer[160].
        // Guard (глубина 3.0 >= 1.5) скрыт: пиксель — стена.
        CheckEq(Px(buf, 160, 100), kOrange,
                "billboard behind wall: hidden by the Z-buffer");
    }

    // --- 23. Z-буфер ближний/дальний + fallback без спрайта.
    {
        const WorldMap map = MakeRectMap(8, 8, 5);
        TextureTable tt = MakeTextures();
        tt.SetTexture(10, MakeTexture(4, TextureSource::Code,
            [](int, int) { return kRed; }));
        tt.SetTexture(11, MakeTexture(4, TextureSource::Code,
            [](int, int) { return kGreen; }));
        std::vector<SpriteDecl> sprites;
        SpriteDecl sg;
        sg.type = "guard";
        sg.textureId = 10;
        sprites.push_back(sg);
        SpriteDecl sh;
        sh.type = "health";
        sh.textureId = 11;
        sprites.push_back(sh);

        std::vector<Entity> ents;
        Entity g;
        g.id = 1;
        g.type = "guard";
        g.x = 2.5f;
        g.y = 4.5f; // глубина 2.0 (ближе)
        ents.push_back(g);
        Entity h;
        h.id = 2;
        h.type = "health";
        h.x = 1.5f;
        h.y = 4.5f; // глубина 3.0 (дальше)
        ents.push_back(h);
        Entity b;
        b.id = 3;
        b.type = "barrel"; // спрайт не объявлен -> fallback 1x1
        b.minimapColor = 14; // цвет fallback-пикселя (kSweetie16[14])
        b.x = 2.5f;
        b.y = 3.5f; // глубина 2.0, lateral = 1
        ents.push_back(b);

        const PlayerState p{4.5f, 4.5f, kPi};
        auto buf = RenderWithSprites(p, tt, map, ents, sprites);
        // DDA: периметр x=0, perpDist 4.5 -> zbuffer[160] = 4.5: оба
        // спрайта видны. Рисуем дальние -> ближние: guard (2.0) поверх
        // health (3.0).
        CheckEq(Px(buf, 160, 100), kRed,
                "z-buffer: closer sprite drawn over the farther one");
        // Fallback: barrel без спрайта — один пиксель цвета мини-карты типа:
        // screenCX = 160 * (1 + 1 * transZ / 2.0) ~= 283.19 -> sx = 283.
        CheckEq(Px(buf, 283, 100), 0xFF566C86,
                "fallback: barrel without sprite is a 1x1 minimap-color pixel");
    }

    // --- 24. Масштаб биллборда (TDD §5.7): спрайт 16x16 на расстоянии 2 в
    //     комнате 8x8 -> высота на экране height/2 = 100 px (не
    //     height*transZ/depth ~ 65 px), центр на горизонте y=100.
    {
        const WorldMap map = MakeRectMap(8, 8, 5);
        TextureTable tt = MakeTextures();
        tt.SetTexture(12, MakeTexture(16, TextureSource::Code,
            [](int, int) { return kRed; }));
        std::vector<SpriteDecl> sprites;
        SpriteDecl sg;
        sg.type = "guard";
        sg.textureId = 12;
        sprites.push_back(sg);

        std::vector<Entity> ents;
        Entity g;
        g.id = 1;
        g.type = "guard";
        g.x = 2.5f;
        g.y = 4.5f; // глубина 2.0, lateral 0
        ents.push_back(g);

        const PlayerState p{4.5f, 4.5f, kPi};
        auto buf = RenderWithSprites(p, tt, map, ents, sprites);
        // Ожидание: высота 200/2 = 100 px -> y в [50, 149]; ширина 100 px
        // -> x в [110, 209]. Стена за спрайтом (периметр x=0, perpDist 4.5)
        // рисуется колонной y ~ [78, 122].
        CheckEq(Px(buf, 160, 100), kRed, "scale: sprite center is red");
        CheckEq(Px(buf, 160, 50), kRed, "scale: top row of the sprite (y=50)");
        CheckEq(Px(buf, 160, 149), kRed, "scale: bottom row of the sprite (y=149)");
        CheckEq(Px(buf, 110, 100), kRed, "scale: left column of the sprite (x=110)");
        CheckEq(Px(buf, 209, 100), kRed, "scale: right column of the sprite (x=209)");
        // Старая формула height*transZ/depth (~65 px) не доставала бы до
        // y=50/y=149 и x=110/x=209.
        Check(Px(buf, 160, 49) != kRed, "scale: nothing above the sprite (y=49)");
        Check(Px(buf, 160, 150) != kRed, "scale: nothing below the sprite (y=150)");
        Check(Px(buf, 109, 100) != kRed, "scale: nothing left of the sprite (x=109)");
        Check(Px(buf, 210, 100) != kRed, "scale: nothing right of the sprite (x=210)");
    }

    // --- 25. Переопределение спрайта экземпляром (TDD §8.4): barrel без
    //     объявления в __sprites__ получает свою текстуру по spriteId
    //     вместо fallback-пикселя 1x1.
    {
        const WorldMap map = MakeRectMap(8, 8, 5);
        TextureTable tt = MakeTextures();
        tt.SetTexture(13, MakeTexture(16, TextureSource::Code,
            [](int, int) { return kGreen; }));

        std::vector<Entity> ents;
        Entity b;
        b.id = 1;
        b.type = "barrel"; // barrel в __sprites__ не объявлен
        b.x = 2.5f;
        b.y = 4.5f; // глубина 2.0, lateral 0
        b.spriteId = 13;
        ents.push_back(b);

        const PlayerState p{4.5f, 4.5f, kPi};
        auto buf = RenderWithSprites(p, tt, map, ents, std::vector<SpriteDecl>{});
        CheckEq(Px(buf, 160, 100), kGreen,
                "spriteId: instance texture overrides the by-type lookup");
        Check(Px(buf, 160, 100) != 0xFF566C86,
              "spriteId: no 1x1 minimap-color fallback pixel");
    }

    // --- 26. Прозрачный фон спрайта ('T', alpha 0): биллборд без чёрной
    //     рамки — пиксели вне формы спрайта не пишутся, видна стена.
    {
        const WorldMap map = MakeRectMap(8, 8, 5);
        TextureTable tt = MakeTextures();
        std::string ascii;
        for (int y = 0; y < 16; ++y) {
            for (int x = 0; x < 16; ++x)
                ascii.push_back((x >= 6 && x <= 9 && y >= 6 && y <= 9) ? 'F' : 'T');
            ascii.push_back('\n');
        }
        Check(tt.SetFromAscii(14, ascii), "transparent sprite: SetFromAscii('T')");
        std::vector<SpriteDecl> sprites;
        SpriteDecl s;
        s.type = "guard";
        s.textureId = 14;
        sprites.push_back(s);

        std::vector<Entity> ents;
        Entity g;
        g.id = 1;
        g.type = "guard";
        g.x = 2.5f;
        g.y = 4.5f; // глубина 2.0 -> спрайт 100 px, центр (160,100)
        ents.push_back(g);

        const PlayerState p{4.5f, 4.5f, kPi};
        auto buf = RenderWithSprites(p, tt, map, ents, sprites);
        // Квадрат 'F' в центре текстуры (6..9) -> экран ~(147..171):
        // центр спрайта — Sweetie16[15].
        CheckEq(Px(buf, 160, 100), kSweetie16[15],
                "transparent sprite: center is the 'F' pixel");
        // Пиксели в полосе стены (y ~ 79..121) с координатами текстуры
        // вне квадрата (tx/ty = 'T') — стена (оранжевая), а не чёрная
        // рамка и не потолок/пол.
        CheckEq(Px(buf, 111, 82), kOrange,
                "transparent sprite: left edge on the wall, no frame");
        CheckEq(Px(buf, 208, 116), kOrange,
                "transparent sprite: right edge on the wall, no frame");
    }

    // --- 27. Текстура стены с прозрачными пикселями ('T'): непрозрачные
    //     пиксели закрашиваются непрозрачным чёрным («окна» не
    //     поддерживаются).
    {
        const WorldMap map = MakeRectMap(8, 8, 1);
        TextureTable tt;
        tt.SetTexture(1, MakeTexture(kTile, TextureSource::Code,
            [](int, int) { return 0x00000000u; })); // все пиксели прозрачные
        const PlayerState p{4.0f, 4.0f, kPi};
        auto buf = Render(p, tt, map);
        CheckEq(Px(buf, 160, 100), 0xFF000000u,
                "transparent wall texture: column is opaque black");
        CheckEq(Px(buf, 100, 100), 0xFF000000u,
                "transparent wall texture: opaque black off-center too");
    }

    // --- 28. Ориентация биллборда (face, TDD §5.7): static-x — плоскость,
    //     перпендикулярная X (видимая ширина |dirX|); static-y —
    //     перпендикулярная Y (ширина |dirY|); гранёный взгляд (factor ≈ 0) —
    //     draw пропускается; вид с «за» (dot(n, dir) < 0) — текстура
    //     зеркалится по горизонтали; two — два перекрещенных спрайта
    //     (static-x + static-y).
    {
        const WorldMap map = MakeRectMap(8, 8, 5);
        TextureTable tt = MakeTextures(); // texture 1: левая половина красная,
                                          // правая синяя (ловит зеркало)

        // Игрок смотрит на запад: dirX = -1, dirY = 0. Сущность на глубине 2.
        const PlayerState pWest{4.5f, 4.5f, kPi};
        auto makeEnt = [](uint8_t face) {
            Entity e;
            e.id = 1;
            e.type = "guard";
            e.face = face;
            e.x = 2.5f;
            e.y = 4.5f; // глубина 2.0, lateral 0
            e.spriteId = 1;
            return e;
        };

        // static-x: нормаль (1,0), |dirX| = 1 — полная ширина 100 px; взгляд
        // с «за» (dot(n, dir) = -1 < 0) — текстура зеркалится: левый край
        // синий, правый красный.
        {
            auto buf = RenderWithSprites(pWest, tt, map, {makeEnt(kFaceStaticX)},
                                         std::vector<SpriteDecl>{});
            CheckEq(Px(buf, 110, 100), kBlue,
                    "face static-x: mirrored left edge is blue");
            CheckEq(Px(buf, 209, 100), kRed,
                    "face static-x: mirrored right edge is red");
            CheckEq(Px(buf, 160, 100), kRed,
                    "face static-x: center (mirrored tx=1) is red");
        }
        // static-y: нормаль (0,1), взгляд вдоль X — гранёно (|dirY| = 0):
        // draw пропускается, видна стена за сущностью.
        {
            auto buf = RenderWithSprites(pWest, tt, map, {makeEnt(kFaceStaticY)},
                                         std::vector<SpriteDecl>{});
            CheckEq(Px(buf, 160, 100), kOrange,
                    "face static-y: edge-on draw skipped (wall visible)");
        }
        // two: static-x + static-y; static-y гранёный — результат тот же,
        // что static-x в одиночку.
        {
            auto buf = RenderWithSprites(pWest, tt, map, {makeEnt(kFaceTwo)},
                                         std::vector<SpriteDecl>{});
            CheckEq(Px(buf, 110, 100), kBlue,
                    "face two: static-x part drawn (mirrored left blue)");
            CheckEq(Px(buf, 209, 100), kRed,
                    "face two: static-x part drawn (mirrored right red)");
        }

        // Игрок смотрит на север: dirX = 0, dirY = 1. Сущность на глубине 2.
        const PlayerState pNorth{4.5f, 4.5f, kPi / 2.0f};
        auto makeEntN = [](uint8_t face) {
            Entity e;
            e.id = 1;
            e.type = "guard";
            e.face = face;
            e.x = 4.5f;
            e.y = 6.5f; // глубина 2.0, lateral 0
            e.spriteId = 1;
            return e;
        };
        // static-y: полная ширина, без зеркала (взгляд «лицом»): левый край
        // красный, правый синий.
        {
            auto buf = RenderWithSprites(pNorth, tt, map, {makeEntN(kFaceStaticY)},
                                         std::vector<SpriteDecl>{});
            CheckEq(Px(buf, 110, 100), kRed,
                    "face static-y: left edge is red (no mirror)");
            CheckEq(Px(buf, 209, 100), kBlue,
                    "face static-y: right edge is blue (no mirror)");
        }
        // static-x: гранёно (|dirX| = 0) — draw пропускается; видна стена
        // за сущностью: взгляд на север бьёт в Y-боковую стену (side==1) —
        // затемнённая (kOrangeDark).
        {
            auto buf = RenderWithSprites(pNorth, tt, map, {makeEntN(kFaceStaticX)},
                                         std::vector<SpriteDecl>{});
            CheckEq(Px(buf, 160, 100), kOrangeDark,
                    "face static-x: edge-on draw skipped (wall visible)");
        }

        // Игрок смотрит на юг: dirY = -1 — для static-y взгляд с «за»:
        // зеркало.
        const PlayerState pSouth{4.5f, 4.5f, -kPi / 2.0f};
        auto makeEntS = [](uint8_t face) {
            Entity e;
            e.id = 1;
            e.type = "guard";
            e.face = face;
            e.x = 4.5f;
            e.y = 2.5f; // глубина 2.0 (dirY = -1, vy = -2)
            e.spriteId = 1;
            return e;
        };
        {
            auto buf = RenderWithSprites(pSouth, tt, map, {makeEntS(kFaceStaticY)},
                                         std::vector<SpriteDecl>{});
            CheckEq(Px(buf, 110, 100), kBlue,
                    "face static-y: mirrored left edge is blue (view from behind)");
            CheckEq(Px(buf, 209, 100), kRed,
                    "face static-y: mirrored right edge is red (view from behind)");
        }
    }

    std::printf("\n%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
