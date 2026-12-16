#include "world_query.h"

#include <cmath>

namespace {

constexpr float kInf = 1e30f;

// Клетка — стена: выход за карту, At != 0 или блокирующая стена-сущность
// (kind==wall; plain wall всегда, door пока state < 0.5).
// Solid-сущности (billboard) не стены.
bool CellIsWall(const WorldMap& map, const EntityStore& store,
                int cx, int cy)
{
    if (!map.InBounds(cx, cy))
        return true;
    if (map.At(cx, cy) != 0)
        return true;
    for (const Entity& e : store.All()) {
        if ((int)std::floorf(e.x) != cx || (int)std::floorf(e.y) != cy)
            continue;
        if (e.kind == kEntityWall &&
            (e.type != "door" || e.state < 0.5f))
            return true;
    }
    return false;
}

// Ядро DDA: первая клетка-стена вдоль луча. hit == false — стены нет в
// пределах maxDist (t == maxDist) либо луч стартует внутри стены (t == 0).
// side: 0 — пересечена граница, перпендикулярная оси X, 1 — оси Y.
struct RayHit
{
    bool hit = false;
    float t = 0.0f;
    int cx = 0;
    int cy = 0;
    int side = 0;
};

RayHit CastRayCore(const WorldMap& map, const EntityStore& store,
                    float x, float y, float angle, float maxDist)
{
    RayHit r;
    if (maxDist <= 0.0f)
        return r;

    const float dirX = std::cosf(angle);
    const float dirY = std::sinf(angle);

    int cx = (int)std::floorf(x);
    int cy = (int)std::floorf(y);
    if (CellIsWall(map, store, cx, cy))
        return r;

    // DDA: t до следующего вертикального/горизонтального ребра клетки.
    float tMaxX, tMaxY, tDeltaX, tDeltaY;
    if (dirX > 0.0f) {
        tMaxX = (cx + 1.0f - x) / dirX;
        tDeltaX = 1.0f / dirX;
    } else if (dirX < 0.0f) {
        tMaxX = (x - cx) / (-dirX);
        tDeltaX = 1.0f / (-dirX);
    } else {
        tMaxX = kInf;
        tDeltaX = kInf;
    }
    if (dirY > 0.0f) {
        tMaxY = (cy + 1.0f - y) / dirY;
        tDeltaY = 1.0f / dirY;
    } else if (dirY < 0.0f) {
        tMaxY = (y - cy) / (-dirY);
        tDeltaY = 1.0f / (-dirY);
    } else {
        tMaxY = kInf;
        tDeltaY = kInf;
    }

    // Карта до 256x256: луч не может пересечь больше ~512 клеток.
    float t = 0.0f;
    int guard = 0;
    while (guard++ < 4096) {
        if (tMaxX < tMaxY) {
            t = tMaxX;
            cx += (dirX > 0.0f) ? 1 : -1;
            tMaxX += tDeltaX;
            r.side = 0;
        } else {
            t = tMaxY;
            cy += (dirY > 0.0f) ? 1 : -1;
            tMaxY += tDeltaY;
            r.side = 1;
        }
        if (t > maxDist)
            break;
        if (CellIsWall(map, store, cx, cy)) {
            r.t = t;
            r.cx = cx;
            r.cy = cy;
            r.hit = true;
            break;
        }
    }
    if (!r.hit)
        r.t = maxDist;
    return r;
}

} // namespace

namespace world_query
{

bool IsWallAt(const WorldMap& map, const EntityStore& store,
              int cx, int cy)
{
    return CellIsWall(map, store, cx, cy);
}

float CastRayWall(const WorldMap& map, const EntityStore& store,
                   float x, float y, float angle, float maxDist)
{
    return CastRayCore(map, store, x, y, angle, maxDist).t;
}

bool CastRayHit(const WorldMap& map, const EntityStore& store,
                 float x, float y, float angle, float maxDist,
                 float& outDist, int& outCx, int& outCy,
                 int& outSide, float& outWallX)
{
    const RayHit r = CastRayCore(map, store, x, y, angle, maxDist);
    if (!r.hit)
        return false;
    outDist = r.t;
    outCx = r.cx;
    outCy = r.cy;
    outSide = r.side;
    // Точка попадания на грани стены: дробная координата вдоль грани (та же
    // конвенция, что wallX в raycast.cpp), [0, 1).
    const float dirX = std::cosf(angle);
    const float dirY = std::sinf(angle);
    float wx = (r.side == 0) ? (y + r.t * dirY) : (x + r.t * dirX);
    wx -= std::floorf(wx);
    if (wx < 0.0f)
        wx += 1.0f;
    outWallX = wx;
    return true;
}

bool HasLineOfSight(const WorldMap& map, const EntityStore& store,
                     float x1, float y1, float x2, float y2)
{
    const float dx = x2 - x1;
    const float dy = y2 - y1;
    const float dist = std::sqrtf(dx * dx + dy * dy);
    if (dist <= 0.0f)
        return !CellIsWall(map, store, (int)std::floorf(x1),
                           (int)std::floorf(y1));
    const float angle = std::atan2f(dy, dx);
    // Стена строго внутри отрезка: расстояние до стены >= длине отрезка.
    // Небольшая погрешность: float-точность DDA.
    return CastRayWall(map, store, x1, y1, angle, dist) >= dist - 1e-4f;
}

} // namespace world_query
