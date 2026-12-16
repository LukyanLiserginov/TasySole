#pragma once

#include "entities.h"
#include "map.h"

// ---------------------------------------------------------------------------
// Запросы мира (Phase 5c-3): рейкаст и линия видимости поверх WorldMap +
// EntityStore. Без SDL — headless-тестируется (test_world_query).
//
// Правила (declarative presets):
//   * стена — клетка карты с At != 0 или выход за карту;
//   * стена-сущность kind==wall — стена для LOS/рейкаста (plain wall всегда,
//     door пока state < 0.5);
//   * solid-сущности (billboard) НЕ стены (они блокируют только коллизии, см.
//     EntityStore::CellPassable).
// ---------------------------------------------------------------------------
namespace world_query
{
// Расстояние до ближайшей стены вдоль луча (x, y, angle), не более maxDist.
// Нет стены в пределах maxDist -> maxDist. maxDist <= 0 -> 0.
float CastRayWall(const WorldMap& map, const EntityStore& store,
                   float x, float y, float angle, float maxDist);

// Точка попадания луча: расстояние до стены, клетка стены (cx, cy), сторона
// грани (0 — пересечена граница, перпендикулярная оси X, 1 — оси Y) и
// положение вдоль грани wallX в [0, 1) (как wallX в raycast.cpp).
// false — стены нет в пределах maxDist либо луч стартует внутри стены.
bool CastRayHit(const WorldMap& map, const EntityStore& store,
                 float x, float y, float angle, float maxDist,
                 float& outDist, int& outCx, int& outCy,
                 int& outSide, float& outWallX);

// Клетка — стена? Выход за карту, At != 0 или блокирующая стена-сущность
// (kind==wall) в клетке. Solid-сущности (billboard) не стены.
bool IsWallAt(const WorldMap& map, const EntityStore& store,
              int cx, int cy);

// Линия видимости между двумя точками: на отрезке нет стены.
// Стена-сущность (kind==wall) перекрывает; solid-сущности не перекрывают.
// Совпадающие точки: видимость есть, если точка не внутри стены.
bool HasLineOfSight(const WorldMap& map, const EntityStore& store,
                     float x1, float y1, float x2, float y2);
} // namespace world_query
