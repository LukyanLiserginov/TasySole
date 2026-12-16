#pragma once

#include <cstdint>
#include <vector>

#include "effects.h"
#include "map.h"
#include "texture.h"
#include "tsrc.h"
#include "world.h"

// ---------------------------------------------------------------------------
// Wolf3D-style рейкастер (DDA по LodeV), чистая математика БЕЗ SDL:
// рисует кадр в ARGB8888-буфер (width*height, row-major) и поверх —
// отладочную мини-карту в правом верхнем углу.
//
// Карта динамическая (WorldMap, до 256x256): размеры и содержимое приходят
// из __map__/.tsrc, а не из констант. Вызывается из FrameRenderer::RenderWorld
// и из headless-тестов — поэтому здесь нет ни одного SDL-заголовка.
// ---------------------------------------------------------------------------
namespace raycast
{
// Стены: wallId = значение клетки карты (0 — пол, ID 1..255). Сэмплирование
// per-texture по LodeV: texX = wallX * texture.w с зеркалом по стороне/
// направлению луча, texY — шаг texture.h/lineHeight с обёрткой; side==1
// пиксель затемняется (R,G,B /2). Нет текстуры — однотонный fallback
// (Sweetie16 по ID клетки; для стены-сущности — по minimapColor декларации).
// Стены-сущности (declarative presets, kind==wall): блокирующая стена/
// закрытая дверь (state < 0.5) — непроходимая клетка: DDA останавливается на
// ней, колонна рисуется как стена (спрайт типа из __sprites__, если задан).
// Открытая дверь — проходима и колонной не рисуется (распахнута).
// Пол/потолок (TDD §5.4): per-cell — клетка пола/потолка в точке пересечения
// луча с плоскостью, ID из сеток floors/ceilings (0-F); сетки пусты —
// палитровые default'ы palette[0]/palette[8].
// Спрайты-биллборды (declarative presets): все billboard-сущности (кроме
// kind==wall) — после стен, до мини-карты; маппинг текстуры по типу
// (sprites), сортировка дальние -> ближние, Z-буфер по колоннам из DDA
// (perpDist): спрайт рисуется, пока его глубина меньше расстояния до стены в
// этой колонне. Нет спрайта — fallback 1x1 цвет minimapColor. Billboard-
// сущности рисуются на мини-карте точками 1-2 px; стены — как клетки-стены.
// Эффекты (шаг 5c-6c, TDD §8.7): worldFx — туман (lerp всей колонны к
// fogColor по FogFactor(perpDist, fogMaxDist), один коэффициент на колонну)
// и верхний свет (градиент яркости стены сверху вниз, TopLightFactor);
// tint спрайтов — по полям Entity::tint/tintStrength (lerp непрозрачных
// пикселей к tint). Дефолт fx::WorldFx() — всё выключено.
void RenderWorld(uint32_t* pixels, int width, int height,
                 const PlayerState& p, const WorldMap& map,
                 const TextureTable& textures,
                 const std::vector<Entity>& entities,
                 const std::vector<uint8_t>& floors,
                 const std::vector<uint8_t>& ceilings,
                 const std::vector<SpriteDecl>& sprites = {},
                  bool drawMinimap = true,
                 const fx::WorldFx& worldFx = fx::WorldFx());
} // namespace raycast
