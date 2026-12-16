// Headless-тест парсера уровней (.tslvl) и __levels__ (Phase 5c-4).
//
// Сборка через CMake: цель test_levels (src/tsrc.cpp).
// Запуск: ctest -C Release  (или напрямую test_levels.exe)
//
// Проверяем: ParseLevel (__map__ обязателен; легенды name:tile по атласам
// базового картриджа; inline-легенда сущностей; __spawn__ x/y/angle +
// warning на неизвестный ключ; fallback без __spawn__; floors/ceilings
// тех же размеров, что __map__; запрещённые секции — ошибка; неизвестные —
// warning), ParseLevelsSection через ParseCartridge (start, дубликаты,
// неизвестный start, кривая строка), LoadLevelFile (отсутствующий файл),
// __entities__ как декларации (exit/door), EntityStore::LoadCartridge для
// сущностей уровня (headless).

#include "tsrc.h"
#include "entities.h"

#include <cstdint>
#include <cstdio>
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

bool Contains(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

// Атласы базового картриджа для легенд name:tile.
std::vector<AtlasDecl> MakeAtlases()
{
    AtlasDecl walls;
    walls.name = "walls";
    walls.isAscii = false;
    walls.file = "atlas.png";
    walls.startId = 1;
    walls.tileCount = 8;
    AtlasDecl brick;
    brick.name = "brick";
    brick.isAscii = true;
    brick.file = "brick.png";
    brick.startId = 1;
    brick.tileCount = 4;
    return { walls, brick };
}

bool ParseLevelOk(const std::string& text, Level& out, const char* what)
{
    std::string error;
    const bool ok = ParseLevel(text, out, error, nullptr, MakeAtlases());
    if (!ok) {
        std::printf("      parse error: %s\n", error.c_str());
        Check(false, what);
    } else {
        Check(true, what);
    }
    return ok;
}

bool ParseLevelFails(const std::string& text, const char* needle,
                     const char* what)
{
    Level out;
    std::string error;
    const bool ok = ParseLevel(text, out, error, nullptr, MakeAtlases());
    if (ok) {
        std::printf("      unexpectedly parsed\n");
        Check(false, what);
        return false;
    }
    if (!Contains(error, needle)) {
        std::printf("      error was: %s\n", error.c_str());
        Check(false, what);
        return false;
    }
    Check(true, what);
    return true;
}

const Entity* FindEntity(const Level& l, const char* type)
{
    for (const Entity& e : l.entities)
        if (e.type == type)
            return &e;
    return nullptr;
}

const char* kLevelText =
    "__spawn__\n"
    "x: 2.5\n"
    "y: 1.5\n"
    "angle: 1.57\n"
    "\n"
    "__map__\n"
    "@=walls:1\n"
    "C=5\n"
    "G=guard\n"
    "@@@@@\n"
    "@.G.@\n"
    "@...@\n"
    "@.C.@\n"
    "@@@@@\n"
    "\n"
    "__entities__\n"
    "exit = billboard collide:off minimap:11\n"
    "door = wall collide:on minimap:4\n"
    "\n"
    "__floors__\n"
    "s = walls:1\n"
    "w = walls:5\n"
    "00000\n"
    "0ssw0\n"
    "0ssw0\n"
    "0ssw0\n"
    "00000\n"
    "\n"
    "__ceilings__\n"
    "FULL=walls:8\n";

} // namespace

int main()
{
    // --- 1. Валидный уровень: карта 5x5, spawn, сущности (inline G +
    // __entities__), floors/ceilings.
    {
        Level l;
        if (ParseLevelOk(kLevelText, l, "level: valid parses")) {
            Check(l.map.w == 5 && l.map.h == 5, "level: map 5x5");
            Check(l.map.cells[0] == 1, "level: @=walls:1 -> 1");
            Check(l.map.cells[17] == 5, "level: C=5 raw -> 5 (idx 17)");
            // __entities__ — декларации (сущности не создают): только inline
            // guard из легенды карты.
            Check(l.entities.size() == 1, "level: 1 entity (inline guard only)");
            const Entity* guard = FindEntity(l, "guard");
            Check(guard && guard->x == 2.5f && guard->y == 1.5f,
                  "level: inline guard at 2.5 1.5");
            // Декларации exit/door в l.decls.
            Check(l.decls.size() == 2, "level: 2 declarations (exit, door)");
            bool hasExitDecl = false;
            bool hasDoorDecl = false;
            for (const EntityDecl& d : l.decls) {
                if (d.type == "exit") {
                    hasExitDecl = d.kind == kEntityBillboard &&
                                  d.collide == false && d.minimapColor == 11;
                } else if (d.type == "door") {
                    hasDoorDecl = d.kind == kEntityWall &&
                                 d.collide == true && d.minimapColor == 4;
                }
            }
            Check(hasExitDecl, "level: exit decl billboard/off/11");
            Check(hasDoorDecl, "level: door decl wall/on/4");
            Check(l.hasSpawn && l.spawnX == 2.5f && l.spawnY == 1.5f &&
                  l.spawnAngle == 1.57f,
                  "level: spawn 2.5 1.5 angle 1.57");
            Check(l.hasFloors && l.floors.size() == 25 &&
                  l.floors[6] == 1 && l.floors[8] == 5,
                  "level: floors s/w -> 1/5");
            Check(l.hasCeilings && l.ceilings.size() == 25 &&
                  l.ceilings[0] == 8,
                  "level: ceilings FULL=walls:8 -> 8");
        }
    }

    // --- 2. __map__ обязателен.
    {
        ParseLevelFails("__spawn__\nx: 1\n", "__map__ is required",
                        "level: missing __map__ fails");
    }

    // --- 3. Floors-сетка другого размера, чем __map__ — ошибка.
    {
        const std::string text =
            "__map__\n"
            "@=walls:1\n"
            "@@@\n"
            "@.@\n"
            "@@@\n"
            "\n"
            "__floors__\n"
            "s = walls:1\n"
            "00\n"
            "00\n";
        Level l;
        std::string error;
        const bool ok = ParseLevel(text, l, error, nullptr, MakeAtlases());
        Check(!ok && Contains(error, "but __map__ is"),
              "level: floors grid size mismatch fails");
    }

    // --- 4. Неизвестная секция в уровне — warning, разбор succeeds.
    {
        Level l;
        if (ParseLevelOk("__map__\n@=walls:1\n@@@\n@.@\n@@@\n"
                         "\n__foo__\nwhatever\n",
                         l, "level: unknown section -> warning")) {
            Check(l.warnings.size() == 1 &&
                  Contains(l.warnings[0], "unknown section __foo__ skipped"),
                  "level: unknown section warning text");
        }
    }

    // --- 5. Запрещённые секции в уровне — ошибка с подсказкой.
    {
        ParseLevelFails("__code__\nvoid f() {}\n__map__\n@@@\n@.@\n@@@\n",
                        "__code__ is not allowed in a level file",
                        "level: __code__ in level fails");
        ParseLevelFails("__atlases__\nwalls = atlas.png\n"
                        "__map__\n@@@\n@.@\n@@@\n",
                        "__atlases__ is not allowed in a level file",
                        "level: __atlases__ in level fails");
        ParseLevelFails("__levels__\nstart = l1\nl1 = x.tslvl\n"
                        "__map__\n@@@\n@.@\n@@@\n",
                        "__levels__ is not allowed in a level file",
                        "level: __levels__ in level fails");
    }

    // --- 6. Легенда name:tile по атласам базового картриджа;
    // неизвестное имя — ошибка.
    {
        Level l;
        if (ParseLevelOk("__map__\n@=walls:1\nA=brick:2\n@@@\n@A@\n@@@\n",
                         l, "level: atlas legend resolves")) {
            // brick:2 -> startId 1 + (2-1) = 2.
            Check(l.map.cells[4] == 2, "level: brick:2 -> 2");
        }
        ParseLevelFails("__map__\n@=walls:1\nA=nothere:1\n@@@\n@A@\n@@@\n",
                        "nothere", "level: unknown atlas name fails");
    }

    // --- 7. __spawn__: неизвестный ключ — warning; без __spawn__ —
    // hasSpawn=false (хост поставит FindFreeCell).
    {
        Level l;
        if (ParseLevelOk("__spawn__\nx: 1.5\ny: 2.5\nspeed: 3\n"
                         "__map__\n@=walls:1\n@@@\n@.@\n@@@\n",
                         l, "level: spawn with unknown key parses")) {
            Check(l.hasSpawn && l.spawnX == 1.5f && l.spawnY == 2.5f,
                  "level: spawn x/y set");
            Check(l.warnings.size() == 1 &&
                  Contains(l.warnings[0], "unknown __spawn__ key"),
                  "level: unknown spawn key warning");
        }
        Level l2;
        if (ParseLevelOk("__map__\n@=walls:1\n@@@\n@.@\n@@@\n", l2,
                         "level: no __spawn__ parses")) {
            Check(!l2.hasSpawn && l2.spawnX == 1.5f && l2.spawnY == 1.5f &&
                  l2.spawnAngle == 0.0f,
                  "level: no spawn -> hasSpawn=false + defaults");
        }
    }

    // --- 8. __levels__ через ParseCartridge.
    {
        const std::string levelsOk =
            "__meta__\ntitle: T\napi: 1\n"
            "__code__\nvoid update(float dt) {}\n"
            "__levels__\n"
            "start = level1\n"
            "level1 = levels/level1.tslvl\n"
            "level2 = levels/level2.tslvl\n";
        Cartridge c;
        std::string error;
        Check(ParseCartridge(levelsOk, c, error), "levels: valid parses");
        if (ParseCartridge(levelsOk, c, error)) {
            Check(c.levels.size() == 2 && c.startLevel == "level1",
                  "levels: start=level1, 2 decls");
            Check(c.levels[0].name == "level1" &&
                  c.levels[0].file == "levels/level1.tslvl",
                  "levels: level1 decl");
            Check(c.levels[1].name == "level2" &&
                  c.levels[1].file == "levels/level2.tslvl",
                  "levels: level2 decl");
        }

        Cartridge c2;
        Check(!ParseCartridge(
                   "__meta__\ntitle: T\napi: 1\n"
                   "__code__\nvoid update(float dt) {}\n"
                   "__levels__\n"
                   "level1 = a.tslvl\n"
                   "level1 = b.tslvl\n",
                   c2, error) && Contains(error, "duplicate level name"),
              "levels: duplicate name fails");

        Check(!ParseCartridge(
                   "__meta__\ntitle: T\napi: 1\n"
                   "__code__\nvoid update(float dt) {}\n"
                   "__levels__\n"
                   "level1 = a.tslvl\n",
                   c2, error) &&
                  Contains(error, "'start' is required"),
              "levels: missing start fails");

        Check(!ParseCartridge(
                   "__meta__\ntitle: T\napi: 1\n"
                   "__code__\nvoid update(float dt) {}\n"
                   "__levels__\n"
                   "start = nothere\n"
                   "level1 = a.tslvl\n",
                   c2, error) &&
                  Contains(error, "does not reference a declared level"),
              "levels: start -> unknown name fails");

        Check(!ParseCartridge(
                   "__meta__\ntitle: T\napi: 1\n"
                   "__code__\nvoid update(float dt) {}\n"
                   "__levels__\n"
                   "level1 a.tslvl\n",
                   c2, error) &&
                  Contains(error, "expected 'name = file.tslvl'"),
              "levels: bad line fails");
    }

    // --- 9. LoadLevelFile: отсутствующий файл.
    {
        Level l;
        std::string error;
        Check(!LoadLevelFile("definitely_missing_level.tslvl", l, error,
                            MakeAtlases()) &&
                  Contains(error, "cannot read"),
              "LoadLevelFile: missing file fails");
    }

    // --- 10. EntityStore::LoadCartridge для сущностей уровня (headless):
    // id 1..N, health = 0 (пресетов нет; HP задаётся в логике).
    {
        Level l;
        if (ParseLevelOk(kLevelText, l, "entities: level parses for store")) {
            EntityStore store;
            store.LoadCartridge(l.entities);
            Check(store.Count() == 1, "entities: store loads 1 (inline guard)");
            if (store.Count() == 1) {
                const Entity* e0 = store.At(0);
                Check(e0 && e0->id == 1, "entities: id 1");
                Check(e0 && e0->type == "guard" && e0->health == 0,
                      "entities: guard loaded with health 0 (no preset)");
            }
        }
    }

    std::printf("\n%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL",
                g_failures);
    return g_failures == 0 ? 0 : 1;
}
