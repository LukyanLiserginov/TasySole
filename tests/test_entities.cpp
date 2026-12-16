// Headless-тест хранилища сущностей (entities.h, TDD §8.4).
//
// Сборка через CMake: цель test_entities (header-only, без SDL/AngelScript).
// Запуск: ctest -C Release  (или напрямую test_entities.exe)
//
// Declarative presets (первый проход):
//   - __entities__ = декларации вида (kind/collide/minimap), НЕ инстансы;
//   - EntityStore: kind (billboard/wall), solid (collide), minimapColor;
//   - health задаётся логикой (Spawn/LoadCartridge -> 0, без пресетов);
//   - IsValidEntityTypeName (синтаксис имени);
//   - ResolveDecl (найдена -> значения, иначе billboard/off/white(12));
//   - Spawn (тип/лимит, health=0, kind/solid/minimap из decl),
//     LoadCartridge (id 1..N, health как есть),
//     SetPos/GetPos, SetHealth/GetHealth, Remove, монотонность id,
//     перечисление At/Get/EntityExists, TryMove (wall-kind блокирует),
//     Nearest, CellPassable (wall-kind через WallBlocksCell, billboard — solid).

#include "entities.h"
#include "map.h"
#include "tsrc.h"

#include <cstdio>
#include <string>

namespace {

int g_failures = 0;

void Check(bool ok, const char* what)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failures;
}

// Декларация door = wall (для тестов, где дверь ведёт как стена).
EntityDecl MakeDoorDecl()
{
    EntityDecl d;
    d.type = "door";
    d.kind = kEntityWall;
    d.collide = true;
    d.minimapColor = 4;
    return d;
}

} // namespace

int main()
{
    // --- 1. IsValidEntityTypeName: синтаксис имени —
    //     1..32 символа, [A-Za-z][A-Za-z0-9_]*.
    {
        Check(IsValidEntityTypeName("guard"),  "type guard is valid");
        Check(IsValidEntityTypeName("dog"),    "type dog is valid");
        Check(IsValidEntityTypeName("barrel"), "type barrel is valid");
        Check(IsValidEntityTypeName("health"), "type health is valid");
        Check(IsValidEntityTypeName("ammo"),   "type ammo is valid");
        Check(IsValidEntityTypeName("door"),   "type door is valid");
        Check(IsValidEntityTypeName("key"),    "type key is valid");
        Check(IsValidEntityTypeName("exit"),   "type exit is valid");
        Check(IsValidEntityTypeName("dragon"), "custom type dragon is valid");
        Check(IsValidEntityTypeName("boss_A1"), "custom type with _ and digits");
        Check(!IsValidEntityTypeName("1abc"),  "digit first is invalid");
        Check(!IsValidEntityTypeName("a b"),   "space is invalid");
        Check(!IsValidEntityTypeName(""),      "empty type is invalid");
        std::string longName(33, 'a');
        Check(!IsValidEntityTypeName(longName), "33 chars is too long");
        std::string maxName(32, 'a');
        Check(IsValidEntityTypeName(maxName), "32 chars is ok");
    }

    // --- 2. ResolveDecl: найдена -> значения; не найдена -> billboard/off/white.
    {
        EntityDecl guard;
        guard.type = "guard";
        guard.kind = kEntityBillboard;
        guard.collide = false;
        guard.minimapColor = 2;
        const std::vector<EntityDecl> decls = { guard, MakeDoorDecl() };

        // ResolveDecl возвращает EntityDecl: найдена — её значения; нет —
        // дефолт (billboard, collide:off, белый 12).
        const EntityDecl r1 = EntityStore::ResolveDecl(decls, "guard");
        Check(r1.kind == kEntityBillboard && !r1.collide &&
              r1.minimapColor == 2,
              "decl: guard found -> billboard/off/2");
        const EntityDecl r2 = EntityStore::ResolveDecl(decls, "door");
        Check(r2.kind == kEntityWall && r2.collide &&
              r2.minimapColor == 4,
              "decl: door found -> wall/on/4");
        const EntityDecl r3 = EntityStore::ResolveDecl(decls, "dragon");
        Check(r3.kind == kEntityBillboard && !r3.collide &&
              r3.minimapColor == 12,
              "decl: unknown -> billboard/off/white(12)");
    }

    // --- 3. Spawn: id > 0, недопустимое имя -> 0, лимит -> 0.
    //     Custom-тип принимается, health = 0 (логика задаёт HP).
    {
        EntityStore store;
        const int id1 = store.Spawn("guard", 1.5f, 2.5f);
        const int id2 = store.Spawn("dog", 3.5f, 4.5f);
        Check(id1 == 1 && id2 == 2, "spawn: ids 1 and 2");
        Check(store.Count() == 2, "spawn: count 2");
        const int id3 = store.Spawn("dragon", 1.0f, 1.0f);
        Check(id3 == 3, "spawn: custom type accepted");
        Check(store.GetHealth(id3) == 0, "spawn: health is 0 (logic sets HP)");
        Check(store.Spawn("1abc", 1.0f, 1.0f) == 0,
              "spawn: invalid name returns 0");
        Check(store.Spawn("", 1.0f, 1.0f) == 0,
              "spawn: empty name returns 0");
        Check(store.Count() == 3, "spawn: failed spawn not stored");

        EntityStore full;
        for (int i = 0; i < EntityStore::kMaxEntities; ++i)
            full.Spawn("barrel", 0.0f, 0.0f);
        Check(full.Count() == static_cast<size_t>(EntityStore::kMaxEntities),
              "spawn: limit reached");
        Check(full.Spawn("barrel", 0.0f, 0.0f) == 0,
              "spawn: over limit returns 0");
    }

    // --- 4. Spawn с декларациями: kind/solid/minimap из decl.
    {
        EntityDecl barrel;
        barrel.type = "barrel";
        barrel.kind = kEntityBillboard;
        barrel.collide = true;
        barrel.minimapColor = 14;
        EntityStore store;
        store.SetDecls({ MakeDoorDecl(), barrel });

        const int d = store.Spawn("door", 1.5f, 1.5f);
        Check(store.Get(d) && store.Get(d)->kind == kEntityWall &&
              store.Get(d)->solid && store.Get(d)->minimapColor == 4,
              "spawn-decl: door wall/solid/minimap 4");
        const int b = store.Spawn("barrel", 2.5f, 2.5f);
        Check(store.Get(b) && store.Get(b)->kind == kEntityBillboard &&
              store.Get(b)->solid && store.Get(b)->minimapColor == 14,
              "spawn-decl: billboard solid/minimap 14");
        const int g = store.Spawn("guard", 3.5f, 3.5f); // без decl -> default
        Check(store.Get(g) && store.Get(g)->kind == kEntityBillboard &&
              !store.Get(g)->solid && store.Get(g)->minimapColor == 12,
              "spawn-decl: undeclared -> billboard/off/white");
    }

    // --- 5. LoadCartridge: id 1..N, health копируется как есть (без
    //     пересчёта по пресету), params сохраняются.
    {
        std::vector<Entity> list;
        Entity g;
        g.type = "guard";
        g.x = 1.5f;
        g.y = 1.5f;
        g.health = 50;          // как есть: без пересчёта
        g.params.push_back(2.0f);
        list.push_back(g);
        Entity h;
        h.type = "health";
        h.x = 2.5f;
        h.y = 3.5f;
        list.push_back(h);

        EntityStore store;
        store.LoadCartridge(list);
        Check(store.Count() == 2, "load: count 2");
        if (store.Count() == 2) {
            const std::vector<Entity>& all = store.All();
            Check(all[0].id == 1 && all[1].id == 2, "load: ids 1..N");
            Check(all[0].type == "guard" && all[0].health == 50 &&
                  all[0].params.size() == 1 && all[0].params[0] == 2.0f,
                  "load: guard health copied as-is (50), params kept");
            Check(all[1].type == "health" && all[1].x == 2.5f &&
                  all[1].health == 0,
                  "load: health type health is 0 (as-is)");
        }
        // Спавн после загрузки продолжает счётчик (без переиспользования id).
        const int id3 = store.Spawn("dog", 0.0f, 0.0f);
        Check(id3 == 3, "load: spawn after load gets next id");
    }

    // --- 6. SetPos/GetPos: round-trip и отсутствующий id.
    {
        EntityStore store;
        const int id = store.Spawn("guard", 1.0f, 1.0f);
        Check(store.SetPos(id, 2.5f, 3.5f), "setpos: existing id ok");
        float x = -1.0f;
        float y = -1.0f;
        Check(store.GetPos(id, x, y) && x == 2.5f && y == 3.5f,
              "getpos: round-trip");
        Check(!store.GetPos(999, x, y), "getpos: missing id fails");
        Check(!store.SetPos(999, 0.0f, 0.0f), "setpos: missing id fails");
    }

    // --- 7. Health: set/get, -1 для отсутствующей сущности.
    {
        EntityStore store;
        const int id = store.Spawn("guard", 1.0f, 1.0f);
        Check(store.GetHealth(id) == 0, "health: default 0 (logic sets HP)");
        Check(store.SetHealth(id, 77), "health: set ok");
        Check(store.GetHealth(id) == 77, "health: get after set");
        Check(store.GetHealth(42) == -1, "health: missing id -> -1");
    }

    // --- 8. Remove: удаляет, повторный remove -> false.
    {
        EntityStore store;
        const int id = store.Spawn("barrel", 1.0f, 1.0f);
        Check(store.Remove(id), "remove: existing id ok");
        Check(store.Count() == 0, "remove: store empty");
        Check(!store.Remove(id), "remove: second remove fails");
    }

    // --- 9. Двери: state/locked + CellPassable (door = wall-kind).
    {
        EntityStore store;
        store.SetDecls({ MakeDoorDecl() });
        const int id = store.Spawn("door", 1.5f, 1.5f);
        Check(store.GetDoorState(id) == 0.0f, "door: default closed");
        Check(!store.GetDoorLocked(id), "door: default unlocked");
        Check(store.SetDoorState(id, 2.0f), "door: set state ok");
        Check(store.GetDoorState(id) == 1.0f, "door: state clamped to 1");
        Check(store.SetDoorState(id, -1.0f), "door: set state negative ok");
        Check(store.GetDoorState(id) == 0.0f, "door: state clamped to 0");
        Check(store.SetDoorLocked(id, true), "door: lock set ok");
        Check(store.GetDoorLocked(id), "door: locked after set");
        Check(store.GetDoorState(999) == -1.0f, "door: missing id -> -1");
        Check(!store.GetDoorLocked(999), "door: missing id unlocked");

        // CellPassable: стена (map) и закрытая дверь (wall-kind) блокируют,
        // открытая дверь — проходима, вне карты — нет.
        WorldMap map;
        map.w = 4;
        map.h = 4;
        map.cells.assign(16, 0);
        map.Set(2, 1, 7); // стена в (2,1)
        Check(store.CellPassable(map, 0, 0), "passable: empty cell ok");
        Check(!store.CellPassable(map, 2, 1), "passable: wall cell blocked");
        Check(!store.CellPassable(map, 5, 0), "passable: out of bounds blocked");
        Check(!store.CellPassable(map, 1, 1),
              "passable: closed door (wall-kind) blocks cell");
        store.SetDoorState(id, 1.0f);
        Check(store.CellPassable(map, 1, 1), "passable: open door passes");
    }

    // --- 10. GetParam/SetParam: опциональные числовые параметры.
    {
        EntityStore store;
        const int id = store.Spawn("guard", 1.0f, 1.0f);
        Check(store.GetParam(id, 0) == 0.0f, "param: missing param reads 0");
        Check(store.GetParam(id, 5) == 0.0f, "param: far missing param reads 0");
        Check(store.GetParam(999, 0) == 0.0f,
              "param: missing id reads 0");
        Check(store.SetParam(id, 0, 42.0f), "param: set index 0 ok");
        Check(store.GetParam(id, 0) == 42.0f, "param: get after set");
        Check(store.SetParam(id, 2, -3.5f),
              "param: set beyond size grows vector");
        Check(store.GetParam(id, 1) == 0.0f, "param: gap stays 0");
        Check(store.GetParam(id, 2) == -3.5f, "param: get grown index");
        Check(!store.SetParam(999, 0, 1.0f), "param: missing id fails");
        Check(!store.SetParam(id, -1, 1.0f), "param: negative index fails");
    }

    // --- 11. solid (collide): SetBlocking/IsBlocking + CellPassable.
    {
        EntityStore store;
        const int barrel = store.Spawn("barrel", 1.5f, 1.5f);
        Check(!store.IsBlocking(barrel), "solid: billboard not solid by default");

        WorldMap map;
        map.w = 4;
        map.h = 4;
        map.cells.assign(16, 0);
        Check(store.CellPassable(map, 1, 1), "solid: cell with billboard passable");
        Check(store.SetBlocking(barrel, true), "solid: set blocking ok");
        Check(store.IsBlocking(barrel), "solid: is blocking after set");
        Check(!store.CellPassable(map, 1, 1), "solid: solid entity blocks cell");
        Check(store.SetBlocking(barrel, false), "solid: unblock ok");
        Check(!store.IsBlocking(barrel), "solid: unblocked again");
        Check(store.CellPassable(map, 1, 1), "solid: cell passable after unblock");
        Check(!store.SetBlocking(999, true), "solid: missing id fails");
        Check(!store.IsBlocking(999), "solid: missing id not blocking");

        // Дверь (wall-kind) пользуется своей логикой state < 0.5: её solid
        // игнорируется в CellPassable (WallBlocksCell).
        store.SetDecls({ MakeDoorDecl() });
        const int d = store.Spawn("door", 2.5f, 2.5f);
        Check(!store.CellPassable(map, 2, 2), "solid: closed door still blocks");
        store.SetDoorState(d, 1.0f);
        Check(store.CellPassable(map, 2, 2),
              "solid: open door passes despite solid");
    }

    // --- 12. spriteId: SetSprite/GetSprite (0 = по типу из __sprites__).
    {
        EntityStore store;
        const int id = store.Spawn("guard", 1.0f, 1.0f);
        Check(store.GetSprite(id) == 0, "sprite: default 0 (by type)");
        Check(store.SetSprite(id, 7), "sprite: set ok");
        Check(store.GetSprite(id) == 7, "sprite: get after set");
        Check(store.SetSprite(id, 0), "sprite: reset to by-type ok");
        Check(store.GetSprite(id) == 0, "sprite: back to 0");
        Check(!store.SetSprite(999, 1), "sprite: missing id fails");
        Check(store.GetSprite(999) == 0, "sprite: missing id -> 0");
    }

    // --- 12b. flip: SetSpriteFlip/GetSpriteFlip (зеркало спрайта).
    {
        EntityStore store;
        const int id = store.Spawn("guard", 1.0f, 1.0f);
        Check(!store.GetSpriteFlip(id), "flip: default false");
        Check(store.SetSpriteFlip(id, true), "flip: set ok");
        Check(store.GetSpriteFlip(id), "flip: get after set");
        Check(store.SetSpriteFlip(id, false), "flip: reset ok");
        Check(!store.GetSpriteFlip(id), "flip: back to false");
        Check(!store.SetSpriteFlip(999, true), "flip: missing id fails");
        Check(!store.GetSpriteFlip(999), "flip: missing id -> false");
    }

    // --- 13. operator== учитывает kind, minimapColor, solid, spriteId, flip.
    {
        Entity a;
        a.id = 1;
        a.type = "guard";
        Entity b = a;
        Check(a == b, "eq: identical entities equal");
        b.kind = kEntityWall;
        Check(a != b, "eq: kind difference detected");
        b.kind = kEntityBillboard;
        b.minimapColor = 3;
        Check(a != b, "eq: minimapColor difference detected");
        b.minimapColor = 12;
        b.solid = true;
        Check(a != b, "eq: solid difference detected");
        b.solid = false;
        b.spriteId = 5;
        Check(a != b, "eq: spriteId difference detected");
        b.spriteId = 0;
        b.flip = true;
        Check(a != b, "eq: flip difference detected");
        b.flip = false;
        Check(a == b, "eq: restored equality");
    }

    // --- 14. Phase 5c-3: перечисление (At/Get/EntityExists), TryMove
    //     (по осям, скольжение, дверь-стена не двигается, своя клетка не
    //     блокирует) и Nearest (maxDist, равенство -> меньший id).
    {
        EntityStore store;
        store.SetDecls({ MakeDoorDecl() });
        const int g1 = store.Spawn("guard", 1.5f, 1.5f);
        const int g2 = store.Spawn("guard", 3.5f, 1.5f);
        const int d1 = store.Spawn("door", 2.5f, 1.5f);

        Check(store.At(0) && store.At(0)->id == g1 &&
              store.At(1) && store.At(1)->id == g2 &&
              store.At(2) && store.At(2)->id == d1,
              "enum: At(index) in storage order");
        Check(store.At(-1) == nullptr && store.At(3) == nullptr,
              "enum: At out of range -> nullptr");
        Check(store.Get(g1) && store.Get(g1)->type == "guard",
              "enum: Get(id) found");
        Check(store.Get(999) == nullptr, "enum: Get missing -> nullptr");
        Check(store.EntityExists(g2) && !store.EntityExists(999),
              "enum: EntityExists true/false");

        WorldMap map;
        map.w = 8;
        map.h = 8;
        map.cells.assign(64, 0);
        map.Set(3, 1, 1); // стена в (3,1)

        // Дверь открыта: закрытая (state < 0.5, wall-kind) блокировала бы
        // клетку (2,1) и мешала свободному сдвигу g1.
        store.SetDoorState(d1, 1.0f);

        // Свободный сдвиг.
        Check(store.TryMove(map, g1, 1.0f, 0.0f), "trymove: free move ok");
        float px = 0.0f, py = 0.0f;
        store.GetPos(g1, px, py);
        Check(px == 2.5f && py == 1.5f, "trymove: position updated");

        // Заблокировано стеной: цель (3.5, 1.5) пересекает стену (3,1).
        Check(!store.TryMove(map, g1, 1.0f, 0.0f),
              "trymove: blocked by wall -> false");
        store.GetPos(g1, px, py);
        Check(px == 2.5f && py == 1.5f, "trymove: no movement when blocked");

        // Скольжение: X заблокирован, Y свободен -> сдвиг по Y.
        Check(store.TryMove(map, g1, 1.0f, 1.0f),
              "trymove: slide along wall (Y only)");
        store.GetPos(g1, px, py);
        Check(px == 2.5f && py == 2.5f, "trymove: slid to (2.5, 2.5)");

        // Дверь (wall-kind) никогда не двигается; отсутствующий id и
        // (0,0) -> false.
        Check(!store.TryMove(map, d1, 1.0f, 0.0f),
              "trymove: door (wall-kind) never moves");
        Check(!store.TryMove(map, 999, 1.0f, 1.0f),
              "trymove: missing id -> false");
        Check(!store.TryMove(map, g1, 0.0f, 0.0f),
              "trymove: zero delta -> false");

        // Своя твёрдая клетка не блокирует (CellPassableExcept).
        store.SetBlocking(g1, true);
        Check(store.TryMove(map, g1, 0.1f, 0.0f),
              "trymove: own solid cell does not block");
        store.SetBlocking(g1, false);
        // Возврат на позицию после скольжения (проверка выше сдвинула
        // g1 на +0.1 по X).
        store.SetPos(g1, 2.5f, 2.5f);

        // Nearest: ближайшая в пределах maxDist; равенство -> меньший id.
        Check(store.Nearest("guard", 1.5f, 1.5f, 10.0f) == g1,
              "nearest: closest guard");
        Check(store.Nearest("guard", 2.0f, 1.5f, 10.0f) == g1,
              "nearest: g1 closer than g2");
        Check(store.Nearest("guard", 2.5f, 1.5f, 10.0f) == g1,
              "nearest: tie -> smaller id");
        Check(store.Nearest("guard", 5.0f, 1.5f, 1.0f) == 0,
              "nearest: outside maxDist -> 0");
        Check(store.Nearest("guard", 5.0f, 1.5f, 1.5f) == g2,
              "nearest: at maxDist boundary");
        Check(store.Nearest("door", 2.5f, 1.5f, 0.0f) == d1,
              "nearest: door by type");

        // NearestIds: все подходящие в пределах maxDist, по возрастанию
        // расстояния; равные — по меньшему id; граница включена.
        // Позиции: g1 (1.5,1.5), g2 (3.5,1.5), d1 (2.5,1.5).
        std::vector<int> ids = store.NearestIds("guard", 2.5f, 1.5f, 10.0f);
        Check(ids.size() == 2 && ids[0] == g1 && ids[1] == g2,
              "nearestids: both guards, sorted by distance");
        ids = store.NearestIds("guard", 2.5f, 1.5f, 1.0f);
        Check(ids.size() == 2 && ids[0] == g1 && ids[1] == g2,
              "nearestids: tie at maxDist boundary -> both, smaller id first");
        ids = store.NearestIds("guard", 2.5f, 1.5f, 0.9f);
        Check(ids.empty(), "nearestids: outside maxDist -> empty");
        ids = store.NearestIds("door", 2.5f, 1.5f, 0.0f);
        Check(ids.size() == 1 && ids[0] == d1, "nearestids: door by type");
        ids = store.NearestIds("guard", 1.5f, 1.5f, 10.0f);
        Check(ids.size() == 2 && ids[0] == g1 && ids[1] == g2,
              "nearestids: nearest first");
    }

    // --- 15. Phase 5c-4: сущности уровня — ParseLevel (declarative decls):
    //     inline-легенда создаёт инстансы, __entities__ — декларации;
    //     kind/solid/minimap запекаются в инстансы при разборе.
    {
        AtlasDecl walls;
        walls.name = "walls";
        walls.isAscii = false;
        walls.file = "atlas.png";
        walls.startId = 1;
        walls.tileCount = 8;
        const std::vector<AtlasDecl> atlases = { walls };

        const std::string text =
            "__map__\n"
            "@=walls:1\n"
            "G=guard\n"
            "E=exit\n"
            "@@@@\n"
            "@G.@\n"
            "@E.@\n"
            "@@@@\n"
            "\n"
            "__entities__\n"
            "guard = billboard collide:off minimap:2\n"
            "exit = billboard collide:off minimap:11\n"
            "door = wall collide:on minimap:4\n";
        Level l;
        std::string error;
        Check(ParseLevel(text, l, error, nullptr, atlases),
              "level-decls: level parses");
        if (l.map.w == 4 && l.map.h == 4) {
            Check(l.entities.size() == 2,
                  "level-decls: 2 inline entities (G, E)");
            Check(l.decls.size() == 3,
                  "level-decls: 3 declarations");

            EntityStore store;
            store.LoadCartridge(l.entities);
            Check(store.Count() == 2, "level-decls: store loads 2");
            if (store.Count() == 2) {
                const Entity* e0 = store.At(0);
                const Entity* e1 = store.At(1);
                Check(e0 && e0->type == "guard" && e0->x == 1.5f &&
                          e0->y == 1.5f && e0->kind == kEntityBillboard &&
                          !e0->solid && e0->minimapColor == 2 &&
                          e0->health == 0,
                      "level-decls: guard billboard/off/2, health 0");
                Check(e1 && e1->type == "exit" && e1->x == 1.5f &&
                          e1->y == 2.5f && e1->kind == kEntityBillboard &&
                          !e1->solid && e1->minimapColor == 11,
                      "level-decls: exit billboard/off/11");
            }

            // Открытая дверь не блокирует клетку; стена — блокирует.
            WorldMap m = l.map;
            EntityStore dstore;
            dstore.SetDecls(l.decls);
            const int doorId = dstore.Spawn("door", 1.5f, 1.5f);
            Check(!dstore.CellPassable(m, 1, 1),
                  "level-decls: closed door cell blocked");
            dstore.SetDoorState(doorId, 1.0f);
            Check(dstore.CellPassable(m, 1, 1),
                  "level-decls: open door cell passable");
        }
    }

    std::printf("\n%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
