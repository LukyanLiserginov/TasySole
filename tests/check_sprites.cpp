// Временная диагностика (Phase 5c-5): воспроизводит путь рантайма —
// парсинг main.tsrc -> TextureTable из __atlases__ -> уровень level1 ->
// RenderWorld -> подсчёт пикселей спрайтов сущностей.
//
// Если спрайты не рисуются headless-ом — проблема в данных/парсере;
// если рисуются — проблема в SDL-слое или в том, что видит пользователь.

#include "tsrc.h"
#include "texture.h"
#include "raycast.h"
#include "palette.h"

#include <climits>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr int kW = 320;
constexpr int kH = 200;

int g_failures = 0;

void Check(bool ok, const char* what)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failures;
}

std::string ReadFile(const char* path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// Таблица текстур так, как это делает ScriptEngineHost::LoadAtlases
// (без атомарного отката — диагностика показывает, что именно падает).
TextureTable BuildAtlases(const Cartridge& cart, std::string& fail)
{
    TextureTable tt;
    for (const AtlasDecl& d : cart.atlases) {
        if (d.isAscii) {
            for (size_t i = 0; i < d.tiles.size(); ++i) {
                const int id = d.startId + static_cast<int>(i);
                if (!tt.SetFromAscii(id, d.tiles[i], TextureSource::AsciiAtlas)) {
                    fail = "ascii atlas '" + d.name + "' tile " +
                           std::to_string(i + 1) + " (id " +
                           std::to_string(id) + "): " + tt.LastError();
                    return tt;
                }
            }
        } else {
            // Как в ScriptEngineHost::LoadAtlases: у PNG-атласов парсер
            // оставляет tileSize = 0 — берётся из meta.atlasTile; путь
            // разрешается от каталога файла декларации (ctest запускает
            // check_sprites не из каталога картриджа).
            const int ts = d.tileSize > 0 ? d.tileSize : cart.meta.atlasTile;
            const std::string path = ResolveAtlasPath(d.baseDir, d.file);
            if (!tt.LoadAtlas(path.c_str(), ts, d.startId)) {
                fail = "png atlas '" + d.name + "': " + tt.LastError();
                return tt;
            }
        }
    }
    return tt;
}

// Сколько пикселей буфера равны заданному цвету.
size_t CountColor(const std::vector<uint32_t>& buf, uint32_t color)
{
    size_t n = 0;
    for (uint32_t c : buf)
        if (c == color)
            ++n;
    return n;
}

} // namespace

int main(int argc, char** argv)
{
    const char* tsrc = argc > 1 ? argv[1] : "main.tsrc";
    Cartridge cart;
    std::string error;
    if (!LoadCartridge(tsrc, cart, error)) {
        std::printf("FAIL: parse %s: %s\n", tsrc, error.c_str());
        return 1;
    }
    Check(!cart.atlases.empty(), "cartridge has atlases");
    Check(!cart.sprites.empty(), "cartridge has sprite decls");

    std::string fail;
    TextureTable tt = BuildAtlases(cart, fail);
    Check(fail.empty(), fail.empty() ? "all atlases loaded into TextureTable"
                                     : fail.c_str());

    // Как ScriptEngineHost::LoadInitial: ApplyCodeTextures() идёт ПОСЛЕ
    // LoadAtlases и снимает только source==Code. ASCII-тайлы атласов
    // (AsciiAtlas) обязаны выжить — иначе в игре пропадают arrow/staff/
    // goblin/boy/portal (регрессия 5c-5).
    tt.RemoveBySource(TextureSource::Code);
    bool asciiAlive = true;
    for (const AtlasDecl& d : cart.atlases) {
        if (!d.isAscii)
            continue;
        for (int i = 0; i < d.tileCount; ++i) {
            if (!tt.Get(d.startId + i)) {
                std::printf("missing ascii atlas tile: %s:%d (id %d)\n",
                            d.name.c_str(), i + 1, d.startId + i);
                asciiAlive = false;
            }
        }
    }
    Check(asciiAlive, "ascii atlas tiles survive ApplyCodeTextures");

    // Уровень 1 — как в рантайме (атласы и декларации корневого картриджа).
    // Путь относительный к каталогу .tsrc (ctest может запускать из build/).
    std::string tsrcDir = tsrc;
    const size_t slash = tsrcDir.find_last_of("/\\");
    if (slash != std::string::npos)
        tsrcDir = tsrcDir.substr(0, slash + 1);
    const std::string levelPath = tsrcDir + "levels/level1.tslvl";
    Level level;
    if (!LoadLevelFile(levelPath.c_str(), level, error,
                       cart.atlases, cart.decls)) {
        std::printf("FAIL: level: %s\n", error.c_str());
        return 1;
    }
    Check(!level.entities.empty(), "level1 has entities");

    // Диагностика данных: карта, плоскости, текстуры, спрайты.
    std::printf("=== diag ===\n");
    std::printf("map %dx%d:\n", level.map.w, level.map.h);
    for (int y = 0; y < level.map.h; ++y) {
        for (int x = 0; x < level.map.w; ++x)
            std::printf("%3d ", level.map.At(x, y));
        std::printf("\n");
    }
    std::printf("floors size=%zu hasFloors=%d ceilings size=%zu hasCeilings=%d\n",
                level.floors.size(), (int)level.hasFloors,
                level.ceilings.size(), (int)level.hasCeilings);
    if (!level.floors.empty()) {
        for (int y = 0; y < level.map.h && (size_t)y * level.map.w < level.floors.size(); ++y) {
            for (int x = 0; x < level.map.w; ++x)
                std::printf("%3d ", level.floors[(size_t)y * level.map.w + x]);
            std::printf("\n");
        }
    }
    if (!level.ceilings.empty()) {
        for (int y = 0; y < level.map.h && (size_t)y * level.map.w < level.ceilings.size(); ++y) {
            for (int x = 0; x < level.map.w; ++x)
                std::printf("%3d ", level.ceilings[(size_t)y * level.map.w + x]);
            std::printf("\n");
        }
    }
    std::printf("spawn: x=%.2f y=%.2f angle=%.4f\n", level.spawnX, level.spawnY, level.spawnAngle);
    std::printf("texture IDs in table:");
    for (int i = 1; i < 256; ++i)
        if (tt.Get(i))
            std::printf(" %d", i);
    std::printf("\n");
    for (const SpriteDecl& s : cart.sprites)
        std::printf("sprite %s -> %d\n", s.type.c_str(), s.textureId);
    for (const Entity& e : level.entities)
        std::printf("entity %s at (%.2f,%.2f) spriteId=%d kind=%d face=%d\n",
                    e.type.c_str(), e.x, e.y, e.spriteId, e.kind, e.face);
    // Содержимое ключевых текстур из таблицы (как их видит рейкастер).
    const int keyIds[] = {1, 5, 8, 68, 69, 70, 82, 83, 84};
    for (int id : keyIds) {
        const Texture* t = tt.Get(id);
        if (!t) { std::printf("texture %d: MISSING\n", id); continue; }
        std::printf("texture %d (%dx%d):\n", id, t->w, t->h);
        for (int y = 0; y < t->h; ++y) {
            std::string line;
            for (int x = 0; x < t->w; ++x) {
                const uint32_t c = t->rgba[static_cast<size_t>(y) * t->w + x];
                if ((c & 0xFF) == 0) { line += 'T'; continue; }
                int best = 0; long long bestD = LLONG_MAX;
                for (int i = 0; i < 16; ++i) {
                    const uint32_t p2 = kSweetie16[i];
                    int dr = static_cast<int>((p2 >> 16) & 0xFF) - static_cast<int>((c >> 16) & 0xFF);
                    int dg = static_cast<int>((p2 >> 8) & 0xFF) - static_cast<int>((c >> 8) & 0xFF);
                    int db = static_cast<int>(p2 & 0xFF) - static_cast<int>(c & 0xFF);
                    const long long d = static_cast<long long>(dr) * dr +
                                       static_cast<long long>(dg) * dg +
                                       static_cast<long long>(db) * db;
                    if (d < bestD) { bestD = d; best = i; }
                }
                line += "0123456789ABCDEF"[best];
            }
            std::printf("%s\n", line.c_str());
        }
    }
    std::printf("=== end diag ===\n");

    PlayerState p;
    p.x = level.spawnX;
    p.y = level.spawnY;
    p.angle = level.spawnAngle;
    std::vector<uint32_t> buf(kW * kH, 0);
    raycast::RenderWorld(buf.data(), kW, kH, p, level.map, tt,
                         level.entities, level.floors, level.ceilings,
                         cart.sprites);

    // Цвета из новых спрайтов (Sweetie16):
    //   goblin: '8' = 0xFF29366F, '6' = 0xFF38B764, 'F' = 0xFF333C57
    //   boy:    '4' = 0xFFFFCD75, '2' = 0xFFB13E53, '7' = 0xFF257179
    //   portal: 'C' = 0xFFF4F4F4
    const uint32_t kGoblinA = kSweetie16[0x8];
    const uint32_t kGoblinB = kSweetie16[0x6];
    const uint32_t kBoyA    = kSweetie16[0x4];
    const uint32_t kPortalA = kSweetie16[0xC];

    // Дамп кадра под углом 0 в том же формате, что tools/dump.exe,
    // чтобы сравнить headless-рендер с реальным кадром SDL.
    {
        p.angle = 0.0f;
        std::vector<uint32_t> b(kW * kH, 0);
        raycast::RenderWorld(b.data(), kW, kH, p, level.map, tt,
                             level.entities, level.floors, level.ceilings,
                             cart.sprites);
        std::printf("=== headless view 0 ascii ===\n");
        for (int y = 0; y < kH; ++y) {
            char line[kW + 1];
            for (int x = 0; x < kW; ++x) {
                const uint32_t c = b[static_cast<size_t>(y) * kW + x];
                int best = 0; long long bestD = LLONG_MAX;
                for (int i = 0; i < 16; ++i) {
                    const uint32_t p2 = kSweetie16[i];
                    int dr = static_cast<int>((p2 >> 16) & 0xFF) - static_cast<int>((c >> 16) & 0xFF);
                    int dg = static_cast<int>((p2 >> 8) & 0xFF) - static_cast<int>((c >> 8) & 0xFF);
                    int db = static_cast<int>(p2 & 0xFF) - static_cast<int>(c & 0xFF);
                    const long long d = static_cast<long long>(dr) * dr +
                                       static_cast<long long>(dg) * dg +
                                       static_cast<long long>(db) * db;
                    if (d < bestD) { bestD = d; best = i; }
                }
                line[x] = "0123456789ABCDEF"[best];
            }
            line[kW] = '\n';
            std::printf("%s", line);
        }
        std::printf("=== end headless view 0 ===\n");
    }

    // Игрок в (1.5,1.5) смотрит вдоль +X: перед ним клетки (2..7,1) —
    // exit E в (5,1), barrel B в (5,2) рядом; guard G в (1,3) сбоку.
    // Смотрим также назад/вбок отдельными углами, чтобы каждая сущность
    // гарантированно попала в кадр.
    const struct { float angle; const char* label; } views[] = {
        {0.0f, "angle 0 (east)"},
        {3.14159265f, "angle pi (west)"},
        {1.5707963f, "angle pi/2 (south)"},
        {-1.5707963f, "angle -pi/2 (north)"},
    };
    for (const auto& v : views) {
        p.angle = v.angle;
        std::vector<uint32_t> b(kW * kH, 0);
        raycast::RenderWorld(b.data(), kW, kH, p, level.map, tt,
                             level.entities, level.floors, level.ceilings,
                             cart.sprites);
        const size_t g = CountColor(b, kGoblinA) + CountColor(b, kGoblinB);
        const size_t y = CountColor(b, kBoyA);
        const size_t o = CountColor(b, kPortalA);
        std::printf("view %s: goblin=%zu boy=%zu portal(C)=%zu\n",
                    v.label, g, y, o);
    }

    // Ключевые проверки: guard (G в (1,3)) виден при взгляде на юг;
    // exit (E в (5,1)) — на восток; npc (N в (1,3)?? нет, N в (1,3) тоже)
    // — проверим по наличию цветов в хотя бы одном кадре.
    bool sawGoblin = false, sawBoy = false, sawPortal = false;
    for (const auto& v : views) {
        p.angle = v.angle;
        std::vector<uint32_t> b(kW * kH, 0);
        raycast::RenderWorld(b.data(), kW, kH, p, level.map, tt,
                             level.entities, level.floors, level.ceilings,
                             cart.sprites);
        if (CountColor(b, kGoblinA) + CountColor(b, kGoblinB) > 0)
            sawGoblin = true;
        if (CountColor(b, kBoyA) > 0)
            sawBoy = true;
        if (CountColor(b, kPortalA) > 0)
            sawPortal = true;
    }
    Check(sawGoblin, "guard sprite (goblin) rendered in some view");
    Check(sawBoy, "npc sprite (boy) rendered in some view");
    Check(sawPortal, "exit sprite (portal) rendered in some view");

    std::printf("%s\n", g_failures == 0 ? "ALL PASS" : "FAILURES PRESENT");
    return g_failures == 0 ? 0 : 1;
}
