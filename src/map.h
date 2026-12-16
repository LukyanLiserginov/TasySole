#pragma once

#include <cstdint>
#include <vector>

// ---------------------------------------------------------------------------
// Динамическая карта мира (TDD §5.2, Phase 4a): размеры приходят из __map__
// или (позже) map.png, а не из констант MAP_W/MAP_H. Ячейка 0 — пол,
// 1..255 — ID текстуры стены в TextureTable.
// ---------------------------------------------------------------------------
struct WorldMap
{
    int w = 0;
    int h = 0;
    std::vector<uint8_t> cells; // row-major, size == w*h

    bool Valid() const
    {
        return w > 0 && h > 0 && cells.size() == static_cast<size_t>(w) * h;
    }

    bool InBounds(int x, int y) const
    {
        return x >= 0 && y >= 0 && x < w && y < h;
    }

    uint8_t At(int x, int y) const
    {
        return InBounds(x, y) ? cells[static_cast<size_t>(y) * w + x] : 0;
    }

    void Set(int x, int y, uint8_t value)
    {
        if (InBounds(x, y))
            cells[static_cast<size_t>(y) * w + x] = value;
    }

    // Выход за карту — стена (защита DDA от ухода в никуда).
    bool Solid(int x, int y) const
    {
        return !InBounds(x, y) || cells[static_cast<size_t>(y) * w + x] != 0;
    }

    bool operator==(const WorldMap& other) const
    {
        return w == other.w && h == other.h && cells == other.cells;
    }
    bool operator!=(const WorldMap& other) const { return !(*this == other); }
};

// Демо-карта 8x8 (бывшая g_map): периметр ID 1, колонны [4][3] и [2][5] — ID 5.
// Используется, если в .tsrc нет __map__ (валидный картридж из meta+code).
inline WorldMap MakeDemoMap()
{
    WorldMap map;
    map.w = 8;
    map.h = 8;
    map.cells = {
        1, 1, 1, 1, 1, 1, 1, 1,
        1, 0, 0, 0, 0, 0, 0, 1,
        1, 0, 0, 0, 0, 5, 0, 1,
        1, 0, 0, 0, 0, 0, 0, 1,
        1, 0, 0, 5, 0, 0, 0, 1,
        1, 0, 0, 0, 0, 0, 0, 1,
        1, 0, 0, 0, 0, 0, 0, 1,
        1, 1, 1, 1, 1, 1, 1, 1,
    };
    return map;
}

inline bool FindFreeCell(const WorldMap& map, int& outX, int& outY)
{
    for (int y = 0; y < map.h; ++y) {
        for (int x = 0; x < map.w; ++x) {
            if (!map.Solid(x, y)) {
                outX = x;
                outY = y;
                return true;
            }
        }
    }
    return false;
}
