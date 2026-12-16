#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Состояние мира для рейкастера. Всё рисование — в C++, скрипт только
// двигает игрока через MoveForward/MoveBackward/Rotate (регистрируются
// в engine.cpp). Коллизии игрока (круг против стен и закрытых дверей)
// живут в engine.cpp; сам PlayerState — чистые координаты.
// Карта — WorldMap (src/map.h), размеры приходят из .tsrc.
// ---------------------------------------------------------------------------

// Позиция в единицах карты (клетка (i,j) — квадрат [i,i+1)x[j,j+1)),
// угол в радианах: 0 — смотрит на +X, pi/2 — на +Y.
struct PlayerState
{
    float x = 1.5f;    // центр клетки (1,1) демо-карты
    float y = 1.5f;
    float angle = 0.0f;
};

// Сдвиг вдоль направления взгляда.
inline void MoveForward(PlayerState& p, float distance)
{
    p.x += std::cosf(p.angle) * distance;
    p.y += std::sinf(p.angle) * distance;
}

inline void MoveBackward(PlayerState& p, float distance)
{
    MoveForward(p, -distance);
}

// Поворот с нормализацией в [0, 2*pi): угол не растёт бесконечно.
inline void Rotate(PlayerState& p, float deltaAngle)
{
    constexpr float kTwoPi = 6.283185307179586f;
    p.angle = std::fmodf(p.angle + deltaAngle, kTwoPi);
    if (p.angle < 0.0f)
        p.angle += kTwoPi;
}

// ---------------------------------------------------------------------------
// Сущность мира (TDD §5.3, §8.4). Позиция — в единицах карты, как у игрока.
// type — произвольное имя типа (declarative presets: __entities__ объявляет
// типы, а не пресеты). kind — вид сущности; minimapColor — цвет точки на
// мини-карте. params — непрозрачные числовые параметры (задаёт логика).
// ---------------------------------------------------------------------------
// Виды сущности (declarative presets): billboard — спрайт, по умолчанию
// всегда лицом к камере, не блокирует LOS; wall — колонна в DDA, блокирует
// движение и LOS. Дверь — частный случай wall (state/locked: блокирует,
// пока state < 0.5).
constexpr uint8_t kEntityBillboard = 0;
constexpr uint8_t kEntityWall = 1;

// Ориентация спрайта (face): 0 = billboard (лицом к камере), 1 = static-x
// (плоскость перпендикулярна оси X), 2 = static-y (перпендикулярна Y),
// 3 = two (два перекрещенных спрайта под 90°: static-x + static-y).
constexpr uint8_t kFaceBillboard = 0;
constexpr uint8_t kFaceStaticX   = 1;
constexpr uint8_t kFaceStaticY   = 2;
constexpr uint8_t kFaceTwo       = 3;

struct Entity
{
    int id = 0;
    std::string type;
    float x = 0.0f;
    float y = 0.0f;
    // health задаётся логикой (declarative presets не дают HP); 0 по умолчанию.
    int health = 0;
    std::vector<float> params;
    // Дверь (door, TDD §8.4): state — 0..1 (0 = закрыта, 1 = открыта),
    // locked — заперта (открывается скриптом через ключ). Остальные типы
    // игнорируют эти поля.
    float state = 0.0f;
    bool locked = false;
    // solid — блокирует клетку (проходимость CellPassable); по умолчанию
    // false: тип сам по себе НЕ делает сущность твёрдой (barrel и т.п.
    // становятся твёрдыми только через SetBlocking).
    bool solid = false;
    // spriteId — 0 = текстура спрайта берётся по типу из __sprites__,
    // >0 — конкретная текстура из единой TextureTable.
    int spriteId = 0;
    // kind — вид сущности (declarative presets): 0 = billboard, 1 = wall.
    // Задаётся декларацией типа в __entities__ (дефолт — billboard).
    uint8_t kind = kEntityBillboard;
    // face — ориентация спрайта (см. kFace*): задаётся декларацией типа
    // face:<static-x|static-y|two> (дефолт — billboard, лицом к камере).
    uint8_t face = kFaceBillboard;
    // minimapColor — цвет точки на мини-карте (Sweetie16, 0..15); по умолчанию
    // белый (12 = 0xFFF4F4F4). Применяется к billboard; wall рисуется на
    // мини-карте стеной.
    uint8_t minimapColor = 12;
    // Шаг 5c-6c: tint спрайта (статусы: заморозка/яд/огонь, вспышки урона —
    // логика задаёт через SetEntityTint). tint — цвет ARGB8888,
    // tintStrength — 0..1 (0 = выключен). raycast.cpp лерпит непрозрачные
    // пиксели спрайта к tint с весом tintStrength.
    uint32_t tint = 0;
    float tintStrength = 0.0f;
    // Шаг 5c-6d: fade спрайта — 0..1 (1 = полностью непрозрачен).
    // raycast.cpp смешивает непрозрачные пиксели спрайта с фоном по
    // альфе: эффективная альфа = 255 * fade (Present() сам не смешивает
    // альфу, поэтому блендинг делается прямо в рейкастере).
    float fade = 1.0f;
    // flip — горизонтальное зеркалирование спрайта (SetEntitySpriteFlip):
    // true — текстура рисуется зеркально по X (для «другого бока» анимации
    // врага вместо отдельного набора спрайтов). OR-ится с автоматическим
    // зеркалом face static-x/static-y («вид с за»).
    bool flip = false;

    bool operator==(const Entity& o) const
    {
        return id == o.id && type == o.type && x == o.x && y == o.y &&
               health == o.health && params == o.params &&
               state == o.state && locked == o.locked &&
               solid == o.solid && spriteId == o.spriteId &&
               kind == o.kind && face == o.face &&
               minimapColor == o.minimapColor &&
               tint == o.tint && tintStrength == o.tintStrength &&
               fade == o.fade && flip == o.flip;
    }
    bool operator!=(const Entity& o) const { return !(*this == o); }
};

// Декларация типа сущности (declarative presets): __entities__ объявляет
// типы, а не экземпляры. kind: 0=billboard, 1=wall; collide — блокирует
// клетку (solid); face — ориентация спрайта (kFace*); minimapColor — цвет
// точки на мини-карте (0..15, Sweetie16).
struct EntityDecl
{
    std::string type;
    uint8_t kind = kEntityBillboard; // 0 = billboard, 1 = wall
    bool collide = false;            // solid: блокирует клетку
    uint8_t face = kFaceBillboard;   // ориентация спрайта (kFace*)
    uint8_t minimapColor = 12;       // Sweetie16, default белый (0xFFF4F4F4)
};
