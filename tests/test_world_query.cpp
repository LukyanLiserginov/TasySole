// Headless-тест запросов мира (world_query.{h,cpp}, Phase 5c-3).
//
// Сборка через CMake: цель test_world_query (без SDL/AngelScript).
// Запуск: ctest -C Release  (или напрямую test_world_query.exe)
//
// Проверяем: CastRayWall (пустая комната, maxDist, внутренняя стена,
// закрытая/открытая дверь, solid не стена), CastRayHit (клетка, сторона
// грани, wallX; maxDist; false-кейсы), IsWallAt (стена/пол/дверь/
// выход за карту), HasLineOfSight (стена, дверь, solid, совпадающие точки).

#include "world_query.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool ok, const char* what)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failures;
}

bool Near(float a, float b, float eps = 1e-4f)
{
    const float d = a - b;
    return d < eps && d > -eps;
}

// Карта 8x8: периметр — стены (ID 1), внутри одна стена в (4,2).
WorldMap MakeMap()
{
    WorldMap m;
    m.w = 8;
    m.h = 8;
    m.cells = {
        1, 1, 1, 1, 1, 1, 1, 1,
        1, 0, 0, 0, 0, 0, 0, 1,
        1, 0, 0, 0, 1, 0, 0, 1,
        1, 0, 0, 0, 0, 0, 0, 1,
        1, 0, 0, 0, 0, 0, 0, 1,
        1, 0, 0, 0, 0, 0, 0, 1,
        1, 0, 0, 0, 0, 0, 0, 1,
        1, 1, 1, 1, 1, 1, 1, 1,
    };
    return m;
}

EntityStore MakeDoorStore(float state)
{
    Entity d;
    d.type = "door";
    d.kind = kEntityWall; // declarative preset: wall
    d.x = 5.5f;
    d.y = 1.5f;
    // state задаётся явно (поле Entity; в новом модели нет магии params[0]).
    d.state = state < 0.0f ? 0.0f : (state > 1.0f ? 1.0f : state);
    std::vector<Entity> list;
    list.push_back(d);
    EntityStore store;
    store.LoadCartridge(list);
    return store;
}

EntityStore MakeSolidStore()
{
    Entity s;
    s.type = "barrel";
    s.x = 3.5f;
    s.y = 1.5f;
    std::vector<Entity> list;
    list.push_back(s);
    EntityStore store;
    store.LoadCartridge(list);
    store.SetBlocking(1, true);
    return store;
}

} // namespace

int main()
{
    const WorldMap map = MakeMap();
    EntityStore empty;

    // --- 1. CastRayWall: пустая комната, луч восток от (1.5, 1.5).
    //     Стена — граница карты x=7: расстояние 7 - 1.5 = 5.5.
    {
        Check(Near(world_query::CastRayWall(map, empty, 1.5f, 1.5f, 0.0f,
                                     100.0f),
                       5.5f),
              "ray: east hits map border at 5.5");
        // maxDist меньше расстояния до стены -> maxDist.
        Check(Near(world_query::CastRayWall(map, empty, 1.5f, 1.5f, 0.0f,
                                     1.0f),
                       1.0f),
              "ray: maxDist shorter than wall -> maxDist");
        // maxDist <= 0 -> 0.
        Check(world_query::CastRayWall(map, empty, 1.5f, 1.5f, 0.0f, 0.0f) == 0.0f,
              "ray: maxDist 0 -> 0");
    }

    // --- 2. Внутренняя стена (4,2): луч из (1.5, 2.5) восток бьёт её
    //     на t = 4 - 1.5 = 2.5. Луч из (1.5, 3.5) проходит мимо.
    {
        Check(Near(world_query::CastRayWall(map, empty, 1.5f, 2.5f, 0.0f,
                                     100.0f),
                       2.5f),
              "ray: hits inner wall at 2.5");
        Check(Near(world_query::CastRayWall(map, empty, 1.5f, 3.5f, 0.0f,
                                     100.0f),
                       5.5f),
              "ray: passes beside inner wall, border at 5.5");
    }

    // --- 3. Закрытая дверь — стена; открытая — проход.
    {
        EntityStore closed = MakeDoorStore(0.0f);
        Check(Near(world_query::CastRayWall(map, closed, 1.5f, 1.5f, 0.0f,
                                     100.0f),
                       3.5f),
              "ray: closed door blocks at 3.5");
        EntityStore open = MakeDoorStore(1.0f);
        Check(Near(world_query::CastRayWall(map, open, 1.5f, 1.5f, 0.0f,
                                     100.0f),
                       5.5f),
              "ray: open door does not block, border at 5.5");
    }

    // --- 4. Solid-сущность НЕ стена для рейкаста.
    {
        EntityStore solid = MakeSolidStore();
        Check(Near(world_query::CastRayWall(map, solid, 1.5f, 1.5f, 0.0f,
                                     100.0f),
                       5.5f),
              "ray: solid entity is not a wall");
    }

    // --- 5. CastRayHit: точка попадания (клетка, сторона грани, wallX).
    {
        float dist = 0.0f;
        int cx = 0, cy = 0, side = 0;
        float wallX = 0.0f;
        const float kPi = 3.14159265358979323846f;

        // Восток от (1.5, 1.5): граница карты x=7, грань перпендикулярна X.
        Check(world_query::CastRayHit(map, empty, 1.5f, 1.5f, 0.0f, 100.0f,
                                      dist, cx, cy, side, wallX) &&
                     Near(dist, 5.5f) && cx == 7 && cy == 1 && side == 0 &&
                     Near(wallX, 0.5f),
               "hit: east border cell (7,1), side 0, wallX 0.5");

        // Запад от (6.5, 1.5): правый край стены-клетки (0,1) при x=1.0.
        Check(world_query::CastRayHit(map, empty, 6.5f, 1.5f, kPi, 100.0f,
                                      dist, cx, cy, side, wallX) &&
                     Near(dist, 5.5f) && cx == 0 && cy == 1 && side == 0 &&
                     Near(wallX, 0.5f),
               "hit: west border cell (0,1), side 0, wallX 0.5");

        // Север от (1.5, 1.5): граница y=7, грань перпендикулярна Y.
        Check(world_query::CastRayHit(map, empty, 1.5f, 1.5f, kPi / 2.0f,
                                      100.0f, dist, cx, cy, side, wallX) &&
                     Near(dist, 5.5f) && cx == 1 && cy == 7 && side == 1 &&
                     Near(wallX, 0.5f),
               "hit: north border cell (1,7), side 1, wallX 0.5");

        // Внутренняя стена (4,2) восток из (1.5, 2.5).
        Check(world_query::CastRayHit(map, empty, 1.5f, 2.5f, 0.0f, 100.0f,
                                      dist, cx, cy, side, wallX) &&
                     Near(dist, 2.5f) && cx == 4 && cy == 2 && side == 0 &&
                     Near(wallX, 0.5f),
               "hit: inner wall cell (4,2), side 0, wallX 0.5");

        // Диагональ atan2(1,2) из (1.5, 1.5): бьёт внутреннюю стену (4,2).
        const float diag = std::atan2f(1.0f, 2.0f);
        Check(world_query::CastRayHit(map, empty, 1.5f, 1.5f, diag, 100.0f,
                                      dist, cx, cy, side, wallX) &&
                     Near(dist, 2.7950850f) && cx == 4 && cy == 2 &&
                     side == 0 && Near(wallX, 0.75f),
               "hit: diagonal hits inner wall (4,2), side 0, wallX 0.75");

        // Закрытая дверь (5,1) бьётся; открытая — проход, граница дальше.
        EntityStore closed = MakeDoorStore(0.0f);
        Check(world_query::CastRayHit(map, closed, 1.5f, 1.5f, 0.0f, 100.0f,
                                      dist, cx, cy, side, wallX) &&
                     Near(dist, 3.5f) && cx == 5 && cy == 1 && side == 0 &&
                     Near(wallX, 0.5f),
               "hit: closed door cell (5,1)");
        EntityStore open = MakeDoorStore(1.0f);
        Check(world_query::CastRayHit(map, open, 1.5f, 1.5f, 0.0f, 100.0f,
                                      dist, cx, cy, side, wallX) &&
                     Near(dist, 5.5f) && cx == 7 && cy == 1,
               "hit: open door passes, border cell (7,1)");

        // Стены нет в пределах maxDist / maxDist <= 0 -> false.
        Check(!world_query::CastRayHit(map, empty, 1.5f, 1.5f, 0.0f, 1.0f,
                                       dist, cx, cy, side, wallX),
               "hit: maxDist shorter than wall -> false");
        Check(!world_query::CastRayHit(map, empty, 1.5f, 1.5f, 0.0f, 0.0f,
                                       dist, cx, cy, side, wallX),
               "hit: maxDist 0 -> false");
    }

    // --- 5. IsWallAt: стена/пол/дверь/выход за карту/solid.
    {
        Check(world_query::IsWallAt(map, empty, 0, 0),
              "wall: border cell is wall");
        Check(!world_query::IsWallAt(map, empty, 1, 1),
              "wall: floor cell is not wall");
        Check(world_query::IsWallAt(map, empty, 4, 2),
              "wall: inner wall cell is wall");
        Check(world_query::IsWallAt(map, empty, 8, 1),
              "wall: out of map (right) is wall");
        Check(world_query::IsWallAt(map, empty, -1, 1),
              "wall: out of map (left) is wall");
        EntityStore closed = MakeDoorStore(0.0f);
        Check(world_query::IsWallAt(map, closed, 5, 1),
              "wall: closed door cell is wall");
        EntityStore open = MakeDoorStore(1.0f);
        Check(!world_query::IsWallAt(map, open, 5, 1),
              "wall: open door cell is not wall");
        EntityStore solid = MakeSolidStore();
        Check(!world_query::IsWallAt(map, solid, 3, 1),
              "wall: solid entity cell is not wall");
    }

    // --- 6. HasLineOfSight.
    {
        // Чистый отрезок -> true.
        Check(world_query::HasLineOfSight(map, empty, 1.5f, 1.5f, 6.5f, 1.5f),
              "los: clear segment visible");
        // Стена между точками -> false.
        Check(!world_query::HasLineOfSight(map, empty, 1.5f, 2.5f, 6.5f, 2.5f),
              "los: inner wall blocks");
        // Закрытая дверь -> false; открытая -> true.
        EntityStore closed = MakeDoorStore(0.0f);
        Check(!world_query::HasLineOfSight(map, closed, 1.5f, 1.5f, 6.5f, 1.5f),
              "los: closed door blocks");
        EntityStore open = MakeDoorStore(1.0f);
        Check(world_query::HasLineOfSight(map, open, 1.5f, 1.5f, 6.5f, 1.5f),
              "los: open door does not block");
        // Solid-сущность на отрезке -> не перекрывает.
        EntityStore solid = MakeSolidStore();
        Check(world_query::HasLineOfSight(map, solid, 1.5f, 1.5f, 6.5f, 1.5f),
              "los: solid entity does not block");
        // Совпадающие точки: пол -> true, стена -> false.
        Check(world_query::HasLineOfSight(map, empty, 1.5f, 1.5f, 1.5f, 1.5f),
              "los: same point on floor visible");
        Check(!world_query::HasLineOfSight(map, empty, 0.5f, 0.5f, 0.5f, 0.5f),
              "los: same point inside wall not visible");
    }

    std::printf("\n%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL",
                g_failures);
    return g_failures == 0 ? 0 : 1;
}
