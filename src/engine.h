#pragma once

#include <cstdint>
#include <map>
#include <string>

#include <angelscript.h>

#include "audio.h" // Шаг 6a: AudioSystem (микшер без SDL)
#include "entities.h"
#include "input.h"
#include "input_layout.h" // Шаг 5c-6b: раскладка 12 кнопок (без SDL)
#include "map.h"
#include "tsrc.h"
#include "world.h"

class FrameBuffer;

// Песочница AngelScript (шаг 5c-7b, TDD §12.1): бюджет инструкций на
// контекст. Line-callback считает выполненные строки скрипта (≈
// инструкции); при превышении limit контекст abortится
// (asEXECUTION_ABORTED), хост восстанавливается через Unprepare() и
// продолжает работу в следующем кадре. Лимит — из __meta__ budget
// (default 1 000 000 на кадр).
struct SandboxBudget
{
    uint64_t limit = 1000000;
    uint64_t ticks = 0;
};

// Состояние игрока владеет хост: скрипт меняет его только через
// MoveForward/MoveBackward/Rotate (регистрируются в engine.cpp),
// main читает его для RenderWorld. Начальные значения — spawn картриджа
// (по умолчанию центр клетки (1,1)).
PlayerState& GetPlayerState();

// Логические ID текстур в TextureTable. ID 0 зарезервирован за «нет стены»,
// поэтому кирпичи атласа начинаются с 1 (TDD §6.2, миграция §16).
enum TileId
{
    TILE_BRICK01 = 1,
    TILE_BRICK02 = 2,
    TILE_BRICK03 = 3,
    TILE_BRICK04 = 4,
    TILE_BRICK05 = 5,
    TILE_BRICK06 = 6,
    TILE_BRICK07 = 7,
    TILE_BRICK08 = 8
};

// Логические кнопки — независимы от backend ввода (полный набор RetroPad,
// шаг 5c-6b: A/B/X/Y/L1/R1/Start/Select + 4 направления = 12 кнопок).
// Значения — просто индексы; трансляция в сканкоды/кнопки backend'а
// (сегодня SDL_SCANCODE_*/SDL_CONTROLLER_BUTTON_*, завтра
// RETRO_DEVICE_ID_JOYPAD_*) живёт в backend'е: input_layout (чистый
// модуль без SDL) + снимок кнопок в main.cpp (desktop), который
// передаёт результат движку через ScriptEngineHost::SetInput.
enum Button
{
    BTN_LEFT   = 0,
    BTN_RIGHT  = 1,
    BTN_UP     = 2,
    BTN_DOWN   = 3,
    BTN_A      = 4,
    BTN_B      = 5,
    BTN_START  = 6,
    BTN_SELECT = 7,
    // Шаг 5c-6b: добавлены в конец, существующие значения не меняются.
    BTN_X      = 8,
    BTN_Y      = 9,
    BTN_L1     = 10,
    BTN_R1     = 11
};

// Хост AngelScript: движок, регистрация API, загрузка .tsrc и выполнение
// update(dt) на каждый кадр. Hot-reload нет: правка .tsrc/.tslvl требует
// перезапуска (уровень можно сменить скриптом через LoadLevel).
//
// Картридж и карта принадлежат хосту: main не хранит вторую копию и читает
// engine.Map()/engine.Player(). Init сам парсит .tsrc, грузит атлас и
// собирает модуль из __code__; отдельного player.as/атласа в main нет.
//
// Жизненный цикл контекста (идиоматичный для AngelScript):
//   CreateContext() один раз -> Prepare/Execute/Unprepare каждый кадр
//   -> Release() один раз в конце программы.
// Release() при refCount == 0 уничтожает контекст, поэтому переиспользовать
// его через Release() между кадрами нельзя (use-after-free).
class ScriptEngineHost
{
public:
    // tsrcPath — путь к main.tsrc (или имя файла внутри смонтированного
    // .tsol). Если первый разбор/билд не удался, хост продолжает работать
    // с демо-картой (исправленный файл подхватится при следующем запуске).
    bool Init(const char* tsrcPath, FrameBuffer& frame);
    void Shutdown();

    // Hot-reload отсутствует (TDD §10.2): правка .tsrc/.tslvl — перезапуск.
    // Шов для будущего шага: сейчас no-op, всегда false.
    bool TryReload();

    // Выполняет update(dt) в скрипте. false, если рабочего модуля нет.
    bool RunUpdate(float dt);

    // Выполняет draw() в скрипте (HUD поверх мира, TDD §3.3). false, если
    // модуля нет или draw() не объявлена/не выполнена.
    bool RunDraw();

    // Мини-карта: хост держит флаг (default true), main передаёт его в
    // RenderWorld; скрипт меняет через SetMinimap(bool).
    void SetMinimap(bool on) { m_minimap = on; }
    bool MinimapVisible() const { return m_minimap; }

    // Нажатие (rising edge) логической кнопки за кадр: true только в первый
    // кадр удержания. Снимок m_buttonsDown и фронты m_edges обновляются
    // хостом в начале RunUpdate; методы только читают результат.
    bool IsButtonPressed(int btn) const;
    bool IsAnyButtonPressed() const;
    // Снимок кнопок, снятый в начале кадра (читает скриптовый IsButtonDown).
    bool ButtonDown(int btn) const
    {
        return btn >= 0 && btn < input_layout::kButtonCount
            && m_buttonsDown[btn];
    }

    // Снимок логических кнопок от backend'а (шаг 5c-7): desktop — клавиатура+
    // геймпад через input_layout, libretro/web — свои источники. Движок
    // не знает про SDL: RunUpdate ведёт только фронты/нажатия.
    void SetInput(const bool down[input_layout::kButtonCount]);

    const Cartridge& CartridgeData() const { return m_cartridge; }
    // Активный мир: если загружен уровень (.tslvl) — его карта/полы/
    // потолки, иначе fallback-карта корневого картриджа.
    const WorldMap& Map() const
    {
        return m_levelPath.empty() ? m_cartridge.map : m_activeLevel.map;
    }
    const std::vector<uint8_t>& Floors() const
    {
        return m_levelPath.empty() ? m_cartridge.floors : m_activeLevel.floors;
    }
    const std::vector<uint8_t>& Ceilings() const
    {
        return m_levelPath.empty()
            ? m_cartridge.ceilings : m_activeLevel.ceilings;
    }
    // Динамическая смена тайлов окружения (циклы атласа в скрипте): все
    // клетки карты с At != 0 -> texId; непустые ячейки сеток floors/ceilings
    // -> texId. false — сетка пуста или хост без активного мира.
    bool SetWallTileEverywhere(uint8_t texId);
    bool SetFloorTileEverywhere(uint8_t texId);
    bool SetCeilingTileEverywhere(uint8_t texId);
    // Отдельные ячейки (бассейны воды/лавы и т.п.): cx/cy — координаты клетки.
    // Передача 0 = очистить ячейку (пол/потолок — вернуть default цвет; стена —
    // удалить её, клетка станет проходимой!). false — вне карты/сетка пуста.
    bool SetWallCell(int cx, int cy, uint8_t texId);
    bool SetFloorCell(int cx, int cy, uint8_t texId);
    bool SetCeilingCell(int cx, int cy, uint8_t texId);
    const PlayerState& Player() const;
    // Сущности мира (TDD §5.3/§8.4): из активного уровня (или корневого
    // картриджа); создаёт и меняет скрипт.
    const std::vector<Entity>& Entities() const;
    bool HasModule() const { return m_module != nullptr; }
    // Собранный модуль (для хост-тестов: чтение глобалов скрипта).
    asIScriptModule* Module() const { return m_module; }

    // Шаг 6a: микшер звука (без SDL; SDL-вывод — audio_device). Скрипт
    // достаёт его через зарегистрированные функции Instrument/Note/Hit/
    // PlaySound/PlayMusic/...; main — через AudioDevice::Init/Pump.
    AudioSystem& Audio() { return m_audio; }

    // Переход на уровень по имени из __levels__ (Phase 5c-4): перечитывает
    // .tslvl, применяет его сущности и spawn, модуль НЕ пересобирается
    // (глобальные hp/ammo/keys скрипта сохраняются). После успешной
    // загрузки движок вызывает onLevelLoaded() (Phase 5c-6a) — если она
    // объявлена. false — неизвестное имя, ошибка чтения или рекурсивный
    // LoadLevel() внутри onLevelLoaded(): текущий уровень остаётся.
    bool LoadLevel(const std::string& name);
    // Имя активного уровня (пусто, если играет fallback-карта корня).
    std::string GetLevelName() const
    {
        return m_levelPath.empty() ? std::string() : m_activeLevel.name;
    }
    // Сколько раз загружался/переходился уровень (для скриптов).
    int GetLevelGeneration() const { return m_levelGeneration; }

    // Песочница (5c-7b): сколько instruction-ticks потрачено за последний
    // выполненный RunUpdate() (для хост-тестов).
    uint64_t BudgetTicks() const { return m_budget.ticks; }

private:
    // Собрать новый модуль из кода: каждый непустой CodePart — отдельная
    // секция CScriptBuilder со своим именем файла (корень первым, затем
    // фрагменты depth-first в порядке объявления). Глобалы видны между
    // секциями одного модуля. При ошибке возвращает false и не трогает
    // текущий модуль. Имя модуля уникален (playerN).
    bool BuildModule(const std::vector<CodePart>& codeParts,
                     asIScriptModule*& outModule,
                     asIScriptFunction*& outUpdate,
                     asIScriptFunction*& outInit,
                     asIScriptFunction*& outDraw,
                     asIScriptFunction*& outOnLevel);

    // Загрузить все атласы картриджа (__atlases__, TDD §5.6):
    // startId разрешены парсером; default-атласа нет. Атомарно: при ошибке
    // таблица восстанавливается из backup (старые текстуры цела).
    bool LoadAtlases(const Cartridge& cart);

    // Первый лоад картриджа: разбор -> map.png -> предупреждения ->
    // BuildModule -> LoadAtlases -> ApplyCodeTextures -> коммит ->
    // стартовый уровень (или fallback-карта) -> init() скрипта.
    // false — не удалось собрать рабочий модуль (m_hasCartridge остаётся
    // как есть; Init подставит демо-карту).
    bool LoadInitial();

    // Снять текстуры source==Code и применить __textures__ картриджа.
    void ApplyCodeTextures(const std::vector<CodeTexture>& textures);

    // То же, что LoadLevel, но БЕЗ хука onLevelLoaded(): внутренний шаг
    // (стартовый уровень загружается до init(), хук идёт после него).
    bool LoadLevelImpl(const std::string& name);

    // Загрузить сущности корневого картриджа (__entities__ + inline-
    // легенда __map__) в хранилище: первый лоад без уровней. С активным
    // уровнем сущности даёт LoadLevel.
    void ApplyCartridgeEntities();

    void ResetPlayerToSpawn();

    asIScriptEngine*   m_engine     = nullptr;
    asIScriptContext*  m_context    = nullptr;
    asIScriptContext*  m_hookCtx    = nullptr; // onLevelLoaded(): свой контекст
    asIScriptModule*   m_module     = nullptr;
    asIScriptFunction* m_updateFn   = nullptr;
    asIScriptFunction* m_initFn     = nullptr;
    asIScriptFunction* m_drawFn     = nullptr; // draw() — опциональная (HUD)
    asIScriptFunction* m_onLevelFn  = nullptr; // onLevelLoaded() — опциональная
    bool               m_inOnLevel  = false;   // защита от рекурсии хука
    SandboxBudget      m_budget;      // m_context: update()/draw()/init()
    SandboxBudget      m_hookBudget;  // m_hookCtx: onLevelLoaded()
    bool               m_minimap    = true;    // флаг мини-карты (default true)
    ButtonEdge         m_edges[input_layout::kButtonCount]; // фронты нажатий
    bool               m_buttonsDown[input_layout::kButtonCount] = {};
    bool               m_pressed[input_layout::kButtonCount] = {};
    FrameBuffer*       m_frame      = nullptr; // буфер кадра (без SDL)
    AudioSystem        m_audio;      // Шаг 6a: микшер (без SDL)
    Cartridge          m_cartridge;
    std::string        m_tsrcPath;
    bool               m_hasCartridge = false;
    bool               m_atlasLoaded  = false;
    int                m_generation   = 0;

    // Активный уровень (.tslvl, Phase 5c-4). m_levelPath пусто — играет
    // fallback-карта корневого картриджа.
    Level              m_activeLevel;
    int                m_levelGeneration = 0;
    std::string        m_levelPath;
};
