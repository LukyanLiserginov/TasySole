#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "effects.h"
#include "map.h"
#include "texture.h"
#include "tsrc.h"
#include "world.h"

// Буфер кадра без SDL (TDD §9.1, шаг 5c-7): 320x200 ARGB8888.
// Вся отрисовка (рейкастер, HUD, спрайты, эффекты) идёт в этот буфер;
// backend (SdlPresenter на десктопе, позже web/libretro) только забирает
// готовый кадр. Ядро не знает, куда уходит пиксель.
class FrameBuffer
{
public:
    static constexpr int kWidth  = 320;
    static constexpr int kHeight = 200;

    // Шкала окна по умолчанию для SdlPresenter: 320x200 * 3 = 960x600.
    static constexpr int kDefaultWindowScale = 3;

    // Тайл атласа по умолчанию (TDD §6.2).
    static constexpr int kTileSize = 64;

    FrameBuffer();

    void ClearFrame();
    void SetPixel(int x, int y, uint32_t color);

    // Автозагрузка atlas.png: ID 1..N, тайлы построчно (TDD §6.2).
    bool LoadAtlas(const char* path);
    void DrawSprite(int textureId, int x, int y);
    void DrawText(const char* text, int x, int y, uint32_t color, int scale = 1);
    int TextWidth(const char* text, int scale = 1);
    int TextHeight(int scale = 1);
    void DrawRect(int x, int y, int w, int h, uint32_t color);
    void DrawBitmap(const char* bits, int x, int y, uint32_t color);
    void DrawSpriteScaled(int textureId, int x, int y, int scale);

    // Рейкастер: вся математика в raycast.cpp, здесь только перенос в
    // буфер кадра. Без атласа — однотонные стены и палитровый
    // пол/потолок.
    void RenderWorld(const PlayerState& p, const WorldMap& map,
                      const std::vector<Entity>& entities,
                      const std::vector<uint8_t>& floors,
                      const std::vector<uint8_t>& ceilings,
                      const std::vector<SpriteDecl>& sprites,
                      bool drawMinimap = true);

    // Визуальные эффекты (TDD §8.7): состояние держит хост, скрипт
    // задаёт через engine.cpp. Дефолт — всё выключено (кадр не меняется).
    void SetFog(int color, float maxDist);
    void SetTopLight(float k);
    void SetVignette(float strength);
    void SetScreenTint(int r, int g, int b, float alpha);
    void AddScreenShake(float mag);

    // Пост-проход кадра: тряска + виньетка/тинт (один проход по 320x200).
    // Вызывается в конце Render() — после мира и HUD.
    void ApplyFrameFx();

    uint32_t* Data() { return m_buffer.data(); }
    const uint32_t* Data() const { return m_buffer.data(); }

    TextureTable& Textures() { return m_textures; }
    const TextureTable& Textures() const { return m_textures; }

private:
    std::vector<uint32_t> m_buffer; // ARGB8888
    TextureTable m_textures;
    fx::WorldFx m_worldFx;
    float m_vignetteStrength = 0.0f;
    std::vector<float> m_vignetteTable;
    uint32_t m_tintColor = 0;
    float m_tintAlpha = 0.0f;
    fx::Shake m_shake;
};
