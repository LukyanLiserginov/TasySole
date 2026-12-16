#include "map_png.h"

// Только объявления stb_image: реализация уже в texture.cpp
// (STB_IMAGE_IMPLEMENTATION).
#include "stb_image.h"

#include "palette.h"
#include "vfs.h"

#include <cmath>
#include <string>
#include <vector>

namespace {

constexpr int kMaxMapDim = 256;
// Допуск квантизации цвета (евклидово расстояние по RGB). Дальше — цвет вне
// палитры -> ошибка (TDD §2.2: map.png — только 16 цветов Sweetie16).
constexpr int kPaletteDistanceTolerance = 30;

// Ближайший цвет Sweetie16 по RGB (альфа игнорируется). Возвращает индекс
// 0..15 и квадрат расстояния (сумма квадратов по R,G,B).
int NearestPaletteIndex(uint8_t r, uint8_t g, uint8_t b, int& outDistSq)
{
    int best = 0;
    int bestDistSq = 0x7fffffff;
    for (int i = 0; i < kPaletteSize; ++i) {
        const uint32_t c = kSweetie16[i];
        const int pr = int((c >> 16) & 0xFF);
        const int pg = int((c >> 8) & 0xFF);
        const int pb = int(c & 0xFF);
        const int dr = int(r) - pr;
        const int dg = int(g) - pg;
        const int db = int(b) - pb;
        const int distSq = dr * dr + dg * dg + db * db;
        if (distSq < bestDistSq) {
            bestDistSq = distSq;
            best = i;
        }
    }
    outDistSq = bestDistSq;
    return best;
}

} // namespace

bool LoadMapPng(const char* path, WorldMap& out, std::string& error)
{
    if (!path) {
        error = "map.png: null path";
        return false;
    }

    // VFS (шаг 5c-7): карта читается в память — работает и для файла на
    // диске, и для PNG внутри .tsol.
    std::vector<uint8_t> bytes;
    if (!vfs::ReadFileBytes(path, bytes, error)) {
        error = std::string("map.png: cannot read (") + path + "): " + error;
        return false;
    }

    // stbi_info: размеры без выделения памяти (TDD §12.2).
    int w = 0, h = 0, comp = 0;
    if (!stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()),
                               &w, &h, &comp)) {
        error = std::string("map.png: cannot read PNG header (") + path + ")";
        return false;
    }
    if (w <= 0 || h <= 0 || w > kMaxMapDim || h > kMaxMapDim) {
        error = "map.png: size " + std::to_string(w) + "x" + std::to_string(h) +
                " out of range 1..256x256";
        return false;
    }

    // stbi_load: RGBA8 (comp=4).
    unsigned char* pixels = stbi_load_from_memory(
        bytes.data(), static_cast<int>(bytes.size()), &w, &h, &comp, 4);
    if (!pixels) {
        error = std::string("map.png: failed to decode (") + path + ")";
        return false;
    }

    WorldMap map;
    map.w = w;
    map.h = h;
    map.cells.resize(static_cast<size_t>(w) * h);

    const int tolSq = kPaletteDistanceTolerance * kPaletteDistanceTolerance;
    int worstDistSq = -1;
    int worstX = 0, worstY = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint8_t* p = pixels + static_cast<size_t>(y) * w * 4 +
                              static_cast<size_t>(x) * 4;
            int distSq = 0;
            const int idx = NearestPaletteIndex(p[0], p[1], p[2], distSq);
            if (distSq > tolSq && distSq > worstDistSq) {
                worstDistSq = distSq;
                worstX = x;
                worstY = y;
            }
            map.cells[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(idx);
        }
    }
    stbi_image_free(pixels);

    if (worstDistSq >= 0) {
        error = "map.png: pixel (" + std::to_string(worstX) + ", " +
                std::to_string(worstY) + ") is outside Sweetie16 palette "
                "(RGB distance " +
                std::to_string(static_cast<int>(std::sqrt(worstDistSq))) +
                " > " + std::to_string(kPaletteDistanceTolerance) + ")";
        return false;
    }

    out = std::move(map);
    return true;
}

bool ApplyMapPng(Cartridge& c, const char* mapPngPath, std::string& logError)
{
    logError.clear();
    if (!mapPngPath)
        return false; // нет пути -> карта из __map__/демо

    // Файл рядом с tsrc; если его нет — no-op (нормальный режим).
    if (!vfs::FileExists(mapPngPath))
        return false;

    WorldMap pngMap;
    std::string error;
    if (!LoadMapPng(mapPngPath, pngMap, error)) {
        logError = error; // невалиден -> fallback на __map__, c.map не трогает
        return false;
    }

    c.map = std::move(pngMap);
    c.mapFromDemo = false;
    c.warnings.push_back("map.png overrides __map__");
    return true;
}
