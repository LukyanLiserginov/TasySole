#pragma once

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <string>
#include <vector>

#include "map.h"
#include "world.h"

// ---------------------------------------------------------------------------
// Хранилище сущностей (ECS-ядро, TDD §8.4): владеет хост, скрипт меняет
// сущности только через зарегистрированные host-функции (engine.cpp).
// Header-only и без SDL/AngelScript — тестируется headless (test_entities).
// ---------------------------------------------------------------------------

// Имя типа сущности (declarative presets): 1..32 символа,
// [A-Za-z][A-Za-z0-9_]*. Любое имя, прошедшее проверку, — допустимый тип:
// «встроенный» (guard, door, ...) или произвольный. Пресетов-экземпляров
// нет: __entities__ объявляет типы (kind/collide/minimap), а не сущности.
inline bool IsValidEntityTypeName(const std::string& type)
{
    if (type.empty() || type.size() > 32)
        return false;
    if (!std::isalpha(static_cast<unsigned char>(type[0])))
        return false;
    for (char c : type) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_')
            return false;
    }
    return true;
}

class EntityStore
{
public:
    // Лимит сущностей на картридж (TDD §12.2).
    static constexpr int kMaxEntities = 1024;

    // Declarative presets: декларации типов (__entities__). Задаются при
    // загрузке картриджа/уровня (SetDecls); Spawn разрешает kind/solid/
    // minimapColor по типу. Недекларированный тип — billboard, collide:off,
    // белый (12 = 0xFFF4F4F4).
    void SetDecls(const std::vector<EntityDecl>& decls) { m_decls = decls; }
    const std::vector<EntityDecl>& Decls() const { return m_decls; }

    // Разрешение декларации типа: найдена — её значения; нет — дефолт
    // (billboard, collide:off, белый).
    static EntityDecl ResolveDecl(const std::vector<EntityDecl>& decls,
                                 const std::string& type)
    {
        EntityDecl d;
        d.type = type;
        for (const EntityDecl& e : decls) {
            if (e.type == type) {
                d.kind = e.kind;
                d.collide = e.collide;
                d.minimapColor = e.minimapColor;
                break;
            }
        }
        return d;
    }

    // Спавн из скрипта (SpawnEntity): id > 0 при успехе, 0 — недопустимое
    // имя типа или лимит превышен. kind/solid/minimap — по декларации типа;
    // health задаёт логика (0 по умолчанию).
    int Spawn(const std::string& type, float x, float y)
    {
        if (!IsValidEntityTypeName(type))
            return 0;
        if (m_entities.size() >= static_cast<size_t>(kMaxEntities))
            return 0;
        Entity e;
        e.id = m_nextId++;
        e.type = type;
        e.x = x;
        e.y = y;
        // Health задаётся логикой (declarative presets не дают HP).
        e.health = 0;
        const EntityDecl d = ResolveDecl(m_decls, type);
        e.kind = d.kind;
        e.solid = d.collide;
        e.minimapColor = d.minimapColor;
        m_entities.push_back(std::move(e));
        return e.id;
    }

    // Загрузка сущностей картриджа (inline-легенда __map__): id назначаются
    // 1..N по порядку, счётчик спавна продолжается дальше. Сущности копируются
    // как есть: kind/solid/minimap уже заданы декларациями при разборе;
    // health задаёт логика.
    void LoadCartridge(const std::vector<Entity>& list)
    {
        m_entities.clear();
        m_nextId = 1;
        for (const Entity& src : list) {
            Entity e = src;
            e.id = m_nextId++;
            m_entities.push_back(std::move(e));
        }
    }

    bool SetPos(int id, float x, float y)
    {
        Entity* e = Find(id);
        if (!e)
            return false;
        e->x = x;
        e->y = y;
        return true;
    }

    bool GetPos(int id, float& outX, float& outY) const
    {
        const Entity* e = Find(id);
        if (!e)
            return false;
        outX = e->x;
        outY = e->y;
        return true;
    }

    bool SetHealth(int id, int hp)
    {
        Entity* e = Find(id);
        if (!e)
            return false;
        e->health = hp;
        return true;
    }

    // -1 — сущности нет; 0 — живая сущность без HP.
    int GetHealth(int id) const
    {
        const Entity* e = Find(id);
        return e ? e->health : -1;
    }

    bool Remove(int id)
    {
        for (size_t i = 0; i < m_entities.size(); ++i) {
            if (m_entities[i].id == id) {
                m_entities.erase(m_entities.begin() + static_cast<long>(i));
                return true;
            }
        }
        return false;
    }

    // Двери (TDD §8.4): state — 0..1 (0 = закрыта, 1 = открыта), locked.
    // Закрытая дверь (state < 0.5) блокирует свою клетку: коллизии игрока
    // и DDA рейкастера считают её стеной.
    bool SetDoorState(int id, float state)
    {
        Entity* e = Find(id);
        if (!e)
            return false;
        e->state = state < 0.0f ? 0.0f : (state > 1.0f ? 1.0f : state);
        return true;
    }

    // -1 — сущности нет; 0..1 — состояние двери (0 = закрыта).
    float GetDoorState(int id) const
    {
        const Entity* e = Find(id);
        return e ? e->state : -1.0f;
    }

    bool SetDoorLocked(int id, bool locked)
    {
        Entity* e = Find(id);
        if (!e)
            return false;
        e->locked = locked;
        return true;
    }

    bool GetDoorLocked(int id) const
    {
        const Entity* e = Find(id);
        return e && e->locked;
    }

    // solid (TDD §8.4): блокирует клетку сущности в CellPassable. Тип сам
    // по себе НЕ делает сущность твёрдой — только явное SetBlocking.
    bool SetBlocking(int id, bool solid)
    {
        Entity* e = Find(id);
        if (!e)
            return false;
        e->solid = solid;
        return true;
    }

    // false, если сущности нет.
    bool IsBlocking(int id) const
    {
        const Entity* e = Find(id);
        return e != nullptr && e->solid;
    }

    // spriteId: 0 = текстура спрайта по типу из __sprites__, >0 — конкретная
    // текстура из единой TextureTable (переопределение для экземпляра).
    bool SetSprite(int id, int textureId)
    {
        Entity* e = Find(id);
        if (!e)
            return false;
        e->spriteId = textureId;
        return true;
    }

    // 0 — сущности нет или спрайт не переопределён.
    int GetSprite(int id) const
    {
        const Entity* e = Find(id);
        return e ? e->spriteId : 0;
    }

    // flip — горизонтальное зеркалирование спрайта (SetEntitySpriteFlip):
    // «другой бок» анимации врага без отдельного набора спрайтов. false,
    // если сущности нет.
    bool SetSpriteFlip(int id, bool flip)
    {
        Entity* e = Find(id);
        if (!e)
            return false;
        e->flip = flip;
        return true;
    }

    // false — сущности нет или flip выключен.
    bool GetSpriteFlip(int id) const
    {
        const Entity* e = Find(id);
        return e != nullptr && e->flip;
    }

    // Шаг 5c-6c: tint спрайта (статусы: заморозка/яд/огонь, вспышки урона).
    // tint — цвет ARGB8888, strength зажат в 0..1 (0 = выключен).
    bool SetTint(int id, uint32_t tint, float strength)
    {
        Entity* e = Find(id);
        if (!e)
            return false;
        e->tint = tint;
        if (strength < 0.0f)
            strength = 0.0f;
        if (strength > 1.0f)
            strength = 1.0f;
        e->tintStrength = strength;
        return true;
    }

    // 0 — сущности нет или tint выключен.
    float GetTintStrength(int id) const
    {
        const Entity* e = Find(id);
        return e ? e->tintStrength : 0.0f;
    }

    // Шаг 5c-6d: fade спрайта 0..1 (1 = полностью непрозрачен); зажат в
    // 0..1. false, если сущности нет.
    bool SetFade(int id, float fade)
    {
        Entity* e = Find(id);
        if (!e)
            return false;
        if (fade < 0.0f)
            fade = 0.0f;
        if (fade > 1.0f)
            fade = 1.0f;
        e->fade = fade;
        return true;
    }

    // 1 — сущности нет (не видно).
    float GetFade(int id) const
    {
        const Entity* e = Find(id);
        return e ? e->fade : 1.0f;
    }

    // params — непрозрачные числовые параметры строки "type x y [param...]".
    // Отсутствующий параметр читается как 0.
    float GetParam(int id, int index) const
    {
        const Entity* e = Find(id);
        if (!e || index < 0 || index >= (int)e->params.size())
            return 0.0f;
        return e->params[index];
    }

    bool SetParam(int id, int index, float value)
    {
        Entity* e = Find(id);
        if (!e || index < 0)
            return false;
        if (index >= (int)e->params.size())
            e->params.resize(index + 1);
        e->params[index] = value;
        return true;
    }

    // Stena (kind == wall) blokirovet svoyu kletku; dver' (type == "door") —
    // tol'ko kogda zakryta (state < 0.5). Otkrytaya dver' ne blokirovet ni
    // dvizhenie, ni LOS. Obshchaya logika kolizii/reykasta (engine.cpp,
    // raycast.cpp, world_query.cpp).
    static bool WallBlocksCell(const Entity& e)
    {
        if (e.kind != kEntityWall)
            return false;
        if (e.type == "door" && e.state >= 0.5f)
            return false;
        return true;
    }

    // Клетка проходима: в пределах карты, не стена, нет блокирующей стены
    // (wall; дверь — пока state < 0.5) и нет твёрдой (solid) billboard-
    // сущности в этой клетке. Используется коллизиями игрока (engine.cpp),
    // DDA рейкастера (raycast.cpp) и запросами мира (world_query.cpp).
    bool CellPassable(const WorldMap& map, int cx, int cy) const
    {
        if (!map.InBounds(cx, cy))
            return false;
        if (map.At(cx, cy) != 0)
            return false;
        for (const Entity& e : m_entities) {
            if ((int)std::floorf(e.x) != cx || (int)std::floorf(e.y) != cy)
                continue;
            if (e.kind == kEntityWall) {
                if (WallBlocksCell(e))
                    return false;
                continue;
            }
            if (e.solid)
                return false;
        }
        return true;
    }

    // Перечисление (Phase 5c-3): At(index) — по индексу (0..Count()-1),
    // Get(id) — по id. nullptr — нет такого элемента.
    const Entity* At(int index) const
    {
        return (index >= 0 && index < (int)m_entities.size())
            ? &m_entities[static_cast<size_t>(index)]
            : nullptr;
    }

    const Entity* Get(int id) const
    {
        return Find(id);
    }

    bool EntityExists(int id) const
    {
        return Find(id) != nullptr;
    }

    // CellPassable с исключением одной сущности: TryMove не должен
    // блокировать сущность её собственной твёрдой клеткой.
    bool CellPassableExcept(const WorldMap& map, int cx, int cy,
                            int ignoreId) const
    {
        if (!map.InBounds(cx, cy))
            return false;
        if (map.At(cx, cy) != 0)
            return false;
        for (const Entity& e : m_entities) {
            if ((int)std::floorf(e.x) != cx || (int)std::floorf(e.y) != cy)
                continue;
            if (e.id == ignoreId)
                continue;
            if (e.kind == kEntityWall) {
                if (WallBlocksCell(e))
                    return false;
                continue;
            }
            if (e.solid)
                return false;
        }
        return true;
    }

    // Движение сущности (Phase 5c-3): по осям X, затем Y, как у игрока —
    // если ось заблокирована, сущность скользит вдоль стены (вторая ось
    // всё равно применяется). Возвращает true, только если сущность
    // реально сдвинулась хотя бы на одной оси. Стены (kind == wall, включая
    // двери) никогда не двигаются; отсутствующий id -> false; (0, 0) -> false.
    // Своя твёрдая клетка не блокирует (CellPassableExcept).
    bool TryMove(const WorldMap& map, int id, float dx, float dy,
                  float radius = 0.25f)
    {
        Entity* e = Find(id);
        if (!e)
            return false;
        if (e->kind == kEntityWall)
            return false;
        if (dx == 0.0f && dy == 0.0f)
            return false;

        float nx = e->x;
        float ny = e->y;
        bool moved = false;
        if (dx != 0.0f &&
            !EntityBlocked(map, *this, nx + dx, ny, radius, id))
        {
            nx += dx;
            moved = true;
        }
        if (dy != 0.0f &&
            !EntityBlocked(map, *this, nx, ny + dy, radius, id))
        {
            ny += dy;
            moved = true;
        }
        if (moved) {
            e->x = nx;
            e->y = ny;
        }
        return moved;
    }

    // Ближайшая сущность типа type в пределах maxDist (евклидово).
    // 0 — нет. При равных расстояниях — меньший id (порядок хранения).
    int Nearest(const std::string& type, float x, float y,
                 float maxDist) const
    {
        int best = 0;
        const float maxDist2 = maxDist * maxDist;
        float bestDist2 = 0.0f;
        bool found = false;
        for (const Entity& e : m_entities) {
            if (e.type != type)
                continue;
            const float ddx = e.x - x;
            const float ddy = e.y - y;
            const float d2 = ddx * ddx + ddy * ddy;
            // Граница maxDist включена (d2 == maxDist2 — находит);
            // равенство расстояний -> первый в порядке хранения (меньший id).
            if (d2 <= maxDist2 && (!found || d2 < bestDist2)) {
                bestDist2 = d2;
                best = e.id;
                found = true;
            }
        }
        return best;
    }

    // Все сущности типа type в пределах maxDist (евклидово), отсортированы
    // по возрастанию расстояния; при равных расстояниях — меньший id.
    // Пустой вектор, если таких нет. Граница maxDist включена (как в Nearest).
    std::vector<int> NearestIds(const std::string& type, float x, float y,
                                 float maxDist) const
    {
        struct Hit {
            int id;
            float d2;
        };
        std::vector<Hit> hits;
        const float maxDist2 = maxDist * maxDist;
        for (const Entity& e : m_entities) {
            if (e.type != type)
                continue;
            const float ddx = e.x - x;
            const float ddy = e.y - y;
            const float d2 = ddx * ddx + ddy * ddy;
            if (d2 <= maxDist2)
                hits.push_back(Hit{e.id, d2});
        }
        // Сортировка: сначала по расстоянию, затем по id (меньший раньше).
        std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
            if (a.d2 != b.d2)
                return a.d2 < b.d2;
            return a.id < b.id;
        });
        std::vector<int> ids;
        ids.reserve(hits.size());
        for (const Hit& h : hits)
            ids.push_back(h.id);
        return ids;
    }

    size_t Count() const { return m_entities.size(); }
    const std::vector<Entity>& All() const { return m_entities; }

private:
    // Круг сущности (центр x/y, радиус radius) пересекает непроходимую
    // клетку? — та же логика, что коллизия игрока в engine.cpp.
    static bool EntityBlocked(const WorldMap& map, const EntityStore& store,
                              float x, float y, float radius, int ignoreId)
    {
        const int x0 = (int)std::floorf(x - radius);
        const int x1 = (int)std::floorf(x + radius);
        const int y0 = (int)std::floorf(y - radius);
        const int y1 = (int)std::floorf(y + radius);
        for (int cy = y0; cy <= y1; ++cy)
            for (int cx = x0; cx <= x1; ++cx)
                if (!store.CellPassableExcept(map, cx, cy, ignoreId))
                    return true;
        return false;
    }

    Entity* Find(int id)
    {
        for (Entity& e : m_entities)
            if (e.id == id)
                return &e;
        return nullptr;
    }
    const Entity* Find(int id) const
    {
        for (const Entity& e : m_entities)
            if (e.id == id)
                return &e;
        return nullptr;
    }

    std::vector<Entity> m_entities;
    int m_nextId = 1; // ID монотонно растут, не переиспользуются
    std::vector<EntityDecl> m_decls; // декларации типов (declarative presets)
};
