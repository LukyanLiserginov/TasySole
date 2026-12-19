#include "engine.h"
#include "palette.h"
#include "framebuffer.h"
#include "map_png.h"
#include "vfs.h"
#include "as_portability.h"

// Только объявления stb: реализация в texture.cpp.
#include "stb_image.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <scriptbuilder.h>
#include <scriptstdstring.h>
#include <scriptmath.h>
#include <scriptarray.h>
#include <scriptdictionary.h>

#include "world_query.h"

// ---------------------------------------------------------------------------
// Состояние игрока (рейкастер). Владеет хост: скрипт двигает игрока
// через MoveForward/MoveBackward/Rotate, main читает для RenderWorld.
// ---------------------------------------------------------------------------
static PlayerState g_player; // x=1.5, y=1.5, angle=0 (см. PlayerState)

PlayerState& GetPlayerState()
{
    return g_player;
}

// ---------------------------------------------------------------------------
// Host-функции, регистрируемые в скрипте
// ---------------------------------------------------------------------------
static FrameBuffer* g_frame = nullptr;

// Именованные атласы, загруженные в живую TextureTable: name -> {startId, tileCount}.
// Заполняется LoadAtlases (картридж) и HostLoadAtlasNamed (скрипт).
static std::map<std::string, std::pair<int, int>> g_atlasNames;
// Путь к .tsrc — для разрешения путей PNG в LoadAtlasNamed.
static std::string g_tsrcPath;

// Ошибки host-API: stderr + as_log.txt (движок не роняем).
static std::ofstream g_logFile;

// Указатель на живой хост (Map()); ставится в Init, чистится в Shutdown —
// до Init/после Shutdown движений и SetMinimap нет.
static ScriptEngineHost* g_host = nullptr;

static void LogHostError(const char* fmt, ...)
{
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    std::fprintf(stderr, "%s\n", buf);
    if (g_logFile) {
        g_logFile.write(buf, std::strlen(buf));
        g_logFile.put('\n');
        g_logFile.flush();
    }
}

// Скрипт: void SetPixel(int x, int y, uint color)
static void HostSetPixel(int x, int y, asUINT color)
{
    if (g_frame)
        g_frame->SetPixel(x, y, (uint32_t)color);
}

// Шаг 5c-7: движок не читает SDL. Backend (main.cpp на десктопе) снимает
// логические кнопки (12 шт., BTN_* 0..11) из клавиатуры/геймпада через
// чистый модуль input_layout и передаёт снимок через SetInput();
// RunUpdate ведёт только фронты/нажатия. Libretro/web-backend делают то же
// со своими источниками.


// Скрипт: bool IsButtonDown(int btn) — btn = BTN_*.
// Читает снимок m_buttonsDown, снятый хостом в начале RunUpdate:
// согласованное состояние в течение кадра. Скрипт не знает, что под
// ним Windows+SDL: единственная точка соприкосновения — IsButtonDown.
static bool HostIsButtonDown(int btn)
{
    if (!g_host)
        return false;
    return g_host->ButtonDown(btn);
}

// Скрипт: bool IsButtonPressed(int btn) — нажатие (rising edge) за кадр.
// True только в первый кадр удержания кнопки; дальше — false, пока не
// отпустят и не нажмут снова. Снимок кнопок делается хостом в начале
// RunUpdate, поэтому скрипт видит согласованный кадр.
static bool HostIsButtonPressed(int btn)
{
    if (!g_host || btn < 0 || btn >= input_layout::kButtonCount)
        return false;
    return g_host->IsButtonPressed(btn);
}

// Скрипт: bool IsAnyButtonPressed() — какое-то нажатие (rising edge) за кадр.
static bool HostIsAnyButtonPressed()
{
    if (!g_host)
        return false;
    return g_host->IsAnyButtonPressed();
}



// ---------------------------------------------------------------------------
// Уровни (Phase 5c-4): переход LoadLevel(name) не пересобирает модуль —
// глобальные hp/ammo/keys скрипта сохраняются. GetLevelName()/
// GetLevelGeneration() читают состояние активного уровня.
// ---------------------------------------------------------------------------
// Скрипт: bool LoadLevel(const string &in name) — переход на уровень из
// __levels__. false — неизвестное имя или ошибка чтения .tslvl: текущий
// уровень остаётся.
static bool HostLoadLevel(const std::string& name)
{
    if (!g_host)
        return false;
    return g_host->LoadLevel(name);
}

// Скрипт: string GetLevelName() — имя активного уровня ("" — fallback-карта).
static std::string HostGetLevelName()
{
    return g_host ? g_host->GetLevelName() : std::string();
}

// Скрипт: int GetLevelGeneration() — сколько раз загружался/переходился
// уровень (скрипт может кэшировать per-level состояние по этому счётчику).
static int HostGetLevelGeneration()
{
    return g_host ? g_host->GetLevelGeneration() : 0;
}

// Скрипт: void DrawSprite(int textureId, int x, int y) — текстура из
// TextureTable в нативном размере (atlas tile или ASCII 16x16/32x32).
// Маска альфы: прозрачные пиксели не пишутся (SDL-блендинг не включён).
static void HostDrawSprite(int textureId, int x, int y)
{
    if (g_frame)
        g_frame->DrawSprite(textureId, x, y);
}

// ---------------------------------------------------------------------------
// HUD (TDD §3.3): текст/прямоугольники/битмапы/масштабные спрайты в буфер
// кадра через hud::* (без SDL) + палитра Sweetie16 + Print. Имена host-функций
// Host* — Win32-макросы DrawText/SetPixel/GetKeyState заняты, поэтому
// C++-имена отличаются от имён регистрации в скрипте.
// ---------------------------------------------------------------------------
static void HostDrawText(const std::string& text, int x, int y, asUINT color)
{
    if (g_frame)
        g_frame->DrawText(text.c_str(), x, y, (uint32_t)color);
}

static void HostDrawTextScaled(const std::string& text, int x, int y, int scale,
                               asUINT color)
{
    if (g_frame)
        g_frame->DrawText(text.c_str(), x, y, (uint32_t)color, scale);
}

static int HostTextWidth(const std::string& text, int scale)
{
    return g_frame ? g_frame->TextWidth(text.c_str(), scale) : 0;
}

// Высота строки (питч) в px: картриджи используют её для многострочной
// вёрстки меню/диалогов (TDD §8.6).
static int HostTextHeight(int scale)
{
    return g_frame ? g_frame->TextHeight(scale) : 0;
}

static void HostDrawRect(int x, int y, int w, int h, asUINT color)
{
    if (g_frame)
        g_frame->DrawRect(x, y, w, h, (uint32_t)color);
}

static void HostDrawBitmap(const std::string& bits, int x, int y, asUINT color)
{
    if (g_frame)
        g_frame->DrawBitmap(bits.c_str(), x, y, (uint32_t)color);
}

static void HostDrawSpriteScaled(int tileId, int x, int y, int scale)
{
    if (g_frame)
        g_frame->DrawSpriteScaled(tileId, x, y, scale);
}

// ---------------------------------------------------------------------------
// Шаг 5c-6c: визуальные эффекты (TDD §8.7). Состояние в FrameBuffer
// (framebuffer.h/.cpp, без SDL), математика — в effects.h. Скрипт задаёт
// эффекты; fade/затухание анимирует сам скрипт. Дефолт — всё выключено.
// ---------------------------------------------------------------------------
static void HostSetFog(int color, float maxDist)
{
    if (g_frame)
        g_frame->SetFog(color, maxDist);
}

static void HostSetTopLight(float k)
{
    if (g_frame)
        g_frame->SetTopLight(k);
}

static void HostSetVignette(float strength)
{
    if (g_frame)
        g_frame->SetVignette(strength);
}

static void HostSetScreenTint(int r, int g, int b, float alpha)
{
    if (g_frame)
        g_frame->SetScreenTint(r, g, b, alpha);
}

static void HostAddScreenShake(float mag)
{
    if (g_frame)
        g_frame->AddScreenShake(mag);
}



// Скрипт: uint PaletteColor(int index) — Sweetie16 по index & 15.
static asUINT HostPaletteColor(int index)
{
    return (asUINT)kSweetie16[index & 15];
}

// Скрипт: void Print(const string &in text) — stderr + as_log.txt.
static void HostPrint(const std::string& text)
{
    std::fprintf(stderr, "%s\n", text.c_str());
    if (g_logFile) {
        g_logFile.write(text.c_str(), text.size());
        g_logFile.put('\n');
        g_logFile.flush();
    }
}

// Скрипт: void SetMinimap(bool on) — флаг мини-карты хоста (default true).
static void HostSetMinimap(bool on)
{
    if (g_host)
        g_host->SetMinimap(on);
}

// ---------------------------------------------------------------------------
// Шаг 6a: процедурный звук (TDD §9). Микшер — AudioSystem хоста (без SDL;
// SDL-вывод — audio_device). Ошибки не фатальны: скрипт получает 0/false.
// ---------------------------------------------------------------------------

// Скрипт: int Instrument(int wave, float a, float d, float s, float r)
static int HostInstrument(int wave, float a, float d, float s, float r)
{
    if (!g_host)
        return 0;
    return g_host->Audio().Instrument(wave, a, d, s, r);
}

// Скрипт: int Note(int instrument, int note, float seconds)
static int HostNote(int instrument, int note, float seconds)
{
    if (!g_host)
        return 0;
    return g_host->Audio().Note(instrument, note, seconds);
}

// Скрипт: int Hit(int wave, float freqStart, float freqEnd, float seconds)
static int HostHit(int wave, float freqStart, float freqEnd, float seconds)
{
    if (!g_host)
        return 0;
    return g_host->Audio().Hit(wave, freqStart, freqEnd, seconds);
}

// Скрипт: void PlaySound(int id)
static void HostPlaySound(int id)
{
    if (g_host)
        g_host->Audio().PlaySound(id);
}

// Скрипт: bool PlayMusic(const string &in name)
static bool HostPlayMusic(const std::string& name)
{
    if (!g_host)
        return false;
    return g_host->Audio().PlayMusic(name);
}

// Скрипт: void StopMusic()
static void HostStopMusic()
{
    if (g_host)
        g_host->Audio().StopMusic();
}

// Скрипт: void SetMusicTempo(float bpm)
static void HostSetMusicTempo(float bpm)
{
    if (g_host)
        g_host->Audio().SetMusicTempo(bpm);
}

// Скрипт: void SetMasterVolume(float v)
static void HostSetMasterVolume(float v)
{
    if (g_host)
        g_host->Audio().SetMasterVolume(v);
}

// Скрипт: void SetMusicVolume(float v) — громкость музыки (0..1).
static void HostSetMusicVolume(float v)
{
    if (g_host)
        g_host->Audio().SetMusicVolume(v);
}

// Скрипт: float GetMusicVolume()
static float HostGetMusicVolume()
{
    return g_host ? g_host->Audio().MusicVolume() : 0.0f;
}

// Скрипт: void SetSfxVolume(float v) — громкость звуков (0..1).
static void HostSetSfxVolume(float v)
{
    if (g_host)
        g_host->Audio().SetSfxVolume(v);
}

// Скрипт: float GetSfxVolume()
static float HostGetSfxVolume()
{
    return g_host ? g_host->Audio().SfxVolume() : 0.0f;
}

// Скрипт: void SetWallTexture(int id, const string &in ascii)
// ASCII-текстура 8x8, 16x16 или 32x32, символы 0-9A-F (палитра Sweetie16).
// Конфликт ID и невалидный ввод — ошибка в лог, старая текстура цела.
static void HostSetWallTexture(int id, const std::string& ascii)
{
    if (!g_frame)
        return;
    TextureTable& textures = g_frame->Textures();
    if (!textures.SetFromAscii(id, ascii))
        LogHostError("SetWallTexture(%d) failed: %s", id,
                     textures.LastError().c_str());
}

static int HostGetTextureWidth(int id)
{
    return g_frame ? g_frame->Textures().Width(id) : 0;
}

static int HostGetTextureHeight(int id)
{
    return g_frame ? g_frame->Textures().Height(id) : 0;
}

static int HostGetTextureCount()
{
    return g_frame ? g_frame->Textures().Count() : 0;
}

// Вперёд: определение ниже, в блоке path-утилит.
static std::string DirectoryOf(const std::string& path);

// Скрипт: int LoadAtlasNamed(string name, string path, int tileSize) —
// загружает PNG-атлас в живую TextureTable с первого свободного блока ID;
// возвращает startId (0 при ошибке). Атласы картриджа и скрипта живут в
// одной таблице всю сессию хоста (hot-reload отсутствует).
static int HostLoadAtlasNamed(const std::string& name, const std::string& path,
                              int tileSize)
{
    if (!g_frame)
        return 0;
    if (name.empty()) {
        LogHostError("LoadAtlasNamed: empty name");
        return 0;
    }
    if (g_atlasNames.count(name)) {
        LogHostError("LoadAtlasNamed: atlas '%s' is already loaded", name.c_str());
        return 0;
    }
    if (tileSize != 8 && tileSize != 16 && tileSize != 32 && tileSize != 64) {
        LogHostError("LoadAtlasNamed: tileSize must be 8/16/32/64, got %d", tileSize);
        return 0;
    }
    const std::string full = ResolveAtlasPath(DirectoryOf(g_tsrcPath), path);
    // VFS (шаг 5c-7): PNG читается в память — диск или .tsol.
    std::vector<uint8_t> bytes;
    std::string readError;
    if (!vfs::ReadFileBytes(full, bytes, readError)) {
        LogHostError("LoadAtlasNamed: cannot read '%s': %s", full.c_str(),
                     readError.c_str());
        return 0;
    }
    int w = 0, h = 0, comp = 0;
    if (!stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()),
                               &w, &h, &comp)) {
        LogHostError("LoadAtlasNamed: cannot read '%s'", full.c_str());
        return 0;
    }
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 ||
        w % tileSize != 0 || h % tileSize != 0) {
        LogHostError("LoadAtlasNamed: bad atlas size %dx%d for tile %d", w, h, tileSize);
        return 0;
    }
    const int count = (w / tileSize) * (h / tileSize);
    TextureTable& table = g_frame->Textures();
    int start = -1;
    for (int s = 1; s + count - 1 <= TextureTable::kMaxId; ++s) {
        bool free = true;
        for (int i = s; i < s + count; ++i) {
            if (table.IsSet(i)) {
                free = false;
                break;
            }
        }
        if (free) {
            start = s;
            break;
        }
    }
    if (start < 0) {
        LogHostError("LoadAtlasNamed: no room for %d tiles in ids 1..255", count);
        return 0;
    }
    if (!table.LoadAtlasFromMemory(bytes.data(), static_cast<int>(bytes.size()),
                                   tileSize, start)) {
        LogHostError("LoadAtlasNamed: load failed: %s", table.LastError().c_str());
        return 0;
    }
    g_atlasNames[name] = {start, count};
    return start;
}

// Скрипт: int AtlasTile(string name, int tile) — глобальный ID тайла
// (1-based) именованного атласа; 0, если атлас/тайл не существует.
static int HostAtlasTile(const std::string& name, int tile)
{
    const auto it = g_atlasNames.find(name);
    if (it == g_atlasNames.end())
        return 0;
    if (tile < 1 || tile > it->second.second)
        return 0;
    return it->second.first + (tile - 1);
}

// Динамическая смена тайлов окружения (циклы атласа в скрипте): все клетки
// карты с At != 0 -> texId; непустые ячейки сеток floors/ceilings -> texId.
// false — хост без активного мира или сетка пуста.
static bool HostSetWallTileEverywhere(int texId)
{
    if (!g_host)
        return false;
    return g_host->SetWallTileEverywhere((uint8_t)texId);
}

static bool HostSetFloorTileEverywhere(int texId)
{
    if (!g_host)
        return false;
    return g_host->SetFloorTileEverywhere((uint8_t)texId);
}

static bool HostSetCeilingTileEverywhere(int texId)
{
    if (!g_host)
        return false;
    return g_host->SetCeilingTileEverywhere((uint8_t)texId);
}

// Отдельные ячейки окружения (бассейны воды/лавы и т.п.). Передача 0 =
// очистить ячейку (пол/потолок — default цвет; стена — удалить, клетка
// станет проходимой). false — вне карты или сетка пуста.
static bool HostSetWallCell(int cx, int cy, int texId)
{
    if (!g_host)
        return false;
    return g_host->SetWallCell(cx, cy, (uint8_t)texId);
}

static bool HostSetFloorCell(int cx, int cy, int texId)
{
    if (!g_host)
        return false;
    return g_host->SetFloorCell(cx, cy, (uint8_t)texId);
}

static bool HostSetCeilingCell(int cx, int cy, int texId)
{
    if (!g_host)
        return false;
    return g_host->SetCeilingCell(cx, cy, (uint8_t)texId);
}

// Движение игрока для рейкастера. Рисовать скрипту нельзя:
// 320x200x60 = 3.8 млн пикселей/сек из VM захлебнёт движок —
// весь рейкастер рисуется в C++ (FrameRenderer::RenderWorld).
//
// Коллизии (TDD §8.4): игрок — круг радиуса 0.25 против стен и закрытых
// дверей (EntityStore::CellPassable). Движение ось-за-осью со слайдом:
// сначала X, потом Y — у стены сдвиг по второй оси всё равно работает.
// g_host (определён выше) указывает на живой хост (Map()); ставится в
// Init, чистится в Shutdown — до Init/после Shutdown движения нет.

static constexpr float kPlayerRadius = 0.25f;

// Хранилище сущностей (глобальное, как g_player): коллизии игрока и API
// скрипта работают через него.
static EntityStore g_entities;

static bool PlayerBlocked(const PlayerState& p, const WorldMap& map,
                          const EntityStore& store)
{
    const int x0 = (int)std::floorf(p.x - kPlayerRadius);
    const int x1 = (int)std::floorf(p.x + kPlayerRadius);
    const int y0 = (int)std::floorf(p.y - kPlayerRadius);
    const int y1 = (int)std::floorf(p.y + kPlayerRadius);
    for (int cy = y0; cy <= y1; ++cy)
        for (int cx = x0; cx <= x1; ++cx)
            if (!store.CellPassable(map, cx, cy))
                return true;
    return false;
}

static void HostMoveAxis(float dx, float dy)
{
    if (!g_host || dx == 0.0f && dy == 0.0f)
        return;
    const WorldMap& map = g_host->Map();
    PlayerState next = g_player;
    if (!PlayerBlocked({next.x + dx, next.y, next.angle}, map, g_entities))
        next.x += dx;
    if (!PlayerBlocked({next.x, next.y + dy, next.angle}, map, g_entities))
        next.y += dy;
    g_player = next;
}

static void HostMoveForward(float distance)
{
    HostMoveAxis(std::cosf(g_player.angle) * distance,
                 std::sinf(g_player.angle) * distance);
}

static void HostMoveBackward(float distance)
{
    HostMoveAxis(-std::cosf(g_player.angle) * distance,
                 -std::sinf(g_player.angle) * distance);
}

// Поворот с нормализацией угла в [0, 2*pi) (fmodf) — угол не растёт
// бесконечно.
static void HostRotate(float deltaAngle)
{
    Rotate(g_player, deltaAngle);
}

// bool TryMovePlayer(float dx, float dy) — движение игрока с коллизиями
// (те же правила, что MoveForward/MoveBackward: круг радиуса 0.25 против
// стен/закрытых дверей/твёрдых сущностей, слайд X-затем-Y). true, только
// если игрок реально сдвинулся хотя бы по одной оси; (0, 0) или полная
// блокировка -> false.
static bool HostTryMovePlayer(float dx, float dy)
{
    if (!g_host || (dx == 0.0f && dy == 0.0f))
        return false;
    const WorldMap& map = g_host->Map();
    const PlayerState before = g_player;
    HostMoveAxis(dx, dy);
    return g_player.x != before.x || g_player.y != before.y;
}

// ---------------------------------------------------------------------------
// Сущности (TDD §8.4): API скрипта поверх EntityStore (entities.h).
// Скрипт меняет сущности только через эти функции. Неизвестный
// тип/лимит — 0 + лог; неверный id — тихий no-op (как у SetWallTexture).
// ---------------------------------------------------------------------------

// int SpawnEntity(string type, float x, float y)
// Phase 5c-3: тип — любое валидное имя (IsValidEntityTypeName);
// custom-тип принимается с предупреждением (health = 0).
static int HostSpawnEntity(const std::string& type, float x, float y)
{
    const int id = g_entities.Spawn(type, x, y);
    if (id == 0)
        LogHostError("SpawnEntity('%s', %.2f, %.2f) failed "
                      "(invalid type name or limit %d)",
                      type.c_str(), x, y, EntityStore::kMaxEntities);
    return id;
}

// void SetEntityPos(int id, float x, float y)
static void HostSetEntityPos(int id, float x, float y)
{
    g_entities.SetPos(id, x, y);
}

// void GetEntityPos(int id, out float x, out float y)
static void HostGetEntityPos(int id, float& outX, float& outY)
{
    if (!g_entities.GetPos(id, outX, outY)) {
        outX = 0.0f;
        outY = 0.0f;
    }
}

// void SetEntityHealth(int id, int hp)
static void HostSetEntityHealth(int id, int hp)
{
    g_entities.SetHealth(id, hp);
}

// int GetEntityHealth(int id) — -1, если сущности нет; 0 — живая сущность
// без HP.
static int HostGetEntityHealth(int id)
{
    return g_entities.GetHealth(id);
}

// void RemoveEntity(int id)
static void HostRemoveEntity(int id)
{
    g_entities.Remove(id);
}

// Двери (TDD §8.4): state 0..1 (0 = закрыта, 1 = открыта), locked.
// Закрытая дверь блокирует коллизии игрока и DDA рейкастера.
// void SetEntityDoorState(int id, float state)
static void HostSetEntityDoorState(int id, float state)
{
    g_entities.SetDoorState(id, state);
}

// float GetEntityDoorState(int id) — -1, если сущности нет; 0..1 —
// состояние двери.
static float HostGetEntityDoorState(int id)
{
    return g_entities.GetDoorState(id);
}

// void SetEntityDoorLocked(int id, bool locked)
static void HostSetEntityDoorLocked(int id, bool locked)
{
    g_entities.SetDoorLocked(id, locked);
}

// bool IsEntityDoorLocked(int id)
static bool HostIsEntityDoorLocked(int id)
{
    return g_entities.GetDoorLocked(id);
}

// void GetPlayerPos(float &out x, float &out y) — позиция игрока для
// скрипта (проверки «рядом с сущностью», подбор ключа и т.п.).
static void HostGetPlayerPos(float& outX, float& outY)
{
    outX = g_player.x;
    outY = g_player.y;
}

// Convenience по клетке (TDD §8.5): ищет door-сущность с центром в
// клетке (cx, cy). Нет двери — 0 / тихий no-op.
static const Entity* DoorInCell(const EntityStore& store, int cx, int cy)
{
    for (const Entity& e : store.All())
        if (e.type == "door" &&
            (int)std::floorf(e.x) == cx && (int)std::floorf(e.y) == cy)
            return &e;
    return nullptr;
}

// float GetDoorState(int x, int y) — -1, если в клетке нет двери; 0..1 —
// состояние двери.
static float HostGetDoorState(int x, int y)
{
    const Entity* d = DoorInCell(g_entities, x, y);
    return d ? g_entities.GetDoorState(d->id) : -1.0f;
}

// void SetDoorState(int x, int y, float state)
static void HostSetDoorState(int x, int y, float state)
{
    const Entity* d = DoorInCell(g_entities, x, y);
    if (d)
        g_entities.SetDoorState(d->id, state);
}

// ---------------------------------------------------------------------------
// Phase 5c-3: перечисление сущностей, их движение, параметры, solid,
// спрайты, запросы мира (world_query.{h,cpp}) и прямой доступ к углу/
// позиции игрока. Карта нужна для TryMove/IsWallAt/IsCellPassable/
// CastRay/HasLineOfSight — до Init/после Shutdown её нет (g_host == null).
// ---------------------------------------------------------------------------

// bool EntityExists(int id)
static bool HostEntityExists(int id)
{
    return g_entities.EntityExists(id);
}

// int EntityCount()
static int HostEntityCount()
{
    return (int)g_entities.Count();
}

// int EntityIdAt(int index) — 0, если индекс вне 0..Count()-1.
static int HostEntityIdAt(int index)
{
    const Entity* e = g_entities.At(index);
    return e ? e->id : 0;
}

// string GetEntityType(int id) — "" , если сущности нет.
static std::string HostGetEntityType(int id)
{
    const Entity* e = g_entities.Get(id);
    return e ? e->type : std::string();
}

// bool TryMoveEntity(int id, float dx, float dy) — по осям X, затем Y
// (скольжение у стены); дверь не двигается; радиус 0.25 по умолчанию.
static bool HostTryMoveEntity(int id, float dx, float dy)
{
    if (!g_host)
        return false;
    return g_entities.TryMove(g_host->Map(), id, dx, dy);
}

// float GetEntityParam(int id, int index) — 0, если нет сущности/параметра.
static float HostGetEntityParam(int id, int index)
{
    return g_entities.GetParam(id, index);
}

// void SetEntityParam(int id, int index, float value)
static void HostSetEntityParam(int id, int index, float value)
{
    g_entities.SetParam(id, index, value);
}

// void SetEntityBlocking(int id, bool solid)
static void HostSetEntityBlocking(int id, bool solid)
{
    g_entities.SetBlocking(id, solid);
}

// bool IsEntityBlocking(int id)
static bool HostIsEntityBlocking(int id)
{
    return g_entities.IsBlocking(id);
}

// void SetEntitySprite(int id, int textureId)
static void HostSetEntitySprite(int id, int textureId)
{
    g_entities.SetSprite(id, textureId);
}

// void SetEntityTint(int id, int r, int g, int b, float strength) — tint
// спрайта сущности (статусы: заморозка/яд/огонь, вспышки урона);
// strength = 0 — выключен. Нет сущности — тихо игнорируется.
static void HostSetEntityTint(int id, int r, int g, int b, float strength)
{
    const uint32_t tint = (uint32_t)((r & 0xFF) << 16) |
                          (uint32_t)((g & 0xFF) << 8) | (uint32_t)(b & 0xFF);
    g_entities.SetTint(id, tint, strength);
}

// void SetEntityFade(int id, float k) — fade спрайта сущности 0..1
// (1 = полностью непрозрачен): непрозрачные пиксели смешиваются с фоном
// по эффективной альфе = 255 * k. Нет сущности — тихо игнорируется.
static void HostSetEntityFade(int id, float k)
{
    g_entities.SetFade(id, k);
}

// void SetEntitySpriteFlip(int id, bool flip) — горизонтальное
// зеркалирование спрайта сущности (для «другого бока» анимации врага
// вместо отдельного набора спрайтов). Комбинируется с автоматическим
// зеркалом face static-x/static-y («вид с за») по XOR. Нет сущности —
// тихо игнорируется.
static void HostSetEntitySpriteFlip(int id, bool flip)
{
    g_entities.SetSpriteFlip(id, flip);
}

// bool GetEntitySpriteFlip(int id)
static bool HostGetEntitySpriteFlip(int id)
{
    return g_entities.GetSpriteFlip(id);
}

// int NearestEntity(const string &in type, float x, float y, float maxDist)
static int HostNearestEntity(const std::string& type, float x, float y,
                              float maxDist)
{
    return g_entities.Nearest(type, x, y, maxDist);
}

// array<int>@ NearestEntities(const string &in type, float x, float y,
// float maxDist) — все сущности типа type в пределах maxDist, отсортированы
// по возрастанию расстояния (равные — по меньшему id). Пустой массив, если
// таких нет. Граница maxDist включена (как в NearestEntity).
// array<T> — референцируемый объект (addon scriptarray): host-функция
// возвращает CScriptArray* (handle), refCount уже учтён конструктором.
static CScriptArray* HostNearestEntities(const std::string& type,
                                         float x, float y, float maxDist)
{
    // Не const: SetValue(i, void*) принимает адрес элемента без квалификатора.
    std::vector<int> ids = g_entities.NearestIds(type, x, y, maxDist);
    asIScriptContext* ctx = asGetActiveContext();
    if (!ctx)
        return nullptr;
    asIScriptEngine* engine = ctx->GetEngine();
    asITypeInfo* t = engine->GetTypeInfoByDecl("array<int>");
    CScriptArray* arr = CScriptArray::Create(t, (asUINT)ids.size());
    for (asUINT i = 0; i < (asUINT)ids.size(); ++i)
        arr->SetValue(i, &ids[i]);
    return arr;
}

// bool IsWallAt(int cx, int cy) — стена карты, выход за карту или закрытая
// дверь (state < 0.5); solid-сущность стеной НЕ является.
static bool HostIsWallAt(int cx, int cy)
{
    if (!g_host)
        return true;
    return world_query::IsWallAt(g_host->Map(), g_entities, cx, cy);
}

// bool IsCellPassable(int cx, int cy) — карта + закрытые двери + solid.
static bool HostIsCellPassable(int cx, int cy)
{
    if (!g_host)
        return false;
    return g_entities.CellPassable(g_host->Map(), cx, cy);
}

// float CastRay(float x, float y, float angle, float maxDist) — расстояние
// до стены (включая закрытую дверь); maxDist, если стены нет.
static float HostCastRay(float x, float y, float angle, float maxDist)
{
    if (!g_host)
        return 0.0f;
    return world_query::CastRayWall(g_host->Map(), g_entities, x, y, angle,
                                    maxDist);
}

// bool CastRayHit(float x, float y, float angle, float maxDist,
//                 float &out dist, int &out cx, int &out cy,
//                 int &out side, float &out wallX) — точка попадания луча:
// расстояние до стены, клетка стены (cx, cy), сторона грани (0 —
// перпендикулярна оси X, 1 — оси Y) и положение вдоль грани [0, 1).
// false — стены нет в пределах maxDist (или луч стартует внутри стены).
static bool HostCastRayHit(float x, float y, float angle, float maxDist,
                           float& outDist, int& outCx, int& outCy,
                           int& outSide, float& outWallX)
{
    if (!g_host)
        return false;
    return world_query::CastRayHit(g_host->Map(), g_entities, x, y, angle,
                                   maxDist, outDist, outCx, outCy, outSide,
                                   outWallX);
}

// bool HasLineOfSight(float x1, float y1, float x2, float y2)
static bool HostHasLineOfSight(float x1, float y1, float x2, float y2)
{
    if (!g_host)
        return false;
    return world_query::HasLineOfSight(g_host->Map(), g_entities, x1, y1,
                                       x2, y2);
}

// void SetPlayerPos(float x, float y)
static void HostSetPlayerPos(float x, float y)
{
    g_player.x = x;
    g_player.y = y;
}

// float GetPlayerAngle()
static float HostGetPlayerAngle()
{
    return g_player.angle;
}

// void SetPlayerAngle(float angle) — нормализация в [0, 2*pi).
static void HostSetPlayerAngle(float angle)
{
    constexpr float kTwoPi = 6.283185307179586f;
    g_player.angle = std::fmodf(angle, kTwoPi);
    if (g_player.angle < 0.0f)
        g_player.angle += kTwoPi;
}

// Логические кнопки и тайлы как глобальные константы скрипта.
// RegisterGlobalProperty() берёт адрес переменной (2.38: 2 аргумента).
// Переменные не-const на уровне C++ (иначе const int* не превратится в void*),
// но в скрипте они регистрируются как "const int" — менять их нельзя.
static int kBtnLeft   = BTN_LEFT;
static int kBtnRight  = BTN_RIGHT;
static int kBtnUp     = BTN_UP;
static int kBtnDown   = BTN_DOWN;
static int kBtnA      = BTN_A;
static int kBtnB      = BTN_B;
static int kBtnStart  = BTN_START;
static int kBtnSelect = BTN_SELECT;
// Шаг 5c-6b: полный набор RetroPad.
static int kBtnX      = BTN_X;
static int kBtnY      = BTN_Y;
static int kBtnL1     = BTN_L1;
static int kBtnR1     = BTN_R1;
static int kTileBrick01 = TILE_BRICK01;
static int kTileBrick02 = TILE_BRICK02;
static int kTileBrick03 = TILE_BRICK03;
static int kTileBrick04 = TILE_BRICK04;
static int kTileBrick05 = TILE_BRICK05;
static int kTileBrick06 = TILE_BRICK06;
static int kTileBrick07 = TILE_BRICK07;
static int kTileBrick08 = TILE_BRICK08;

// Шаг 6a (TDD §9): волны и ноты как константы скрипта.
// Значения — MIDI (C4 = 60); диезы (#/s) и бемоли (b) — энгармонические
// пары (Cs == Db и т.д.), чтобы '#' не конфликтовал с именем функции.
static int kWaveSquare   = WAVE_SQUARE;
static int kWaveTriangle = WAVE_TRIANGLE;
static int kWaveSaw      = WAVE_SAW;
static int kWaveSine     = WAVE_SINE;
static int kWaveNoise    = WAVE_NOISE;

static const char* const kNoteNames[17] = {
    "C", "Cs", "Db", "D", "Ds", "Eb", "E", "F", "Fs", "Gb", "G", "Gs",
    "Ab", "A", "As", "Bb", "B"
};
static const int kNoteSemis[17] = {
    0, 1, 1, 2, 3, 3, 4, 5, 6, 6, 7, 8, 8, 9, 10, 10, 11
};
static int kNoteConsts[9][17];
struct NoteConstInit
{
    NoteConstInit()
    {
        for (int oct = 0; oct <= 8; ++oct)
            for (int i = 0; i < 17; ++i)
                kNoteConsts[oct][i] = 12 * oct + kNoteSemis[i];
    }
} k_noteConstInit;

// ---------------------------------------------------------------------------
// MessageCallback: в WIP-сигнатуре callback получает asSMessageInfo*.
// Вывод в консоль и в as_log.txt (сырые байты — кодировка консоли не важна).
// ---------------------------------------------------------------------------
static void MessageCallback(asSMessageInfo* msg)
{
    if (!msg)
        return;
    const char* level = "INFO";
    switch (msg->type) {
        case asMSGTYPE_ERROR:   level = "ERROR";   break;
        case asMSGTYPE_WARNING: level = "WARNING"; break;
        default:                level = "INFO";    break;
    }
    std::printf("[%s] %s (%s:%d:%d)\n", level,
                msg->message ? msg->message : "",
                msg->section ? msg->section : "<unknown>",
                msg->row, msg->col);
    if (g_logFile) {
        char buf[1024];
        std::snprintf(buf, sizeof(buf), "[%s] %s (%s:%d:%d)\n", level,
                      msg->message ? msg->message : "",
                      msg->section ? msg->section : "<unknown>",
                      msg->row, msg->col);
        g_logFile.write(buf, std::strlen(buf));
        g_logFile.flush();
    }
}

// ---------------------------------------------------------------------------
// Path-утилиты: каталог файла и проверка существования.
// ---------------------------------------------------------------------------
static std::string DirectoryOf(const std::string& path)
{
    const size_t slash = path.find_last_of("/\\");
    // Без каталоговой части — файл в CWD; "./" сохраняет семантику
    // конкатенации dir + file при ResolveAtlasPath.
    return (slash == std::string::npos) ? std::string("./") : path.substr(0, slash + 1);
}

// Путь к файлу уровня из __levels__: относительный от каталога main.tsrc,
// абсолютный (включая drive-квалифицированный) — как записан.
static std::string ResolveLevelPath(const std::string& baseDir,
                                    const std::string& file)
{
    if (!file.empty() && (file[0] == '/' || file[0] == '\\'))
        return file;
    if (file.size() >= 2 && file[1] == ':')
        return file;
    return baseDir + file;
}

// ---------------------------------------------------------------------------
// Песочница AngelScript (шаг 5c-7b, TDD §12.1)
// ---------------------------------------------------------------------------
// Все выделение памяти AngelScript (модуль, байткод, строки, массивы,
// объекты, VM-стек) идут через userAlloc/userFree — asSetGlobalMemoryFunctions
// заменяет их на глобальный пул фиксированного размера. Перебор пула ->
// nullptr -> VM-ошибка «Out of memory» (скриптовый exception), а не crash.
// Размер хранится в слове перед указателем (asFREEFUNC_t не знает size).
namespace {

constexpr size_t kSandboxPoolBytes = 4 * 1024 * 1024; // ~4 МБ на движок
size_t g_sandboxUsed = 0;

void* SandboxAlloc(size_t size)
{
    if (size == 0)
        return nullptr;
    if (g_sandboxUsed + size + sizeof(size_t) > kSandboxPoolBytes)
        return nullptr; // пул исчерпан: VM получит OOM-ошибку
    char* raw = static_cast<char*>(std::malloc(size + sizeof(size_t)));
    if (!raw)
        return nullptr;
    *reinterpret_cast<size_t*>(raw) = size;
    g_sandboxUsed += size + sizeof(size_t);
    return raw + sizeof(size_t);
}

void SandboxFree(void* p)
{
    if (!p)
        return;
    char* raw = static_cast<char*>(p) - sizeof(size_t);
    const size_t size = *reinterpret_cast<size_t*>(raw);
    std::free(raw);
    g_sandboxUsed -= size + sizeof(size_t);
}

// Line-callback: вызывается VM на каждой выполненной строке скрипта
// (включая вход в функцию и в каждом цикле — компилятор ставит
// asBC_SUSPEND) и после Execute(). Считает ticks; при превышении
// бюджета abortит контекст.
void SandboxLineCallback(void* ctx, void* state)
{
    SandboxBudget* budget = static_cast<SandboxBudget*>(state);
    if (++budget->ticks > budget->limit)
        static_cast<asIScriptContext*>(ctx)->Abort();
}

} // namespace

// ---------------------------------------------------------------------------
// ScriptEngineHost
// ---------------------------------------------------------------------------
// Выполнить функцию без аргументов (init/update-подобные) на переданном
// контексте. Бюджет инструкций сбрасывается перед Prepare; при
// asEXECUTION_ABORTED (перебор бюджета) — отдельная строка в лог.
// На ошибке контекст всё равно Unprepare() — его можно переиспользовать
// в следующих кадрах.
static bool ExecuteNoArgs(asIScriptContext* ctx, asIScriptFunction* fn,
                          const char* what, SandboxBudget* budget)
{
    if (!ctx || !fn)
        return false;
    if (budget)
        budget->ticks = 0;
    if (ctx->Prepare(fn) != 0)
        return false;
    const int result = ctx->Execute();
    ctx->Unprepare();
    if (result == asEXECUTION_ABORTED) {
        LogHostError("[sandbox] %s aborted: instruction budget exceeded", what);
        return false;
    }
    if (result != asEXECUTION_FINISHED) {
        LogHostError("[script] %s failed (execution result %d)", what, result);
        return false;
    }
    return true;
}

bool ScriptEngineHost::Init(const char* tsrcPath, FrameBuffer& frame)
{
    // До LoadInitial(): init() скрипта может двигать игрока (коллизии).
    g_host = this;
    g_frame = &frame;
    m_frame = &frame;
    m_tsrcPath = tsrcPath ? tsrcPath : "main.tsrc";
    g_tsrcPath = m_tsrcPath;
    g_logFile.open("as_log.txt", std::ios::binary | std::ios::trunc);

    // Песочница (5c-7b): глобальный пул памяти AngelScript ДО создания
    // движка (вызов process-global; повторный Init идемпотентен).
    asSetGlobalMemoryFunctions(SandboxAlloc, SandboxFree);

    m_engine = asCreateScriptEngine();
    if (!m_engine) {
        std::fprintf(stderr, "asCreateScriptEngine failed\n");
        return false;
    }
    // Песочница (5c-7b): VM-стек ограничен (переполнение — VM-ошибка, не
    // crash), небезопасные ссылки запрещены (default и так false —
    // фиксируем явно). JIT выключен по умолчанию: интерпретатор всегда
    // исполняет asBC_SUSPEND -> line-callback работает.
    m_engine->SetEngineProperty(asEP_MAX_STACK_SIZE,
                               static_cast<asQWORD>(1024 * 1024));
    // Лимит вложенных вызовов (в кадрах стека вызовов): без него при
    // исчерпании пула рост m_callStack молча не происходит, и
    // SetLengthNoAllocate пишет за пределы выделения. С лимитом глубокая
    // рекурсия — чистая VM-ошибка TXT_STACK_OVERFLOW.
    m_engine->SetEngineProperty(asEP_MAX_CALL_STACK_SIZE, 10000);
    m_engine->SetEngineProperty(asEP_ALLOW_UNSAFE_REFERENCES, 0);
    m_engine->SetMessageCallback(asFUNCTION(MessageCallback), 0, asCALL_CDECL);
    // string для SetWallTexture(id, string).
    RegisterStdString(m_engine);
    // Массивы (int[], string[]): в AngelScript 2.38 это НЕ встроенный тип —
    // шаблон array<T> регистрирует addon scriptarray; RegisterDefaultArrayType
    // включает синтаксис T[]. Без этого array<string> (getKeys словаря)
    // не парсится и вся конфигурация движка ломается.
    RegisterScriptArray(m_engine, true);
    // Dictionary<string, int> (addon): строковый ключ — требует зарегистрированный
    // string-тип (RegisterStdString выше) и тип array<string> (выше).
    RegisterScriptDictionary(m_engine);
    // Математика (Phase 5c-3): sin/cos/tan/abs/sqrt/pow/atan2/asin/acos/
    // ceil/floor и т.д. из стандартного addon'а AngelScript.
    RegisterScriptMath(m_engine);
    TS_REGISTER_GLOBAL("void SetPixel(int, int, uint)", HostSetPixel);
    // Ввод: логические кнопки, а не сканкоды backend'а.
    TS_REGISTER_GLOBAL("bool IsButtonDown(int)", HostIsButtonDown);
    // Нажатие (rising edge) за кадр: true только в первый кадр удержания.
    TS_REGISTER_GLOBAL("bool IsButtonPressed(int)", HostIsButtonPressed);
    TS_REGISTER_GLOBAL("bool IsAnyButtonPressed()", HostIsAnyButtonPressed);
    // Уровни (Phase 5c-4): переход без пересборки модуля.
    TS_REGISTER_GLOBAL("bool LoadLevel(const string &in)", HostLoadLevel);
    TS_REGISTER_GLOBAL("string GetLevelName()", HostGetLevelName);
    TS_REGISTER_GLOBAL("int GetLevelGeneration()", HostGetLevelGeneration);
    m_engine->RegisterGlobalProperty("const int BTN_LEFT",   &kBtnLeft);
    m_engine->RegisterGlobalProperty("const int BTN_RIGHT",  &kBtnRight);
    m_engine->RegisterGlobalProperty("const int BTN_UP",     &kBtnUp);
    m_engine->RegisterGlobalProperty("const int BTN_DOWN",   &kBtnDown);
    m_engine->RegisterGlobalProperty("const int BTN_A",      &kBtnA);
    m_engine->RegisterGlobalProperty("const int BTN_B",      &kBtnB);
    m_engine->RegisterGlobalProperty("const int BTN_START",  &kBtnStart);
    m_engine->RegisterGlobalProperty("const int BTN_SELECT", &kBtnSelect);
    m_engine->RegisterGlobalProperty("const int BTN_X",      &kBtnX);
    m_engine->RegisterGlobalProperty("const int BTN_Y",      &kBtnY);
    m_engine->RegisterGlobalProperty("const int BTN_L1",     &kBtnL1);
    m_engine->RegisterGlobalProperty("const int BTN_R1",     &kBtnR1);
    // Отрисовка текстур по ID.
    TS_REGISTER_GLOBAL("void DrawSprite(int, int, int)", HostDrawSprite);
    // HUD (TDD §3.3): текст/прямоугольники/битмапы/масштабные спрайты,
    // палитра Sweetie16, Print и флаг мини-карты.
    TS_REGISTER_GLOBAL("void DrawText(const string &in, int, int, uint)", HostDrawText);
    TS_REGISTER_GLOBAL("void DrawTextScaled(const string &in, int, int, int, uint)", HostDrawTextScaled);
    TS_REGISTER_GLOBAL("int TextWidth(const string &in, int)", HostTextWidth);
    TS_REGISTER_GLOBAL("int TextHeight(int)", HostTextHeight);
    TS_REGISTER_GLOBAL("void DrawRect(int, int, int, int, uint)", HostDrawRect);
    TS_REGISTER_GLOBAL("void DrawBitmap(const string &in, int, int, uint)", HostDrawBitmap);
    TS_REGISTER_GLOBAL("void DrawSpriteScaled(int, int, int, int)", HostDrawSpriteScaled);
    TS_REGISTER_GLOBAL("uint PaletteColor(int)", HostPaletteColor);
    TS_REGISTER_GLOBAL("void Print(const string &in)", HostPrint);
    TS_REGISTER_GLOBAL("void SetMinimap(bool)", HostSetMinimap);
    // Текстуры (TDD §8.3): ASCII 16x16/32x32 в единую TextureTable.
    TS_REGISTER_GLOBAL("void SetWallTexture(int, const string &in)", HostSetWallTexture);
    TS_REGISTER_GLOBAL("int GetTextureWidth(int)", HostGetTextureWidth);
    TS_REGISTER_GLOBAL("int GetTextureHeight(int)", HostGetTextureHeight);
    TS_REGISTER_GLOBAL("int GetTextureCount()", HostGetTextureCount);
    // Именованные атласы (TDD §5.6).
    TS_REGISTER_GLOBAL(
        "int LoadAtlasNamed(const string &in, const string &in, int)", HostLoadAtlasNamed);
    TS_REGISTER_GLOBAL("int AtlasTile(const string &in, int)", HostAtlasTile);
    // Динамическая смена тайлов окружения (циклы атласа в скрипте).
    TS_REGISTER_GLOBAL("bool SetWallTileEverywhere(int)", HostSetWallTileEverywhere);
    TS_REGISTER_GLOBAL("bool SetFloorTileEverywhere(int)", HostSetFloorTileEverywhere);
    TS_REGISTER_GLOBAL("bool SetCeilingTileEverywhere(int)", HostSetCeilingTileEverywhere);
    // Отдельные ячейки окружения (бассейны воды/лавы и т.п.).
    TS_REGISTER_GLOBAL("bool SetWallCell(int, int, int)", HostSetWallCell);
    TS_REGISTER_GLOBAL("bool SetFloorCell(int, int, int)", HostSetFloorCell);
    TS_REGISTER_GLOBAL("bool SetCeilingCell(int, int, int)", HostSetCeilingCell);
    // Движение игрока (рейкастер): состояние в C++, скрипт только двигает.
    TS_REGISTER_GLOBAL("void MoveForward(float)", HostMoveForward);
    TS_REGISTER_GLOBAL("void MoveBackward(float)", HostMoveBackward);
    TS_REGISTER_GLOBAL("void Rotate(float)", HostRotate);
    // Движение с коллизиями по заданному смещению (true — сдвинулся).
    TS_REGISTER_GLOBAL("bool TryMovePlayer(float, float)", HostTryMovePlayer);
    // Сущности (TDD §8.4).
    TS_REGISTER_GLOBAL("int SpawnEntity(const string &in, float, float)", HostSpawnEntity);
    TS_REGISTER_GLOBAL("void SetEntityPos(int, float, float)", HostSetEntityPos);
    // AngelScript 2.38: out-параметр — ссылка с маркером &out (как в SDK:
    // "uint &out byteCount"), голое "out float" — asINVALID_DECLARATION.
    TS_REGISTER_GLOBAL("void GetEntityPos(int, float &out x, float &out y)", HostGetEntityPos);
    TS_REGISTER_GLOBAL("void SetEntityHealth(int, int)", HostSetEntityHealth);
    TS_REGISTER_GLOBAL("int GetEntityHealth(int)", HostGetEntityHealth);
    TS_REGISTER_GLOBAL("void RemoveEntity(int)", HostRemoveEntity);
    // Двери (TDD §8.4): состояние/замок + позиция игрока для скрипта.
    TS_REGISTER_GLOBAL("void SetEntityDoorState(int, float)", HostSetEntityDoorState);
    TS_REGISTER_GLOBAL("float GetEntityDoorState(int)", HostGetEntityDoorState);
    TS_REGISTER_GLOBAL("void SetEntityDoorLocked(int, bool)", HostSetEntityDoorLocked);
    TS_REGISTER_GLOBAL("bool IsEntityDoorLocked(int)", HostIsEntityDoorLocked);
    TS_REGISTER_GLOBAL("void GetPlayerPos(float &out x, float &out y)", HostGetPlayerPos);
    TS_REGISTER_GLOBAL("float GetDoorState(int, int)", HostGetDoorState);
    TS_REGISTER_GLOBAL("void SetDoorState(int, int, float)", HostSetDoorState);
    // Phase 5c-3: перечисление/движение сущностей, параметры, solid,
    // спрайты, запросы мира, прямой доступ к игроку.
    TS_REGISTER_GLOBAL("bool EntityExists(int)", HostEntityExists);
    TS_REGISTER_GLOBAL("int EntityCount()", HostEntityCount);
    TS_REGISTER_GLOBAL("int EntityIdAt(int)", HostEntityIdAt);
    TS_REGISTER_GLOBAL("string GetEntityType(int)", HostGetEntityType);
    TS_REGISTER_GLOBAL("bool TryMoveEntity(int, float, float)", HostTryMoveEntity);
    TS_REGISTER_GLOBAL("float GetEntityParam(int, int)", HostGetEntityParam);
    TS_REGISTER_GLOBAL("void SetEntityParam(int, int, float)", HostSetEntityParam);
    TS_REGISTER_GLOBAL("void SetEntityBlocking(int, bool)", HostSetEntityBlocking);
    TS_REGISTER_GLOBAL("bool IsEntityBlocking(int)", HostIsEntityBlocking);
    TS_REGISTER_GLOBAL("void SetEntitySprite(int, int)", HostSetEntitySprite);
    TS_REGISTER_GLOBAL(
        "int NearestEntity(const string &in, float, float, float)", HostNearestEntity);
    // array<int>@ — возвращаемый handle массива (addon scriptarray,
    // зарегистрирован в Init): все подходящие сущности, отсортированные
    // по расстоянию. В скрипте: int[] ids = NearestEntities(...).
    TS_REGISTER_GLOBAL(
        "array<int>@ NearestEntities(const string &in, float, float, float)", HostNearestEntities);
    TS_REGISTER_GLOBAL("bool IsWallAt(int, int)", HostIsWallAt);
    TS_REGISTER_GLOBAL("bool IsCellPassable(int, int)", HostIsCellPassable);
    TS_REGISTER_GLOBAL("float CastRay(float, float, float, float)", HostCastRay);
    TS_REGISTER_GLOBAL(
        "bool CastRayHit(float, float, float, float, float &out dist, int &out cx, int &out cy, int &out side, float &out wallX)", HostCastRayHit);
    TS_REGISTER_GLOBAL(
        "bool HasLineOfSight(float, float, float, float)", HostHasLineOfSight);
    TS_REGISTER_GLOBAL("void SetPlayerPos(float, float)", HostSetPlayerPos);
    TS_REGISTER_GLOBAL("float GetPlayerAngle()", HostGetPlayerAngle);
    TS_REGISTER_GLOBAL("void SetPlayerAngle(float)", HostSetPlayerAngle);
    m_engine->RegisterGlobalProperty("const int TILE_BRICK01", &kTileBrick01);
    m_engine->RegisterGlobalProperty("const int TILE_BRICK02", &kTileBrick02);
    m_engine->RegisterGlobalProperty("const int TILE_BRICK03", &kTileBrick03);
    m_engine->RegisterGlobalProperty("const int TILE_BRICK04", &kTileBrick04);
    m_engine->RegisterGlobalProperty("const int TILE_BRICK05", &kTileBrick05);
    m_engine->RegisterGlobalProperty("const int TILE_BRICK06", &kTileBrick06);
    m_engine->RegisterGlobalProperty("const int TILE_BRICK07", &kTileBrick07);
    m_engine->RegisterGlobalProperty("const int TILE_BRICK08", &kTileBrick08);

    // Шаг 5c-6c: визуальные эффекты (TDD §8.7). Скрипт анимирует fade/
    // затухание сам (SetScreenTint с уменьшающимся alpha, SetFog с
    // уменьшающимся maxDist и т.п.).
    TS_REGISTER_GLOBAL("void SetFog(int, float)", HostSetFog);
    TS_REGISTER_GLOBAL("void SetTopLight(float)", HostSetTopLight);
    TS_REGISTER_GLOBAL("void SetVignette(float)", HostSetVignette);
    TS_REGISTER_GLOBAL(
        "void SetScreenTint(int, int, int, float)", HostSetScreenTint);
    TS_REGISTER_GLOBAL("void AddScreenShake(float)", HostAddScreenShake);
    TS_REGISTER_GLOBAL(
        "void SetEntityTint(int, int, int, int, float)", HostSetEntityTint);
    TS_REGISTER_GLOBAL("void SetEntityFade(int, float)", HostSetEntityFade);
    TS_REGISTER_GLOBAL("void SetEntitySpriteFlip(int, bool)", HostSetEntitySpriteFlip);
    TS_REGISTER_GLOBAL("bool GetEntitySpriteFlip(int)", HostGetEntitySpriteFlip);

    // Шаг 6a: звук (TDD §9).
    TS_REGISTER_GLOBAL(
        "int Instrument(int, float, float, float, float)", HostInstrument);
    TS_REGISTER_GLOBAL(
        "int Note(int, int, float)", HostNote);
    TS_REGISTER_GLOBAL(
        "int Hit(int, float, float, float)", HostHit);
    TS_REGISTER_GLOBAL(
        "void PlaySound(int)", HostPlaySound);
    TS_REGISTER_GLOBAL(
        "bool PlayMusic(const string &in)", HostPlayMusic);
    TS_REGISTER_GLOBAL(
        "void StopMusic()", HostStopMusic);
    TS_REGISTER_GLOBAL(
        "void SetMusicTempo(float)", HostSetMusicTempo);
    TS_REGISTER_GLOBAL(
        "void SetMasterVolume(float)", HostSetMasterVolume);
    TS_REGISTER_GLOBAL("void SetMusicVolume(float)", HostSetMusicVolume);
    TS_REGISTER_GLOBAL("float GetMusicVolume()", HostGetMusicVolume);
    TS_REGISTER_GLOBAL("void SetSfxVolume(float)", HostSetSfxVolume);
    TS_REGISTER_GLOBAL("float GetSfxVolume()", HostGetSfxVolume);
    m_engine->RegisterGlobalProperty("const int WAVE_SQUARE",   &kWaveSquare);
    m_engine->RegisterGlobalProperty("const int WAVE_TRIANGLE", &kWaveTriangle);
    m_engine->RegisterGlobalProperty("const int WAVE_SAW",      &kWaveSaw);
    m_engine->RegisterGlobalProperty("const int WAVE_SINE",     &kWaveSine);
    m_engine->RegisterGlobalProperty("const int WAVE_NOISE",    &kWaveNoise);
    for (int oct = 0; oct <= 8; ++oct) {
        for (int i = 0; i < 17; ++i) {
            std::string decl =
                std::string("const int ") + kNoteNames[i] +
                static_cast<char>('0' + oct);
            m_engine->RegisterGlobalProperty(decl.c_str(),
                                            &kNoteConsts[oct][i]);
        }
    }

    // Контекст создаём один раз; между кадрами только Unprepare().
    m_context = m_engine->CreateContext();
    if (!m_context) {
        std::fprintf(stderr, "CreateContext failed\n");
        m_engine->ShutDownAndRelease();
        m_engine = nullptr;
        return false;
    }

    // onLevelLoaded() (Phase 5c-6a) выполняется в СВОЁМ контексте: LoadLevel
    // может вызвать скрипт из update()/init(), где m_context уже занят
    // (Prepare занятого контекста падает). Глобалы модуля общие.
    m_hookCtx = m_engine->CreateContext();
    if (!m_hookCtx) {
        std::fprintf(stderr, "CreateContext (hook) failed\n");
        m_context->Release();
        m_context = nullptr;
        m_engine->ShutDownAndRelease();
        m_engine = nullptr;
        return false;
    }

    // Песочница (5c-7b): line-callback с бюджетом на обоих контекстах.
    // obj — указатель на SandboxBudget хоста (живёт до Shutdown).
    m_context->SetLineCallback(asFUNCTION(SandboxLineCallback),
                              &m_budget, asCALL_CDECL);
    m_hookCtx->SetLineCallback(asFUNCTION(SandboxLineCallback),
                              &m_hookBudget, asCALL_CDECL);

    // Первый разбор/билд. Если не удался — работаем с демо-картой;
    // исправленный main.tsrc подхватится при следующем запуске
    // (hot-reload нет).
    LoadInitial();

    // Песочница (5c-7b): бюджет инструкций из __meta__ budget
    // (default 1 000 000 на кадр) на оба контекста.
    m_budget.limit = m_cartridge.meta.budget;
    m_hookBudget.limit = m_cartridge.meta.budget;

    if (!m_hasCartridge) {
        Cartridge demo;
        demo.map = MakeDemoMap();
        demo.mapFromDemo = true;
        demo.warnings.push_back("no valid main.tsrc: using built-in demo map");
        m_cartridge = std::move(demo);
        m_hasCartridge = true;
        for (const std::string& warning : m_cartridge.warnings)
            LogHostError("[tsrc] warning: %s", warning.c_str());
        if (!m_atlasLoaded)
            LoadAtlases(m_cartridge);
        ResetPlayerToSpawn();
    }
    return true;
}

bool ScriptEngineHost::BuildModule(const std::vector<CodePart>& codeParts,
                                   asIScriptModule*& outModule,
                                   asIScriptFunction*& outUpdate,
                                   asIScriptFunction*& outInit,
                                   asIScriptFunction*& outDraw,
                                   asIScriptFunction*& outOnLevel)
{
    outModule = nullptr;
    outUpdate = nullptr;
    outInit = nullptr;
    outDraw = nullptr;
    outOnLevel = nullptr;

    // Каждый билд — новый модуль (имена модулей в движке уникальны).
    ++m_generation;
    char moduleName[64];
    std::snprintf(moduleName, sizeof(moduleName), "player%d", m_generation);

    CScriptBuilder builder;
    if (builder.StartNewModule(m_engine, moduleName) < 0) {
        LogHostError("[tsrc] StartNewModule('%s') failed", moduleName);
        return false;
    }
    // Каждый непустой CodePart — отдельная секция со своим именем файла:
    // корень первым, затем фрагменты depth-first в порядке объявления.
    // Глобалы видны между секциями одного модуля; порядок частей задаёт
    // порядок видимости (корневые константы доступны фрагментам).
    for (const CodePart& part : codeParts) {
        if (part.text.empty())
            continue;
        if (builder.AddSectionFromMemory(part.file.c_str(), part.text.c_str(),
                                         static_cast<unsigned int>(part.text.size())) < 0) {
            LogHostError("[tsrc] cannot add code section '%s'", part.file.c_str());
            builder.GetModule()->Discard();
            return false;
        }
    }
    if (builder.BuildModule() != 0) {
        LogHostError("[tsrc] __code__ build failed (see messages above)");
        builder.GetModule()->Discard();
        return false;
    }

    asIScriptModule* module = builder.GetModule();
    asIScriptFunction* update = module->GetFunctionByName("update");
    if (!update) {
        LogHostError("[tsrc] update(float) not found in __code__");
        module->Discard();
        return false;
    }
    if (update->GetParamCount() != 1 || update->GetReturnTypeId() != asTYPEID_VOID) {
        LogHostError("[tsrc] update must be 'void update(float)'");
        module->Discard();
        return false;
    }
    int paramType = 0;
    update->GetParam(0, &paramType);
    if (paramType != asTYPEID_FLOAT) {
        LogHostError("[tsrc] update parameter must be float");
        module->Discard();
        return false;
    }

    // Опциональный init(): без аргументов.
    asIScriptFunction* init = module->GetFunctionByName("init");
    if (init && init->GetParamCount() != 0)
        init = nullptr;

    // Опциональный draw() (HUD, TDD §3.3): без аргументов, void. Неверная
    // сигнатура — предупреждение и игнор (не ошибка картриджа).
    asIScriptFunction* draw = module->GetFunctionByName("draw");
    if (draw) {
        if (draw->GetParamCount() != 0 || draw->GetReturnTypeId() != asTYPEID_VOID) {
            LogHostError("[tsrc] warning: draw() must be 'void draw()' — ignored");
            draw = nullptr;
        }
    }

    // Опциональный onLevelLoaded() (Phase 5c-6a): без аргументов, void.
    // Движок вызывает его после каждой успешной загрузки уровня.
    asIScriptFunction* onLevel = module->GetFunctionByName("onLevelLoaded");
    if (onLevel) {
        if (onLevel->GetParamCount() != 0 || onLevel->GetReturnTypeId() != asTYPEID_VOID) {
            LogHostError("[tsrc] warning: onLevelLoaded() must be "
                         "'void onLevelLoaded()' — ignored");
            onLevel = nullptr;
        }
    }

    outModule = module;
    outUpdate = update;
    outInit = init;
    outDraw = draw;
    outOnLevel = onLevel;
    return true;
}

// Загрузить все атласы картриджа (__atlases__, TDD §5.6).
// startId разрешены парсером (явные или следующий свободный блок).
// Default-атласа нет: без деклараций стены рисуются палитрой Sweetie16.
// Атомарно: при ошибке таблица восстанавливается из backup (старые
// текстуры, включая текстуры из старого init(), остаются целы).
bool ScriptEngineHost::LoadAtlases(const Cartridge& cart)
{
    if (!m_frame)
        return false;

    TextureTable& table = m_frame->Textures();

    // Атомарно: backup снимается ДО удаления Atlas+AsciiAtlas+Code, поэтому при
    // ошибке старая таблица (включая текстуры из старого init()) восстанавливается.
    TextureTable backup = table;
    table.RemoveBySource(TextureSource::Atlas);
    table.RemoveBySource(TextureSource::AsciiAtlas);
    table.RemoveBySource(TextureSource::Code);

    g_atlasNames.clear();

    bool ok = true;
    for (const AtlasDecl& d : cart.atlases) {
        const int ts = d.tileSize > 0 ? d.tileSize : cart.meta.atlasTile;
        if (d.isAscii) {
            // Именованный ASCII-атлас — серия тайлов с разрешёнными ID.
            // Source = AsciiAtlas: ApplyCodeTextures снимает только Code
            // (__textures__/SetWallTexture) и не должен стирать атласы.
            for (size_t i = 0; i < d.tiles.size(); ++i) {
                if (!table.SetFromAscii(d.startId + static_cast<int>(i),
                                        d.tiles[i], TextureSource::AsciiAtlas)) {
                    LogHostError("[tsrc] atlas '%s' tile %zu failed: %s — "
                                 "keeping old textures",
                                 d.name.c_str(), i + 1, table.LastError().c_str());
                    ok = false;
                    break;
                }
            }
        } else {
            // PNG-путь разрешается от каталога файла, где атлас объявлен
            // (AtlasDecl::baseDir): корневой атлас — от main.tsrc,
            // атлас из .tsinc — от каталога фрагмента.
            const std::string path = ResolveAtlasPath(d.baseDir, d.file);
            if (!table.LoadAtlas(path.c_str(), ts, d.startId)) {
                LogHostError("[tsrc] atlas '%s' (%s) failed: %s — "
                             "keeping old textures",
                             d.name.c_str(), path.c_str(), table.LastError().c_str());
                ok = false;
                break;
            }
        }
        if (!ok)
            break;
        g_atlasNames[d.name] = {d.startId, d.tileCount};
    }

    if (!ok) {
        table = backup;
        g_atlasNames.clear();
        return false;
    }
    m_atlasLoaded = true;
    return true;
}

// Первый лоад картриджа (hot-reload нет): разбор -> map.png ->
// предупреждения -> BuildModule -> LoadAtlases -> ApplyCodeTextures ->
// коммит -> стартовый уровень (или fallback-карта) -> init(). Смена
// уровня в рантайме — LoadLevel; правка .tsrc/.tslvl — перезапуск.
// При ошибке сборки возвращает false не трогая m_hasCartridge — Init
// подставит демо-карту.
bool ScriptEngineHost::LoadInitial()
{
    if (m_tsrcPath.empty())
        return false;

    Cartridge parsed;
    std::string error;
    if (!LoadCartridge(m_tsrcPath.c_str(), parsed, error)) {
        LogHostError("[tsrc] %s: %s", m_tsrcPath.c_str(), error.c_str());
        return false;
    }

    // map.png рядом с tsrc (TDD §6.1): переопределяет __map__ (с
    // предупреждением); файла нет -> карта из __map__/демо; невалиден ->
    // fallback на __map__.
    const std::string mapPngPath = DirectoryOf(m_tsrcPath) + "map.png";
    std::string mapPngError;
    ApplyMapPng(parsed, mapPngPath.c_str(), mapPngError);
    if (!mapPngError.empty())
        LogHostError("[map.png] load failed (%s): %s — using __map__",
                     mapPngPath.c_str(), mapPngError.c_str());

    for (const std::string& warning : parsed.warnings)
        LogHostError("[tsrc] warning: %s", warning.c_str());

    // Шаг 6a (TDD §9/§10.2): __music__ разбираем до init() — скрипт может
    // вызывать PlayMusic прямо в init(). Ошибки не останавливают игру:
    // библиотека остаётся пустой, PlayMusic вернёт false.
    SongLibrary songs;
    std::vector<std::string> musicWarnings;
    std::string musicError;
    ParseSongs(parsed.music, parsed.meta.bpm, songs, musicWarnings, musicError);
    for (const std::string& w : musicWarnings)
        LogHostError("[music] warning: %s", w.c_str());
    if (!musicError.empty())
        LogHostError("[music] %s", musicError.c_str());

    // Сначала собираем новый модуль: при ошибке ничего не трогаем.
    asIScriptModule* newModule = nullptr;
    asIScriptFunction* newUpdate = nullptr;
    asIScriptFunction* newInit = nullptr;
    asIScriptFunction* newDraw = nullptr;
    asIScriptFunction* newOnLevel = nullptr;
    if (!BuildModule(parsed.codeParts, newModule, newUpdate, newInit, newDraw,
                     newOnLevel)) {
        LogHostError("[tsrc] build failed");
        return false;
    }

    if (!LoadAtlases(parsed)) {
        newModule->Discard();
        return false;
    }
    if (m_frame)
        ApplyCodeTextures(parsed.textures);

    // Коммит нового состояния.
    if (m_module)
        m_module->Discard();
    m_module = newModule;
    m_updateFn = newUpdate;
    m_initFn = newInit;
    m_drawFn = newDraw;
    m_onLevelFn = newOnLevel;
    m_cartridge = std::move(parsed);
    m_hasCartridge = true;
    m_audio.Reset();
    m_audio.SetSongs(std::move(songs));

    // Стартовый уровень из __levels__ (или fallback-карта корня, если
    // уровней нет). LoadLevelImpl сам применяет сущности и spawn уровня,
    // но БЕЗ хука: порядок старта — картридж -> стартовый уровень ->
    // init() -> onLevelLoaded() (Phase 5c-6a).
    if (!m_cartridge.startLevel.empty()) {
        if (!LoadLevelImpl(m_cartridge.startLevel)) {
            m_activeLevel = Level();
            m_levelPath.clear();
        }
    } else {
        m_activeLevel = Level();
        m_levelPath.clear();
    }
    if (m_levelPath.empty()) {
        ResetPlayerToSpawn();
        ApplyCartridgeEntities(); // сущности корневого картриджа
    }

    if (m_initFn)
        ExecuteNoArgs(m_context, m_initFn, "init()", &m_budget);

    // Хук для стартового уровня (и для fallback-карты): одна точка
    // инициализации мира при старте хоста. Флаг m_inOnLevel защищает от
    // рекурсивного LoadLevel() так же, как в рантайме.
    if (m_onLevelFn) {
        m_inOnLevel = true;
        ExecuteNoArgs(m_hookCtx, m_onLevelFn, "onLevelLoaded()", &m_hookBudget);
        m_inOnLevel = false;
    }

    LogHostError("[tsrc] loaded %s", m_tsrcPath.c_str());
    return true;
}
// Hot-reload отсутствует (TDD §10.2): правка .tsrc/.tslvl требует
// перезапуска. Шов для будущего шага (5c-8 и далее): сейчас no-op.
bool ScriptEngineHost::TryReload()
{
    return false;
}

bool ScriptEngineHost::RunUpdate(float dt)
{
    if (!m_context || !m_updateFn)
        return false; // рабочего модуля нет — рисуем пустой кадр

    // Снимок логических кнопок передаёт backend через SetInput() в начале
    // кадра: IsButtonPressed() (rising edge) и IsAnyButtonPressed() читают
    // этот снимок — скрипт видит согласованный кадр. Движок не знает
    // про SDL: здесь только чистый учёт фронтов/нажатий.
    for (int i = 0; i < input_layout::kButtonCount; ++i)
        m_pressed[i] = m_edges[i].Update(m_buttonsDown[i]);

    // Песочница (5c-7b): бюджет инструкций сбрасывается каждый кадр.
    m_budget.ticks = 0;
    if (m_context->Prepare(m_updateFn) != 0)
        return false;
    // WIP-Prepare принимает только функцию; аргументы передаются SetArg*.
    m_context->SetArgFloat(0, dt);
    const int result = m_context->Execute();
    // Сброс состояния контекста БЕЗ уничтожения — переиспользуем дальше.
    // Unprepare() нужен и при ошибке (включая asEXECUTION_ABORTED), иначе
    // контекст останется занятым.
    m_context->Unprepare();
    if (result == asEXECUTION_ABORTED) {
        LogHostError("[sandbox] update() aborted: instruction budget exceeded");
        return false;
    }
    if (result != asEXECUTION_FINISHED) {
        LogHostError("[script] update() failed (execution result %d)", result);
        return false;
    }
    return true;
}

bool ScriptEngineHost::RunDraw()
{
    if (!m_context || !m_drawFn)
        return false; // модуля нет или draw() не объявлена — кадр без HUD
    return ExecuteNoArgs(m_context, m_drawFn, "draw()", &m_budget);
}

void ScriptEngineHost::SetInput(const bool down[input_layout::kButtonCount])
{
    for (int i = 0; i < input_layout::kButtonCount; ++i)
        m_buttonsDown[i] = down ? down[i] : false;
}

bool ScriptEngineHost::IsButtonPressed(int btn) const
{
    return btn >= 0 && btn < input_layout::kButtonCount && m_pressed[btn];
}

bool ScriptEngineHost::IsAnyButtonPressed() const
{
    for (int i = 0; i < input_layout::kButtonCount; ++i)
        if (m_pressed[i])
            return true;
    return false;
}

const PlayerState& ScriptEngineHost::Player() const
{
    return g_player;
}

const std::vector<Entity>& ScriptEngineHost::Entities() const
{
    return g_entities.All();
}

// Сущности корневого картриджа (__entities__ + inline-легенда __map__)
// -> хранилище. Вызывается только при старте хоста БЕЗ уровней; с
// активным уровнем сущности даёт сам LoadLevel. Сущности, созданные
// скриптом (SpawnEntity), живут до загрузки уровня (хранилище чистится
// в LoadLevel).
void ScriptEngineHost::ApplyCartridgeEntities()
{
    g_entities.LoadCartridge(m_cartridge.entities);
    g_entities.SetDecls(m_cartridge.decls);
}

// Снять текстуры source==Code и применить __textures__ картриджа
// (ASCII 16x16/32x32 из секции). Конфликт ID / невалидный ASCII — ошибка
// в лог, остальные текстуры применяются.
void ScriptEngineHost::ApplyCodeTextures(const std::vector<CodeTexture>& textures)
{
    if (!m_frame)
        return;
    TextureTable& table = m_frame->Textures();
    table.RemoveBySource(TextureSource::Code);
    for (const CodeTexture& t : textures) {
        if (!table.SetFromAscii(t.id, t.ascii))
            LogHostError("[tsrc] texture %d failed: %s", t.id,
                         table.LastError().c_str());
    }
}

// Поставить игрока в spawn: у активного уровня есть __spawn__ — его
// x/y/angle; иначе — центр первой свободной клетки активной карты
// (FindFreeCell). Вызывается при первом лоаде (без уровней) и в LoadLevel.
void ScriptEngineHost::ResetPlayerToSpawn()
{
    PlayerState p;
    if (!m_levelPath.empty() && m_activeLevel.hasSpawn) {
        p.x = m_activeLevel.spawnX;
        p.y = m_activeLevel.spawnY;
        p.angle = m_activeLevel.spawnAngle;
    } else {
        int fx = 0, fy = 0;
        if (FindFreeCell(Map(), fx, fy)) {
            p.x = fx + 0.5f;
            p.y = fy + 0.5f;
        }
    }
    g_player = p;
}

// Динамическая смена тайлов окружения: все клетки карты с At != 0 -> texId;
// непустые ячейки сеток floors/ceilings -> texId. false — сетка пуста или
// хост без активного мира. Активный мир = уровень (если загружен) или корень.
bool ScriptEngineHost::SetWallTileEverywhere(uint8_t texId)
{
    WorldMap& map = m_levelPath.empty() ? m_cartridge.map : m_activeLevel.map;
    if (!map.Valid())
        return false;
    for (int y = 0; y < map.h; ++y)
        for (int x = 0; x < map.w; ++x)
            if (map.At(x, y) != 0)
                map.Set(x, y, texId);
    return true;
}

bool ScriptEngineHost::SetFloorTileEverywhere(uint8_t texId)
{
    std::vector<uint8_t>& floors = m_levelPath.empty() ? m_cartridge.floors
                                                       : m_activeLevel.floors;
    if (floors.empty())
        return false;
    for (size_t i = 0; i < floors.size(); ++i)
        if (floors[i] != 0)
            floors[i] = texId;
    return true;
}

bool ScriptEngineHost::SetCeilingTileEverywhere(uint8_t texId)
{
    std::vector<uint8_t>& ceilings = m_levelPath.empty() ? m_cartridge.ceilings
                                                         : m_activeLevel.ceilings;
    if (ceilings.empty())
        return false;
    for (size_t i = 0; i < ceilings.size(); ++i)
        if (ceilings[i] != 0)
            ceilings[i] = texId;
    return true;
}

bool ScriptEngineHost::SetWallCell(int cx, int cy, uint8_t texId)
{
    WorldMap& map = m_levelPath.empty() ? m_cartridge.map : m_activeLevel.map;
    if (!map.InBounds(cx, cy))
        return false;
    map.Set(cx, cy, texId);
    return true;
}

bool ScriptEngineHost::SetFloorCell(int cx, int cy, uint8_t texId)
{
    const WorldMap& map = m_levelPath.empty() ? m_cartridge.map : m_activeLevel.map;
    std::vector<uint8_t>& floors = m_levelPath.empty() ? m_cartridge.floors
                                                       : m_activeLevel.floors;
    if (!map.InBounds(cx, cy) || floors.empty())
        return false;
    size_t idx = static_cast<size_t>(cy) * map.w + cx;
    if (idx >= floors.size())
        return false;
    floors[idx] = texId;
    return true;
}

bool ScriptEngineHost::SetCeilingCell(int cx, int cy, uint8_t texId)
{
    const WorldMap& map = m_levelPath.empty() ? m_cartridge.map : m_activeLevel.map;
    std::vector<uint8_t>& ceilings = m_levelPath.empty() ? m_cartridge.ceilings
                                                         : m_activeLevel.ceilings;
    if (!map.InBounds(cx, cy) || ceilings.empty())
        return false;
    size_t idx = static_cast<size_t>(cy) * map.w + cx;
    if (idx >= ceilings.size())
        return false;
    ceilings[idx] = texId;
    return true;
}

// Переход на уровень по имени из __levels__ (Phase 5c-4): перечитывает
// .tslvl, применяет его сущности и spawn, модуль НЕ пересобирается —
// глобальные hp/ammo/keys скрипта сохраняются. После успешной загрузки
// движок вызывает onLevelLoaded() (Phase 5c-6a), если она объявлена.
// Рекурсивный LoadLevel() внутри хука отклоняется с ошибкой (защита от
// бесконечного цикла). При ошибке (неизвестное имя, битый файл) текущий
// уровень остаётся.
bool ScriptEngineHost::LoadLevel(const std::string& name)
{
    if (m_inOnLevel) {
        LogHostError("[level] recursive LoadLevel() inside onLevelLoaded() "
                      "— rejected");
        return false;
    }
    if (!LoadLevelImpl(name))
        return false;

    // Хук на отдельном контексте: LoadLevel может быть вызван из update(),
    // где m_context занят (Prepare занятого контекста падает). Ошибка
    // внутри хука — лог, приложение не роняется.
    if (m_onLevelFn) {
        m_inOnLevel = true;
        ExecuteNoArgs(m_hookCtx, m_onLevelFn, "onLevelLoaded()", &m_hookBudget);
        m_inOnLevel = false;
    }
    return true;
}

// Внутренний переход на уровень без хука onLevelLoaded() (используется
// LoadInitial для стартового уровня: хук идёт после init()).
bool ScriptEngineHost::LoadLevelImpl(const std::string& name)
{
    const LevelDecl* decl = nullptr;
    for (const LevelDecl& d : m_cartridge.levels) {
        if (d.name == name) {
            decl = &d;
            break;
        }
    }
    if (!decl) {
        LogHostError("[level] unknown level '%s'", name.c_str());
        return false;
    }

    const std::string path = ResolveLevelPath(DirectoryOf(m_tsrcPath), decl->file);
    Level level;
    std::string error;
    if (!LoadLevelFile(path.c_str(), level, error, m_cartridge.atlases,
                       m_cartridge.decls)) {
        LogHostError("[level] %s: %s — keeping current level",
                     path.c_str(), error.c_str());
        return false;
    }
    level.name = name; // парсер имени уровня не знает (host его задаёт)
    for (const std::string& warning : level.warnings)
        LogHostError("[level] warning: %s", warning.c_str());

    m_activeLevel = std::move(level);
    m_levelPath = path;
    ++m_levelGeneration;

    g_entities.LoadCartridge(m_activeLevel.entities);
    g_entities.SetDecls(MergeDecls(m_cartridge.decls, m_activeLevel.decls));
    ResetPlayerToSpawn();
    LogHostError("[level] loaded '%s' (%s)", name.c_str(), path.c_str());
    return true;
}

void ScriptEngineHost::Shutdown()
{
    if (m_hookCtx) {
        m_hookCtx->Release();
        m_hookCtx = nullptr;
    }
    if (m_context) {
        m_context->Release();
        m_context = nullptr;
    }
    if (m_module) {
        m_module->Discard();
        m_module = nullptr;
    }
    m_updateFn = nullptr;
    m_initFn = nullptr;
    m_drawFn = nullptr;
    m_onLevelFn = nullptr;
    m_inOnLevel = false;
    // Сброс ввода: следующее down после Shutdown считается нажатием.
    for (int i = 0; i < input_layout::kButtonCount; ++i) {
        m_edges[i].Reset();
        m_buttonsDown[i] = false;
        m_pressed[i] = false;
    }
    if (m_engine) {
        m_engine->ShutDownAndRelease();
        m_engine = nullptr;
    }
    if (g_logFile) {
        g_logFile.flush();
        g_logFile.close();
    }
    g_host = nullptr;
    g_frame = nullptr;
    m_frame = nullptr;
}
