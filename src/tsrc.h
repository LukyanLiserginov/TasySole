#pragma once

#include <string>
#include <vector>

#include "map.h"
#include "music.h" // __music__ (шаг 6a): MusicSource/Song/SongLibrary
#include "world.h" // Entity (сущности __entities__, TDD §5.3/§8.4)

// ---------------------------------------------------------------------------
// Картридж .tsrc (TDD §5): единственный источник игры.
// Обязательны __meta__ и __code__; остальное опционально.
//   __meta__      key: value (title/author/version/api/atlas_tile/bpm/budget)
//   __code__      AngelScript (update(float), опциональный init())
//   __atlases__   именованные атласы (TDD §5.6): PNG-файлы и ASCII-тайлы;
//                 в легендах ссылаются как name:tile
//   __map__       легенда символ=ID или символ=имя-сущности (G=guard),
//                 затем ASCII-карта (0-9A-F, '.' = 0); символ-сущность —
//                 экземпляр в центре клетки
//   __entities__  декларации типов (declarative presets):
//                 type = kind [collide:on|off] [minimap:<0..15>]
//                 (kind: billboard|wall); НЕ создаёт сущности — экземпляры
//                 только в легенде __map__ и через SpawnEntity (TDD §5.3)
//   __floors__    ASCII-сетка, те же размеры что __map__, символы 0-F —
//                 ID текстуры пола; нет секции — палитровый default (TDD §5.4)
//   __ceilings__  то же для потолка
//   __textures__  id = "..." (ASCII-текстура, TDD §5.5)
//   __sprites__   type = raw ID или name:tile — спрайт-биллборд типа
//                 сущности (TDD §5.7); маппинг по типу, не по экземпляру
//   __music__     трекерная музыка из кода (TDD §9.3, шаг 6a):
//                 name=<id> [bpm=] [loop=] + дорожки <имя> <волна> <клетки>
//
// Phase 5c-4: уровни и статические фрагменты (steps.md §6).
// Один формат секций и один парсер для всех файлов; роль файла
// определяется тем, откуда на него сослались:
//   корень (.tsrc):     все секции + __include__ + __levels__
//   фрагмент (.tsinc):  __include__, __code__, __atlases__, __textures__,
//                       __sprites__, __music__ (включается из __include__,
//                       рекурсивно)
//   уровень (.tslvl):   __spawn__, __map__ (обязательно), __entities__,
//                       __floors__, __ceilings__ (референс из __levels__)
//   __include__        пути к фрагментам (depth-first, глубина <= 8,
//                      суммарно <= 64 файлов; цикл — ошибка, повтор — warning)
//   __levels__         start = имя + имя = путь.tslvl (только в корне)
//   __spawn__          x/y/angle (только в уровне)
// ---------------------------------------------------------------------------

struct Meta
{
    std::string title;
    std::string author;
    std::string version;
    int api = 1;
    int atlasTile = 64;
    int bpm = 120;
    // Песочница (5c-7b): бюджет инструкций на кадр (default 1 000 000).
    int budget = 1000000;

    bool operator==(const Meta& o) const
    {
        return title == o.title && author == o.author && version == o.version &&
               api == o.api && atlasTile == o.atlasTile && bpm == o.bpm &&
               budget == o.budget;
    }
    bool operator!=(const Meta& o) const { return !(*this == o); }
};

struct CodeTexture
{
    int id = 0;
    std::string ascii;

    bool operator==(const CodeTexture& o) const
    {
        return id == o.id && ascii == o.ascii;
    }
    bool operator!=(const CodeTexture& o) const { return !(*this == o); }
};

// Именованный атлас из __atlases__ (TDD §5.6):
//   name = file.png [tile:N] [start:N]
//   name = ascii N [start:N]  + блок тайлов (N строк по N hex-символов)
struct AtlasDecl
{
    std::string name;                  // уникальное имя (идентификатор)
    bool isAscii = false;              // false = PNG-файл, true = ASCII-тайлы
    std::string file;                  // путь к PNG (относительно каталога файла декларации)
    std::string baseDir;               // каталог файла декларации (для ResolveAtlasPath)
    int tileSize = 0;                  // PNG: 8/16/32/64; 0 = из __meta__.atlas_tile
    int explicitStart = -1;            // -1 = auto (следующий свободный блок)
    std::vector<std::string> tiles;    // ASCII: каждый тайл — N строк через '\n'
    int startId = -1;                  // разрешённый start (заполняет ParseCartridge)
    int tileCount = 0;                 // разрешённое число тайлов

    bool operator==(const AtlasDecl& o) const
    {
        return name == o.name && isAscii == o.isAscii && file == o.file &&
               baseDir == o.baseDir &&
               tileSize == o.tileSize && explicitStart == o.explicitStart &&
               tiles == o.tiles && startId == o.startId && tileCount == o.tileCount;
    }
    bool operator!=(const AtlasDecl& o) const { return !(*this == o); }
};

// Спрайт сущности из __sprites__ (TDD §5.7):
//   type = raw ID (0..255)
//   type = name:tile  (именованный атлас из __atlases__)
// Маппинг по типу сущности (guard, dog, ...), не по экземпляру;
// textureId 0 — спрайт не задан (fallback-биллборд в рейкастере).
struct SpriteDecl
{
    std::string type;
    int textureId = 0;

    bool operator==(const SpriteDecl& o) const
    {
        return type == o.type && textureId == o.textureId;
    }
    bool operator!=(const SpriteDecl& o) const { return !(*this == o); }
};

// Фрагмент __code__ из одного файла (Phase 5c-4): корень первым, затем
// включённые фрагменты depth-first по порядку объявления. Каждый part
// компилируется как отдельная секция CScriptBuilder со своим именем файла,
// чтобы ошибки компиляции указывали на реальный файл+строку.
struct CodePart
{
    std::string file;
    std::string text;
};

// Декларация уровня из __levels__ (только в корне): name = path.tslvl.
struct LevelDecl
{
    std::string name;
    std::string file;

    bool operator==(const LevelDecl& o) const
    {
        return name == o.name && file == o.file;
    }
};

// Уровень (.tslvl): данные одной карты + свои сущности/плоскости/spawn.
// Атласов и кода в уровне нет — легенды name:tile разрешаются по атласам
// базового картриджа. hasSpawn=false -> хост ставит игрока в первую
// свободную клетку (FindFreeCell).
struct Level
{
    std::string name;
    WorldMap map;
    std::vector<Entity> entities;    // inline-легенда __map__ (экземпляры)
    std::vector<EntityDecl> decls;   // __entities__: декларации типов
    std::vector<uint8_t> floors;
    std::vector<uint8_t> ceilings;
    bool hasFloors = false;
    bool hasCeilings = false;
    bool hasSpawn = false;
    float spawnX = 1.5f;
    float spawnY = 1.5f;
    float spawnAngle = 0.0f;
    std::vector<std::string> warnings; // warnings уровня (неизвестные секции/ключи)
};

struct Cartridge
{
    Meta meta;
    std::string code;             // конкатенация codeParts (корень первым)
    std::vector<CodePart> codeParts;   // по файлу: корень + фрагменты
    std::vector<std::string> sourceFiles; // resolved-пути включённых .tsinc
                                          // (корень и уровни не входят)
    WorldMap map;
    std::vector<CodeTexture> textures;
    std::vector<AtlasDecl> atlases;    // __atlases__ всех файлов, ID назначены один раз
    std::vector<SpriteDecl> sprites;   // __sprites__ всех файлов (разрешены)
    std::vector<Entity> entities;    // inline-легенда __map__ (корень)
    std::vector<EntityDecl> decls;   // __entities__: декларации типов
    std::vector<uint8_t> floors;    // __floors__: w*h, ID 0..F; пусто, если секции нет
    std::vector<uint8_t> ceilings;  // __ceilings__: w*h, ID 0..F
    bool hasFloors = false;         // секция __floors__ с сеткой была
    bool hasCeilings = false;       // секция __ceilings__ с сеткой была
    std::vector<LevelDecl> levels;  // __levels__ (пусто = режим без уровней)
    std::string startLevel;        // имя стартового уровня (если есть __levels__)
    std::vector<MusicSource> music; // __music__ всех файлов (корень первым,
                                    // затем фрагменты depth-first по порядку)
    std::vector<std::string> warnings;
    bool mapFromDemo = false; // __map__ отсутствует — подставлена демо-карта
};

// Declarative presets: эффективные декларации = inherited + own (own
// побеждает по типу). Используется при загрузке уровня (root + level).
std::vector<EntityDecl> MergeDecls(const std::vector<EntityDecl>& inherited,
                                   const std::vector<EntityDecl>& own);

// Разбор текста .tsrc. При ошибке возвращает false, error содержит
// описание с номером строки. out меняется только при успехе.
// baseDir — каталог .tsrc (пути atlas PNG);
// nullptr = текущий рабочий каталог.
bool ParseCartridge(const std::string& text, Cartridge& out, std::string& error,
                    const char* baseDir = nullptr);

// Чтение файла как бинаря: UTF-8 BOM снимается, CRLF нормализуется.
bool LoadCartridge(const char* path, Cartridge& out, std::string& error);

// Разбор уровня (.tslvl): __map__ обязателен; __spawn__/__entities__/
// __floors__/__ceilings__ опциональны; прочие секции — ошибка с подсказкой.
// Легенды name:tile разрешаются по inheritedAtlases (атласы базового
// картриджа); декларации типов — по inheritedDecls (declarative presets).
// baseDir — каталог .tslvl; fileName — для меток ошибок.
bool ParseLevel(const std::string& text, Level& out, std::string& error,
                const char* baseDir,
                const std::vector<AtlasDecl>& inheritedAtlases,
                const std::vector<EntityDecl>& inheritedDecls = {},
                const char* fileName = "level.tslvl");

// Чтение уровня из файла (UTF-8 BOM снимается, CRLF нормализуется).
bool LoadLevelFile(const char* path, Level& out, std::string& error,
                   const std::vector<AtlasDecl>& inheritedAtlases,
                   const std::vector<EntityDecl>& inheritedDecls = {});

// Разрешает путь atlas PNG относительно каталога .tsrc
// (абсолютные пути проходят без изменений).
std::string ResolveAtlasPath(const std::string& baseDir, const std::string& file);
