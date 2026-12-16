#include "framebuffer.h"

#include "hud.h"
#include "raycast.h"

#include <algorithm>

FrameBuffer::FrameBuffer()
{
    m_buffer.assign(kWidth * kHeight, 0x00000000);
}

void FrameBuffer::ClearFrame()
{
    std::fill(m_buffer.begin(), m_buffer.end(), 0x00000000);
}

void FrameBuffer::SetPixel(int x, int y, uint32_t color)
{
    if (x < 0 || y < 0 || x >= kWidth || y >= kHeight)
        return;
    m_buffer[y * kWidth + x] = color;
}

bool FrameBuffer::LoadAtlas(const char* path)
{
    // Автозагрузка atlas.png: ID 1..N, тайлы построчно (TDD §6.2).
    return m_textures.LoadAtlas(path, kTileSize, TextureTable::kMinId);
}

void FrameBuffer::DrawSprite(int textureId, int x, int y)
{
    const Texture* tex = m_textures.Get(textureId);
    if (!tex)
        return;
    // Маска альфы: блендинг в backend'е не включён, поэтому прозрачные
    // пиксели спрайта не должны закрашивать буфер чёрным.
    BlitTextureMasked(m_buffer.data(), kWidth, kHeight, *tex, x, y);
}

void FrameBuffer::DrawText(const char* text, int x, int y, uint32_t color, int scale)
{
    hud::DrawText(m_buffer.data(), kWidth, kHeight, text, x, y, color, scale);
}

int FrameBuffer::TextWidth(const char* text, int scale)
{
    return hud::TextWidth(text, scale);
}

int FrameBuffer::TextHeight(int scale)
{
    return hud::TextHeight(scale);
}

void FrameBuffer::DrawRect(int x, int y, int w, int h, uint32_t color)
{
    hud::FillRect(m_buffer.data(), kWidth, kHeight, x, y, w, h, color);
}

void FrameBuffer::DrawBitmap(const char* bits, int x, int y, uint32_t color)
{
    hud::DrawBitmap(m_buffer.data(), kWidth, kHeight, bits, x, y, color);
}

void FrameBuffer::DrawSpriteScaled(int textureId, int x, int y, int scale)
{
    const Texture* tex = m_textures.Get(textureId);
    if (!tex || scale < 1)
        return;
    // Масштабированный биллборд: каждый пиксель текстуры — блок scale x scale
    // (маска альфы как в DrawSprite).
    for (int ty = 0; ty < tex->h; ++ty)
        for (int tx = 0; tx < tex->w; ++tx) {
            const uint32_t c = tex->rgba[static_cast<size_t>(ty) * tex->w + tx];
            if ((c & 0xFF000000u) != 0xFF000000u)
                continue;
            hud::FillRect(m_buffer.data(), kWidth, kHeight,
                          x + tx * scale, y + ty * scale, scale, scale, c);
        }
}

void FrameBuffer::RenderWorld(const PlayerState& p, const WorldMap& map,
                              const std::vector<Entity>& entities,
                              const std::vector<uint8_t>& floors,
                              const std::vector<uint8_t>& ceilings,
                              const std::vector<SpriteDecl>& sprites,
                              bool drawMinimap)
{
    // Вся математика рейкастера (DDA + текстуры + двери + пол/потолок +
    // спрайты-биллборды + мини-карта) — в raycast.cpp, здесь только перенос
    // в наш буфер кадров. Если атлас не загрузился, таблица пуста и
    // рейкастер рисует однотонные стены и палитровый пол/потолок.
    raycast::RenderWorld(m_buffer.data(), kWidth, kHeight, p, map, m_textures,
                         entities, floors, ceilings, sprites, drawMinimap,
                         m_worldFx);
}

// Шаг 5c-6c: визуальные эффекты (TDD §8.7). Состояние держит хост; скрипт
// задаёт через engine.cpp. Дефолт — всё выключено (кадр не меняется).
void FrameBuffer::SetFog(int color, float maxDist)
{
    m_worldFx.fogColor = (uint32_t)(color & 0xFFFFFF); // ARGB: alpha = FF
    m_worldFx.fogMaxDist = maxDist;
}

void FrameBuffer::SetTopLight(float k)
{
    m_worldFx.topLightK = k;
}

void FrameBuffer::SetVignette(float strength)
{
    if (strength < 0.0f)
        strength = 0.0f;
    if (strength > 1.0f)
        strength = 1.0f;
    m_vignetteStrength = strength;
}

void FrameBuffer::SetScreenTint(int r, int g, int b, float alpha)
{
    m_tintColor = (uint32_t)((r & 0xFF) << 16) | (uint32_t)((g & 0xFF) << 8) |
                  (uint32_t)(b & 0xFF) | 0xFF000000u;
    if (alpha < 0.0f)
        alpha = 0.0f;
    if (alpha > 1.0f)
        alpha = 1.0f;
    m_tintAlpha = alpha;
}

void FrameBuffer::AddScreenShake(float mag)
{
    m_shake.Add(mag);
}

// Пост-проход кадра без SDL: тряска (затухающий случайный сдвиг начала
// кадра) + виньетка и тинт кадра (один проход по 320x200). Вызывается в
// конце Render() — после отрисовки мира и HUD.
void FrameBuffer::ApplyFrameFx()
{
    // Тряска: сдвиг начала кадра (краевые пиксели повторяются).
    if (m_shake.mag > 0.0f) {
        m_shake.Tick();
        if (m_shake.ox != 0 || m_shake.oy != 0)
            fx::ShiftFrame(m_buffer.data(), kWidth, kHeight,
                           m_shake.ox, m_shake.oy);
    }
    // Виньетка + тинт кадра — один проход по 320x200.
    const bool hasVignette = m_vignetteStrength > 0.0f;
    const bool hasTint = m_tintAlpha > 0.0f;
    if (!hasVignette && !hasTint)
        return;
    if (hasVignette && m_vignetteTable.empty())
        fx::BuildVignetteTable(m_vignetteTable, kWidth, kHeight);
    for (size_t i = 0; i < m_buffer.size(); ++i) {
        uint32_t c = m_buffer[i];
        if (hasVignette)
            c = fx::ScaleRGB(c, 1.0f - m_vignetteStrength *
                                     (1.0f - m_vignetteTable[i]));
        if (hasTint)
            c = fx::Lerp(c, m_tintColor, m_tintAlpha);
        m_buffer[i] = c;
    }
}
