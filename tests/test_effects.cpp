// Headless-тест визуальных эффектов шага 5c-6c (TDD §8.7), без SDL.
//
// Сборка через CMake: цель test_effects (src/raycast.cpp + src/texture.cpp).
// Запуск: ctest -C Release  (или напрямую test_effects.exe)
//
// Проверяем чистую математику effects.h (Lerp/FogFactor/TopLightFactor/
// ScaleRGB/таблица виньетки/ApplyVignette/ApplyScreenTint/ShiftFrame/Shake)
// и её применение в raycast::RenderWorld: туман (стены — по perpDist
// колонки; пол/потолок — по расстоянию каждого ряда), верхний свет
// (градиент по высоте стены), tint спрайтов (статусы: заморозка/яд/огонь,
// вспышки урона) и fade спрайтов (смешивание непрозрачных пикселей с
// фоном по эффективной альфе).
// Дефолт fx::WorldFx() — эффекты выключены, кадр не меняется.

#include "effects.h"
#include "raycast.h"
#include "texture.h"
#include "palette.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

constexpr int kW = 320;
constexpr int kH = 200;

constexpr uint32_t kRed    = 0xFFFF0000;
constexpr uint32_t kBlue   = 0xFF0000FF;
constexpr uint32_t kGreen  = 0xFF00FF00;
constexpr uint32_t kWhite  = 0xFFFFFFFF;
constexpr uint32_t kCyan   = 0xFF00FFFF;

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

// ---------------------------------------------------------------------------
// effects.h: чистая математика.
// ---------------------------------------------------------------------------

void TestLerp()
{
    // Срединный lerp: 0x11=17 -> 17+25.5=42.5->43=0x2B и т.д.
    CheckEq(fx::Lerp(0xFF112233u, 0xFF445566u, 0.5f), 0xFF2B3C4Du,
            "fx::Lerp midpoint");
    // Концы: t=0 — from, t=1 — to.
    CheckEq(fx::Lerp(kRed, kBlue, 0.0f), kRed, "fx::Lerp t=0");
    CheckEq(fx::Lerp(kRed, kBlue, 1.0f), kBlue, "fx::Lerp t=1");
    // t зажимается в 0..1.
    CheckEq(fx::Lerp(kRed, kBlue, -1.0f), kRed, "fx::Lerp t<0 clamp");
    CheckEq(fx::Lerp(kRed, kBlue, 2.0f), kBlue, "fx::Lerp t>1 clamp");
    // Alpha берётся из from.
    CheckEq(fx::Lerp(0xFF000000u, kWhite, 1.0f) & 0xFF000000u, 0xFF000000u,
            "fx::Lerp alpha from");
}

void TestFogFactor()
{
    Check(Near(fx::FogFactor(3.5f, 7.0f), 0.5f), "FogFactor 3.5/7 = 0.5");
    Check(Near(fx::FogFactor(10.0f, 7.0f), 1.0f), "FogFactor > max = 1");
    Check(Near(fx::FogFactor(1.0f, 0.0f), 0.0f), "FogFactor max=0 -> 0");
    Check(Near(fx::FogFactor(1.0f, std::numeric_limits<float>::infinity()), 0.0f),
          "FogFactor max=inf -> 0");
    Check(Near(fx::FogFactor(1.0f, -5.0f), 0.0f), "FogFactor max<0 -> 0");
}

void TestTopLightFactor()
{
    // Колонна drawStart=72, drawEnd=128 (высота 56): сверху — 1, снизу — 1/56.
    Check(Near(fx::TopLightFactor(72.0f, 72.0f, 56.0f, 1.0f), 1.0f),
          "TopLight top row = 1");
    Check(Near(fx::TopLightFactor(127.0f, 72.0f, 56.0f, 1.0f), 1.0f / 56.0f),
          "TopLight bottom row = 1/56");
    Check(Near(fx::TopLightFactor(99.0f, 72.0f, 56.0f, 1.0f),
               1.0f - 27.0f / 56.0f),
          "TopLight mid row");
    // k <= 0 — выключен.
    Check(Near(fx::TopLightFactor(127.0f, 72.0f, 56.0f, 0.0f), 1.0f),
          "TopLight k=0 -> 1");
    // Сильный свет — зажат в 0.
    Check(Near(fx::TopLightFactor(127.0f, 72.0f, 56.0f, 2.0f), 0.0f),
          "TopLight k=2 bottom clamped 0");
}

void TestScaleRGB()
{
    CheckEq(fx::ScaleRGB(kRed, 0.5f), 0xFF800000u, "ScaleRGB red*0.5");
    CheckEq(fx::ScaleRGB(0xFF808080u, 0.25f), 0xFF202020u, "ScaleRGB gray*0.25");
    CheckEq(fx::ScaleRGB(kWhite, 2.0f), kWhite, "ScaleRGB clamp high");
    CheckEq(fx::ScaleRGB(kWhite, 0.0f), 0xFF000000u, "ScaleRGB *0 keeps alpha");
}

void TestVignetteTable()
{
    std::vector<float> table;
    fx::BuildVignetteTable(table, kW, kH);
    Check(table.size() == (size_t)kW * kH, "vignette table size 320x200");
    // Центральный пиксель (160,100) — ровно 1.0.
    Check(table[(size_t)100 * kW + 160] == 1.0f, "vignette center = 1");
    // Углы < 1 (ровно 0).
    Check(table[0] < 1.0f, "vignette corner TL < 1");
    Check(table[(size_t)(kH - 1) * kW + (kW - 1)] < 1.0f,
          "vignette corner BR < 1");
    // Все значения в [0,1]; монотонность: центр > середина края > угол.
    bool inRange = true;
    for (float v : table)
        inRange = inRange && v >= 0.0f && v <= 1.0f;
    Check(inRange, "vignette values in [0,1]");
    const float center = table[(size_t)100 * kW + 160];
    const float edgeMid = table[(size_t)0 * kW + 160];
    Check(center > edgeMid && edgeMid > table[0],
          "vignette monotonic center > edge > corner");

    // Маленькая таблица 3x3: центр = 1, углы = 0, середина края =
    // 1 - 1/sqrt(2).
    std::vector<float> t3;
    fx::BuildVignetteTable(t3, 3, 3);
    Check(t3[(size_t)1 * 3 + 1] == 1.0f, "vignette 3x3 center = 1");
    Check(t3[0] == 0.0f, "vignette 3x3 corner = 0");
    Check(Near(t3[(size_t)1 * 3 + 0], 1.0f - 1.0f / std::sqrtf(2.0f), 1e-4f),
          "vignette 3x3 edge mid");
}

void TestApplyVignette()
{
    std::vector<float> t3;
    fx::BuildVignetteTable(t3, 3, 3);
    // Белая 3x3: центр не меняется (коэффициент 1), углы -> чёрные
    // (коэффициент 0), середина края -> 1 - 1/sqrt(2).
    std::vector<uint32_t> buf(9, kWhite);
    fx::ApplyVignette(t3, buf.data(), buf.size(), 1.0f);
    CheckEq(buf[(size_t)1 * 3 + 1], kWhite, "vignette strength=1 center white");
    CheckEq(buf[0], 0xFF000000u, "vignette strength=1 corner black");
    CheckEq(buf[(size_t)1 * 3 + 0],
            fx::ScaleRGB(kWhite, 1.0f - 1.0f / std::sqrtf(2.0f)),
            "vignette strength=1 edge mid");
    // strength = 0 — кадр не меняется.
    std::vector<uint32_t> buf2(9, kWhite);
    fx::ApplyVignette(t3, buf2.data(), buf2.size(), 0.0f);
    bool unchanged = true;
    for (uint32_t c : buf2)
        unchanged = unchanged && c == kWhite;
    Check(unchanged, "vignette strength=0 no-op");
}

void TestApplyScreenTint()
{
    std::vector<uint32_t> buf = {kRed, kGreen, kWhite};
    // alpha = 0 — без изменений.
    std::vector<uint32_t> b0 = buf;
    fx::ApplyScreenTint(b0.data(), b0.size(), kWhite, 0.0f);
    Check(b0 == buf, "screen tint alpha=0 no-op");
    // alpha = 0.5 — lerp к белому.
    fx::ApplyScreenTint(buf.data(), buf.size(), kWhite, 0.5f);
    CheckEq(buf[0], fx::Lerp(kRed, kWhite, 0.5f), "screen tint red 0.5");
    CheckEq(buf[1], fx::Lerp(kGreen, kWhite, 0.5f), "screen tint green 0.5");
    CheckEq(buf[2], kWhite, "screen tint white stays");
    // alpha = 1 — весь кадр в цвет.
    fx::ApplyScreenTint(buf.data(), buf.size(), kCyan, 1.0f);
    bool allCyan = true;
    for (uint32_t c : buf)
        allCyan = allCyan && c == kCyan;
    Check(allCyan, "screen tint alpha=1 all cyan");
}

void TestShiftFrame()
{
    // 4x3 с уникальными значениями: buf[y*4+x] = y*10 + x.
    std::vector<uint32_t> buf(12);
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 4; ++x)
            buf[(size_t)y * 4 + x] = (uint32_t)(y * 10 + x);
    const std::vector<uint32_t> src = buf;
    // Сдвиг (1,1): контент перемещается на (+1,+1): dst[x][y] =
    // src[x-1][y-1], краевые — повтор края.
    fx::ShiftFrame(buf.data(), 4, 3, 1, 1);
    CheckEq(buf[(size_t)0 * 4 + 0], src[(size_t)0 * 4 + 0],
            "shift(1,1) TL clamped to corner");
    CheckEq(buf[(size_t)1 * 4 + 1], src[(size_t)0 * 4 + 0],
            "shift(1,1) interior");
    CheckEq(buf[(size_t)2 * 4 + 3], src[(size_t)1 * 4 + 2],
            "shift(1,1) BR");
    CheckEq(buf[(size_t)2 * 4 + 0], src[(size_t)1 * 4 + 0],
            "shift(1,1) bottom edge clamped y");
    CheckEq(buf[(size_t)0 * 4 + 3], src[(size_t)0 * 4 + 2],
            "shift(1,1) right edge clamped x");
    // Сдвиг (0,0) — без изменений.
    buf = src;
    fx::ShiftFrame(buf.data(), 4, 3, 0, 0);
    Check(buf == src, "shift(0,0) no-op");
}

void TestShake()
{
    fx::Shake s;
    Check(s.mag == 0.0f && s.ox == 0 && s.oy == 0, "shake default off");
    s.Add(4.0f);
    Check(Near(s.mag, 4.0f), "shake Add sets mag");
    // Add с меньшим значением не усиливает.
    s.Add(1.0f);
    Check(Near(s.mag, 4.0f), "shake Add smaller no-op");
    s.Tick();
    Check(std::fabsf(s.mag) < 4.0f, "shake Tick decays mag");
    Check(std::abs(s.ox) <= 4 && std::abs(s.oy) <= 4,
          "shake offsets within mag");
    // Затухает до нуля: mag < 0.5 -> 0, сдвиги сбрасываются.
    for (int i = 0; i < 100 && s.mag > 0.0f; ++i)
        s.Tick();
    Check(s.mag == 0.0f && s.ox == 0 && s.oy == 0, "shake decays to zero");
}

// ---------------------------------------------------------------------------
// raycast::RenderWorld: туман, верхний свет, tint спрайтов.
// ---------------------------------------------------------------------------

// Карта 8x8: колонна стен x=5 (id 1), остальное пол. Игрок (1.5, 4.5),
// смотрит на +X: центральная колонка (x=160) попадает в стену x=5 на
// perpDist = 3.5; lineHeight = (int)(200/3.5) = 57, drawStart = 72,
// drawEnd = 128 (высота колонны 56).
// Расстояние от камеры до точки пола/потолка в ряду y центральной колонки
// (x=160): cameraX = 0 -> rayDir = (1, 0), rayLen = 1; camY = (100-(y+0.5))/100,
// dirZ = camY/2, t = (targetZ-0.5)/dirZ — те же формулы, что в samplePlane.
float RowDist(int y, float targetZ)
{
    const float camY = (100.0f - (float)(y + 0.5f)) / 100.0f;
    const float dirZ = camY * 0.5f;
    return (targetZ - 0.5f) / dirZ;
}

WorldMap MakeFogMap()
{
    WorldMap map;
    map.w = 8;
    map.h = 8;
    map.cells.assign(64, 0);
    for (int y = 0; y < 8; ++y)
        map.cells[(size_t)y * 8 + 5] = 1;
    return map;
}

void TestRenderedFogAndTopLight()
{
    const WorldMap map = MakeFogMap();
    PlayerState p;
    p.x = 1.5f;
    p.y = 4.5f;
    p.angle = 0.0f;
    TextureTable textures; // пустая: стены — палитровый fallback
    std::vector<uint32_t> buf((size_t)kW * kH, 0);

    const uint32_t wallBase = kSweetie16[1];
    const uint32_t floorBase = kSweetie16[0];
    const uint32_t ceilBase = kSweetie16[8];

    // Дефолт fx::WorldFx() — всё выключено: кадр как без эффектов.
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {}, {}, {}, {},
                         false);
    CheckEq(buf[(size_t)100 * kW + 160], wallBase, "default fx: wall base");
    CheckEq(buf[(size_t)190 * kW + 160], floorBase, "default fx: floor base");
    CheckEq(buf[(size_t)50 * kW + 160], ceilBase, "default fx: ceiling base");

    // Туман: цвет kCyan, maxDist = 7. Стена — по perpDist колонки:
    // 3.5/7 = 0.5. Пол/потолок — по расстоянию каждого ряда (RowDist):
    // ближние ряды дымчатее стены, дальние — сильнее.
    fx::WorldFx fx;
    fx.fogColor = kCyan;
    fx.fogMaxDist = 7.0f;
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {}, {}, {}, {},
                         false, fx);
    CheckEq(buf[(size_t)100 * kW + 160], fx::Lerp(wallBase, kCyan, 0.5f),
            "fog: wall lerp 0.5");
    CheckEq(buf[(size_t)190 * kW + 160],
            fx::Lerp(floorBase, kCyan, fx::FogFactor(RowDist(190, 0.0f), 7.0f)),
            "fog: floor per-row factor");
    CheckEq(buf[(size_t)50 * kW + 160],
            fx::Lerp(ceilBase, kCyan, fx::FogFactor(RowDist(50, 1.0f), 7.0f)),
            "fog: ceiling per-row factor");
    // Ряд пола у основания стены (y=128) на почти том же расстоянии, что
    // сама стена: коэффициент ~0.5, как у стены.
    Check(Near(fx::FogFactor(RowDist(128, 0.0f), 7.0f), 0.5f, 0.01f),
          "fog: floor row at wall base ~ wall factor");
    // Ближний ряд пола (y=199) заметно меньше задымлен, чем стена —
    // именно то, что исправляет по-рядовый туман.
    Check(fx::FogFactor(RowDist(199, 0.0f), 7.0f) < 0.2f,
          "fog: near floor less fogged than wall");

    // maxDist = 3.5 — стена на этом расстоянии полностью в тумане, а
    // ближний ряд пола (RowDist(199) ~ 1.0) — нет.
    fx.fogMaxDist = 3.5f;
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {}, {}, {}, {},
                         false, fx);
    CheckEq(buf[(size_t)100 * kW + 160], kCyan, "fog: wall fully fogged");
    CheckEq(buf[(size_t)199 * kW + 160],
            fx::Lerp(floorBase, kCyan, fx::FogFactor(RowDist(199, 0.0f), 3.5f)),
            "fog: near floor not fully fogged");

    // Верхний свет k=1: градиент по высоте колонны (только стены).
    fx = fx::WorldFx();
    fx.topLightK = 1.0f;
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {}, {}, {}, {},
                         false, fx);
    CheckEq(buf[(size_t)72 * kW + 160], wallBase, "top light: top row unchanged");
    CheckEq(buf[(size_t)127 * kW + 160],
            fx::ScaleRGB(wallBase, 1.0f / 56.0f),
            "top light: bottom row 1/56");
    CheckEq(buf[(size_t)190 * kW + 160], floorBase, "top light: floor untouched");
    CheckEq(buf[(size_t)50 * kW + 160], ceilBase, "top light: ceiling untouched");
}

// Карта-периметр 8x8 (стены id 1). Игрок (1.5, 1.5) смотрит на +X;
// сущность-биллборд (4.5, 1.5) — по оси взгляда, depth = 3.0 < zbuffer 5.5.
// Спрайт 4x4 сплошной красный (textureId 2 — не путать с ID стен 1,
// иначе стена под спрайтом нарисует ту же текстуру, а не палитровый
// fallback).
void TestSpriteTint()
{
    WorldMap map;
    map.w = 8;
    map.h = 8;
    map.cells.assign(64, 0);
    for (int i = 0; i < 8; ++i) {
        map.cells[i] = 1;
        map.cells[(size_t)7 * 8 + i] = 1;
        map.cells[i * 8] = 1;
        map.cells[(size_t)i * 8 + 7] = 1;
    }
    PlayerState p;
    p.x = 1.5f;
    p.y = 1.5f;
    p.angle = 0.0f;

    TextureTable textures;
    Texture tex;
    tex.w = 4;
    tex.h = 4;
    tex.source = TextureSource::Atlas;
    tex.rgba.assign(16, kRed);
    Check(textures.SetTexture(2, tex), "sprite texture loaded");

    Entity e;
    e.id = 1;
    e.type = "crate";
    e.x = 4.5f;
    e.y = 1.5f;
    e.spriteId = 2;
    e.kind = kEntityBillboard;
    e.face = kFaceBillboard;

    std::vector<uint32_t> buf((size_t)kW * kH, 0);

    // Без tint: пиксель спрайта — цвет текстуры.
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {e}, {}, {}, {},
                         false);
    CheckEq(buf[(size_t)100 * kW + 160], kRed, "sprite no tint: red pixel");
    // Пиксель вне спрайта (y=140 > bottomEdge 133) — пол, tint не трогает.
    CheckEq(buf[(size_t)140 * kW + 160], kSweetie16[0],
            "sprite no tint: floor outside sprite");

    // Tint: синий (заморозка), strength 0.5 — lerp к синему.
    e.tint = kBlue;
    e.tintStrength = 0.5f;
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {e}, {}, {}, {},
                         false);
    CheckEq(buf[(size_t)100 * kW + 160], fx::Lerp(kRed, kBlue, 0.5f),
            "sprite tint: lerp red->blue 0.5");
    CheckEq(buf[(size_t)140 * kW + 160], kSweetie16[0],
            "sprite tint: floor outside sprite untouched");
}

// Та же карта, что TestSpriteTint: спрайт 4x4 красный, depth 3.0.
// Фон под пикселем спрайта (160,100) — стена x=7 (side 0, без текстуры):
// палитровый fallback kSweetie16[1]. fade — смешивание непрозрачных
// пикселей спрайта с фоном по эффективной альфе = 255 * fade.
void TestSpriteFade()
{
    WorldMap map;
    map.w = 8;
    map.h = 8;
    map.cells.assign(64, 0);
    for (int i = 0; i < 8; ++i) {
        map.cells[i] = 1;
        map.cells[(size_t)7 * 8 + i] = 1;
        map.cells[i * 8] = 1;
        map.cells[(size_t)i * 8 + 7] = 1;
    }
    PlayerState p;
    p.x = 1.5f;
    p.y = 1.5f;
    p.angle = 0.0f;

    TextureTable textures;
    Texture tex;
    tex.w = 4;
    tex.h = 4;
    tex.source = TextureSource::Atlas;
    tex.rgba.assign(16, kRed);
    Check(textures.SetTexture(2, tex), "sprite fade: texture loaded");

    Entity e;
    e.id = 1;
    e.type = "crate";
    e.x = 4.5f;
    e.y = 1.5f;
    e.spriteId = 2;
    e.kind = kEntityBillboard;
    e.face = kFaceBillboard;

    std::vector<uint32_t> buf((size_t)kW * kH, 0);

    // fade = 1 (дефолт): спрайт непрозрачен — как без fade.
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {e}, {}, {}, {},
                         false);
    CheckEq(buf[(size_t)100 * kW + 160], kRed, "sprite fade 1: opaque");

    // fade = 0.5: смешивание с фоном (стеной) по эффективной альфе.
    e.fade = 0.5f;
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {e}, {}, {}, {},
                         false);
    CheckEq(buf[(size_t)100 * kW + 160],
            fx::Lerp(kSweetie16[1], kRed, 0.5f),
            "sprite fade 0.5: blend with wall");
    // Фон вне спрайта не трогается.
    CheckEq(buf[(size_t)140 * kW + 160], kSweetie16[0],
            "sprite fade 0.5: floor outside sprite untouched");

    // fade = 0: спрайт невидим — фон как есть.
    e.fade = 0.0f;
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {e}, {}, {}, {},
                         false);
    CheckEq(buf[(size_t)100 * kW + 160], kSweetie16[1],
            "sprite fade 0: background unchanged");

    // Tint + fade: сначала tint (к tint-цвету), затем смешивание с фоном.
    e.tint = kBlue;
    e.tintStrength = 1.0f;
    e.fade = 0.5f;
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {e}, {}, {}, {},
                         false);
    CheckEq(buf[(size_t)100 * kW + 160],
            fx::Lerp(kSweetie16[1], kBlue, 0.5f),
            "sprite tint+fade: tint then blend");
}

// Та же карта, что TestSpriteFade: асимметричный спрайт 4x4 (левая половина
// красная, правая — синяя), billboard, depth 3.0. flip=false (дефолт) —
// текстура как есть; flip=true — зеркало по горизонтали: левый пиксель
// спрайта синий, правый — красный.
void TestSpriteFlip()
{
    WorldMap map;
    map.w = 8;
    map.h = 8;
    map.cells.assign(64, 0);
    for (int i = 0; i < 8; ++i) {
        map.cells[i] = 1;
        map.cells[(size_t)7 * 8 + i] = 1;
        map.cells[i * 8] = 1;
        map.cells[(size_t)i * 8 + 7] = 1;
    }
    PlayerState p;
    p.x = 1.5f;
    p.y = 1.5f;
    p.angle = 0.0f;

    TextureTable textures;
    Texture tex;
    tex.w = 4;
    tex.h = 4;
    tex.source = TextureSource::Atlas;
    // Левая половина красная, правая — синяя (асимметрия обязательна).
    tex.rgba.assign(16, kRed);
    for (int y = 0; y < 4; ++y) {
        tex.rgba[(size_t)y * 4 + 2] = kBlue;
        tex.rgba[(size_t)y * 4 + 3] = kBlue;
    }
    Check(textures.SetTexture(2, tex), "sprite flip: texture loaded");

    Entity e;
    e.id = 1;
    e.type = "crate";
    e.x = 4.5f;
    e.y = 1.5f;
    e.spriteId = 2;
    e.kind = kEntityBillboard;
    e.face = kFaceBillboard;

    std::vector<uint32_t> buf((size_t)kW * kH, 0);

    // flip=false (дефолт): левый пиксель спрайта красный, правый — синий.
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {e}, {}, {}, {},
                         false);
    CheckEq(buf[(size_t)100 * kW + 140], kRed, "sprite flip off: left is red");
    CheckEq(buf[(size_t)100 * kW + 180], kBlue, "sprite flip off: right is blue");

    // flip=true: текстура зеркалится — левый пиксель синий, правый красный.
    e.flip = true;
    raycast::RenderWorld(buf.data(), kW, kH, p, map, textures, {e}, {}, {}, {},
                         false);
    CheckEq(buf[(size_t)100 * kW + 140], kBlue, "sprite flip on: left is blue");
    CheckEq(buf[(size_t)100 * kW + 180], kRed, "sprite flip on: right is red");
}

} // namespace

int main()
{
    TestLerp();
    TestFogFactor();
    TestTopLightFactor();
    TestScaleRGB();
    TestVignetteTable();
    TestApplyVignette();
    TestApplyScreenTint();
    TestShiftFrame();
    TestShake();
    TestRenderedFogAndTopLight();
    TestSpriteTint();
    TestSpriteFade();
    TestSpriteFlip();

    if (g_failures == 0) {
        std::printf("ALL TESTS PASSED\n");
        return 0;
    }
    std::printf("%d FAILURES\n", g_failures);
    return 1;
}
