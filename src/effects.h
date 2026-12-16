#pragma once

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

// ---------------------------------------------------------------------------
// Шаг 5c-6c: лёгкие визуальные эффекты (TDD §8.7) — чистая математика
// без SDL. Применяется в raycast.cpp (туман, верхний свет, tint спрайтов)
// и renderer.cpp (виньетка, tint кадра, тряска). Тестируется headless
// (test_effects). Все значения по умолчанию — выключены (кадр не меняется),
// поэтому демо-скрипт и существующие тесты работают без изменений.
// ---------------------------------------------------------------------------
namespace fx
{
// ARGB8888 lerp: from + (to - from) * t, по каждому RGB-каналу; t
// зажимается в 0..1; alpha берётся из `from` (кадр непрозрачный).
inline uint32_t Lerp(uint32_t from, uint32_t to, float t)
{
    if (t < 0.0f)
        t = 0.0f;
    if (t > 1.0f)
        t = 1.0f;
    const auto mix = [](uint32_t a, uint32_t b, float t) -> uint32_t {
        return (uint32_t)((float)a + ((float)b - (float)a) * t + 0.5f);
    };
    return (from & 0xFF000000u) |
           (mix((from >> 16) & 0xFFu, (to >> 16) & 0xFFu, t) << 16) |
           (mix((from >> 8) & 0xFFu, (to >> 8) & 0xFFu, t) << 8) |
           mix(from & 0xFFu, to & 0xFFu, t);
}

// Туман: коэффициент clamp(perpDist / maxDist, 0..1). maxDist <= 0 или
// inf — тумана нет (коэффициент 0).
inline float FogFactor(float perpDist, float maxDist)
{
    if (!(maxDist > 0.0f) || !std::isfinite(maxDist))
        return 0.0f;
    const float t = perpDist / maxDist;
    if (t < 0.0f)
        return 0.0f;
    if (t > 1.0f)
        return 1.0f;
    return t;
}

// Верхний свет: градиент яркости стены сверху вниз:
// 1 - k * (y - top) / colHeight, зажат в 0..1. k <= 0 — выключен
// (возвращает 1).
inline float TopLightFactor(float y, float top, float colHeight, float k)
{
    if (k <= 0.0f || colHeight <= 0.0f)
        return 1.0f;
    const float t = (y - top) / colHeight;
    float f = 1.0f - k * t;
    if (f < 0.0f)
        return 0.0f;
    if (f > 1.0f)
        return 1.0f;
    return f;
}

// Умножить RGB на коэффициент (alpha не трогать), результат зажат в 0..255.
inline uint32_t ScaleRGB(uint32_t c, float k)
{
    if (k < 0.0f)
        k = 0.0f;
    if (k > 1.0f)
        k = 1.0f;
    const auto mul = [](uint32_t v, float k) -> uint32_t {
        const uint32_t r = (uint32_t)(v * k + 0.5f);
        return r > 255u ? 255u : r;
    };
    return (c & 0xFF000000u) |
           (mul((c >> 16) & 0xFFu, k) << 16) |
           (mul((c >> 8) & 0xFFu, k) << 8) |
           mul(c & 0xFFu, k);
}

// Таблица коэффициентов виньетки (w*h float): радиальная от центрального
// пикселя (w/2, h/2), нормированная расстоянием до угла: центр = 1,
// углы < 1 (угловые пиксели = 0). Считается один раз на разрешение.
inline void BuildVignetteTable(std::vector<float>& table, int w, int h)
{
    table.assign((size_t)w * h, 1.0f);
    const float cx = (float)(w / 2);
    const float cy = (float)(h / 2);
    const float maxD = std::sqrtf(cx * cx + cy * cy);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float dx = (float)x - cx;
            const float dy = (float)y - cy;
            const float d = std::sqrtf(dx * dx + dy * dy) / maxD;
            float v = 1.0f - d;
            if (v < 0.0f)
                v = 0.0f;
            if (v > 1.0f)
                v = 1.0f;
            table[(size_t)y * w + x] = v;
        }
    }
}

// Виньетка in place: pixel *= 1 - strength * (1 - table[i]).
// strength зажат в 0..1; strength = 0 — кадр не меняется.
inline void ApplyVignette(const std::vector<float>& table, uint32_t* pixels,
                          size_t count, float strength)
{
    if (strength <= 0.0f)
        return;
    if (strength > 1.0f)
        strength = 1.0f;
    for (size_t i = 0; i < count; ++i)
        pixels[i] = ScaleRGB(pixels[i], 1.0f - strength * (1.0f - table[i]));
}

// Тинт кадра: pixel = Lerp(pixel, color, alpha) — весь кадр.
// alpha зажат в 0..1; alpha = 0 — кадр не меняется.
inline void ApplyScreenTint(uint32_t* pixels, size_t count, uint32_t color,
                            float alpha)
{
    if (alpha <= 0.0f)
        return;
    if (alpha > 1.0f)
        alpha = 1.0f;
    for (size_t i = 0; i < count; ++i)
        pixels[i] = Lerp(pixels[i], color, alpha);
}

// Сдвиг содержимого кадра на (ox, oy): dst[x][y] = src[x-ox][y-oy]
// (контент перемещается на (ox, oy)); чтение за границей зажимается к
// краю (краевые пиксели повторяются).
inline void ShiftFrame(uint32_t* buf, int w, int h, int ox, int oy)
{
    if (ox == 0 && oy == 0)
        return;
    std::vector<uint32_t> src(buf, buf + (size_t)w * h);
    for (int y = 0; y < h; ++y) {
        int sy = y - oy;
        if (sy < 0)
            sy = 0;
        else if (sy >= h)
            sy = h - 1;
        for (int x = 0; x < w; ++x) {
            int sx = x - ox;
            if (sx < 0)
                sx = 0;
            else if (sx >= w)
                sx = w - 1;
            buf[(size_t)y * w + x] = src[(size_t)sy * w + sx];
        }
    }
}

// Детерминированный xorshift32 (seed обновляется на месте): воспроизводимо
// headless-ом.
inline uint32_t Xorshift32(uint32_t& seed)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

// Тряска экрана: затухающий случайный сдвиг начала кадра. mag — остаточная
// амплитуда в пикселях; каждый Tick() выбирает новый случайный сдвиг в
// [-mag, +mag] и затухает mag (x0.85). mag < 0.5 — тряска закончилась.
// Случайность детерминированная (xorshift32) — воспроизводима headless.
struct Shake
{
    float mag = 0.0f;
    int ox = 0;
    int oy = 0;

    void Add(float m)
    {
        if (m > mag)
            mag = m;
    }

    void Tick()
    {
        if (mag < 0.5f) {
            mag = 0.0f;
            ox = 0;
            oy = 0;
            return;
        }
        static uint32_t seed = 0x9E3779B9u;
        const float rx = (float)(Xorshift32(seed) % 10000u) / 10000.0f; // [0,1)
        const float ry = (float)(Xorshift32(seed) % 10000u) / 10000.0f;
        const float spread = std::floorf(mag + 0.5f);
        ox = (int)std::lroundf((rx * 2.0f - 1.0f) * spread);
        oy = (int)std::lroundf((ry * 2.0f - 1.0f) * spread);
        mag *= 0.85f;
    }
};

// Состояние эффектов мира (raycast.cpp): туман и верхний свет.
// Дефолт — выключено: fogMaxDist = inf (тумана нет), topLightK = 0.
struct WorldFx
{
    uint32_t fogColor = 0;
    float fogMaxDist = std::numeric_limits<float>::infinity();
    float topLightK = 0.0f;
};

} // namespace fx
