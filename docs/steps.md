# steps.md — играбельный прототип (звук 6a, кнопки 5c-6b — выполнены)

Это рабочее задание для агента. Документ описывает порядок шагов, точные
API, файлы, тесты и приёмку. `TDD.txt` — общая архитектура, `progress.md` —
краткий статус и детали **только следующего шага**. При расхождении
приоритет у `steps.md` для объёма работ и у `TDD.txt` для философии.

---

## 0. Контекст и принятые решения

### 0.1. Решения пользователя

1. **Уровни** — рекомендованный вариант: `__levels__` в `main.tsrc` +
   отдельные файлы уровней `levels/*.tslvl`. Не строки карт в `__code__`.
2. **Атласы и логика** — отдельные фрагменты через `__include__`
   (`atlases/*.tsinc`, `logic/*.tsinc`). Формат секций общий с
   `main.tsrc`; роль файла задаётся ссылкой на него, а не расширением.
3. **Максимум логики — в скрипте.** C++ — универсальное ядро
   (рейкастер, ввод, HUD-примитивы, сущности, уровни, математика).
   Ядро не знает жанр: шутер, раннер, пошаговая/экшен-RPG должны
   собираться из скриптов и данных, без правок C++ под жанр.
4. **Ввод**: 12 логических кнопок `BTN_*` — полный набор RetroPad
   (A/B/X/Y/L1/R1/Start/Select + 4 направления). На desktop — клавиатура
   и геймпад; раскладка по умолчанию меняется файлом `input.cfg` рядом
   с картриджем (шаг 5c-6b). В libretro RetroPad мапится на те же
   `BTN_*` 1:1.

### 0.2. Текущее состояние

Готово: окно 320×200, AngelScript-хост (hot-reload отсутствует), `.tsrc`-
парсер с `__include__`, `__levels__`/`.tslvl`, DDA-рейкастер с текстурами/
полом/потолком/спрайтами, `map.png`, `TextureTable`, сущности
(`EntityStore`, двери, `solid`, параметры), коллизии игрока, HUD/`draw()`
с UTF-8 и кириллицей, мини-карта, логические `BTN_*` с edge detection,
произвольные типы, `TryMoveEntity`/LOS/`scriptmath`, меню, NPC-диалог,
пауза, смерть/рестарт, опции громкости, стрельба с конусом, AI guard,
подбор ключа, дверь, переход level1→level2, звук: процедурный SFX
(Instrument/Note/Hit/PlaySound) и музыка из `__music__`
(PlayMusic/StopMusic/SetMusicTempo) — шаг 6a, хук `onLevelLoaded()`
(инициализация уровня после каждой успешной `LoadLevel`, включая стартовый)
— шаг 5c-6a, полный набор кнопок RetroPad (12) с настраиваемой
desktop-раскладкой (`input.cfg`) и геймпадом — шаг 5c-6b, платформенные швы
(`FrameBuffer`/`App`/`SdlPresenter`), AngelScript portability и VFS/`.tsol` —
шаг 5c-7.
Тесты: 17 headless-целей + `check_sprites`; `ctest` — 18/18 PASS (и в
сборке с `TASYSOLE_FORCE_PORTABILITY=ON`).

Не готово (по приоритету):

- 5c-8: web-сборка (Emscripten) и itch.io;
- 6b (`music.png`) — после web (5c-8).

Остаток демо-контента (скрипт без изменений движка, можно в любой момент):
победа (MODE_WIN + джингл `win`), патроны (счётчик + HUD), dog,
дополнительные guard/barrel, HUD-перекрестие, вспышка урона.

### 0.3. Инварианты (не нарушать)

- Ядро (`src/raycast.cpp`, `src/hud.cpp`, `src/world_query.cpp`,
  `src/entities.h`, `src/level*`) **не включает SDL** и тестируется headless.
- В C++ нет AI, оружия, подбора, победы, меню, экономики, «ключей»,
  «патронов» как правил. Только данные и примитивы.
- Встроенные типы (`guard`, `dog`, `barrel`, `health`, `ammo`, `door`,
  `key`, `exit`) — **пресеты данных** (имя, hp по умолчанию, цвет точки
  на мини-карте), а не поведение.
- Любой тип сущности — произвольный идентификатор. Поведение для него
  пишется в `__code__`.
- Статический контент уровня — в `__entities__`/`.tslvl`; инициализация
  уровня (HP врагов, блокировки) — в `onLevelLoaded()`; динамические
  спавны и пофреймовая логика — только в `update()`. `init()` вызывается
  один раз при старте хоста (hot-reload отсутствует): разовая настройка.
- Вся новая функциональность — с тестами и обновлением документации.

### 0.4. Порядок и зависимости

```
5c-0 гигиена/багфиксы
  └─> 5c-1 HUD + draw()
        └─> 5c-2 ввод Z/X + IsButtonPressed + диагностика действия
              └─> 5c-3 generic API сущностей/мира/математики
                    └─> 5c-4 уровни и переходы
                          └─> 5c-4a UTF-8/кириллица в HUD
                                └─> 5c-5 демо-игра в main.tsrc
                                      └─> 6a звук: SFX + __music__ (выполнен)
                                            └─> 5c-6a хук onLevelLoaded() (выполнен)
                                                  └─> 5c-6b кнопки RetroPad + раскладка (выполнен)
                                                        └─> 5c-6c визуальные эффекты (опционально)
                                                              └─> 5c-7 швы/VFS (выполнен)
                                                                    └─> 5c-8 web
                                                                          └─> 6b music.png
```

Каждый шаг заканчивается зелёным `ctest` и рабочим `tasysole.exe`.
Не переходить к следующему шагу, если текущий не принят.

### 0.5. Команды

```powershell
cmake --build build --config Release
```

`ctest` может отсутствовать в PATH. Полный путь найден в среде:

```powershell
& "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe" --test-dir build -C Release --output-on-failure
```

Файлы править только через инструмент `write`/`edit` (PowerShell
`Set-Content` ломает UTF-8).

---

## 1. Владение состоянием (прочитать перед шагами 3–4)

Примечание: hot-reload не реализован — правки `.tsrc`/`.tslvl` применяются
перезапуском хоста. Таблица описывает проектное владение состоянием;
`ClassifyChange` остаётся утилитой (используется в `test_tsrc`).

| Состояние | Владелец | Переживает CodeOnly reload | Переживает Full reload |
|---|---|---|---|
| `Cartridge` (meta/code/atlases/sprites/levels/base map) | `ScriptEngineHost::m_cartridge` | да | заменяется |
| Активный уровень (`Level`: map/entities/floors/ceilings/name/spawn) | `ScriptEngineHost::m_activeLevel` | да | сбрасывается в стартовый |
| `EntityStore` (`g_entities`) | хост | да (кроме init-спавнов, если появятся) | пересеивается из уровня |
| `PlayerState` (x/y/angle) | хост | да | сбрасывается в spawn |
| hp/ammo/keys/mode/cooldowns | **скрипт** | нет (глобалы сбрасываются) | нет |
| Текстуры `TextureTable` | `FrameRenderer` | Code-текстуры переприменяются | перезагружаются |

Ключевое правило: `ClassifyChange()` сравнивает **базовый** `m_cartridge`
с новым `main.tsrc`, а не активный уровень. Иначе любое Ctrl+S в `__code__`
будет выглядеть как «карта изменилась» и телепортировать на уровень 1.

---

## 2. Шаг 5c-0 — гигиена и багфиксы

**Цель:** убрать мёртвый код и два бага, которые испортят весь следующий
контент. Без новых игровых API.

### 2.1. Удалить мёртвую модель сущностей

- Удалить `src/entity.h` и `src/entity.cpp`.
- Убедиться, что `grep -R "entity.h" src tests` не находит использований.
- `entities.h` остаётся единственной моделью.
- CMake не меняется (файлы и так не в сборке).

**Проверка:** сборка и `test_entities` зелёные.

### 2.2. Исправить масштаб спрайтов

Файл: `src/raycast.cpp`, sprite-pass (около строк 376–381).

Сейчас:

```cpp
const float spriteScreenHeight = (float)height * transZ / pr.depth;
```

Стена: `lineHeight = height / perpDist`. Спрайт получается в `transZ`
(≈1.54) раза выше стены. Нужно:

```cpp
const float spriteScreenHeight = (float)height / pr.depth;
const float spriteScreenWidth =
    spriteScreenHeight * (float)texW / (float)texH;
```

`transZ` остаётся только для `screenCX` (горизонтальная проекция).
Вертикальное центрирование не менять: биллборд высотой 1 юнит должен
совпадать по высоте со стеной.

**Тест** (`tests/test_raycaster.cpp`): спрайт 16×16 на расстоянии 2 в
комнате 8×8; высота проекции должна быть равна `height/2 ± 1` px и не
равна `height*transZ/2`. Проверить, что верх/низ не выходят за стену.

### 2.3. Generic-поля сущности

Файлы: `src/world.h`, `src/entities.h`.

Добавить в `Entity`:

```cpp
bool solid = false;      // блокирует движение игрока/сущностей
int  spriteId = 0;       // 0 = текстура по типу из __sprites__
```

Обновить `operator==`/`operator!=` (используется в `ClassifyChange`).

В `EntityStore`:

- `CellPassable(map, cx, cy)` дополнительно возвращает `false`, если в
  клетке есть сущность с `solid == true` (кроме двери — у неё своя логика
  `state < 0.5`).
- DDA рейкастера **не** должен считать `solid`-сущности стенами: они
  рисуются биллбордами, а не колоннами.
- `SetBlocking(id, bool)`, `IsBlocking(id)`.
- `SetSprite(id, int)`, `GetSprite(id)`.

**Важно:** `barrel` больше не «твердый по типу». Демо-скрипт сам вызовет
`SetEntityBlocking(id, true)` для бочек. Это соответствует решению
«поведение — в скрипте».

**Тесты** (`tests/test_entities.cpp`): solid блокирует `CellPassable`,
снятие флага разблокирует; `SetSprite/GetSprite`; равенство `Entity`
учитывает новые поля.

### 2.4. Здоровье и параметры сущностей

Файл: `src/entities.h`.

- Ввести `DefaultHealthForType(type)` как **пресет данных**:
  `guard 100`, `dog 50`, `barrel 20`, `door 100`, остальные `0`.
- `EntityStore::Spawn` и `LoadCartridge` ставят health по пресету.
- Для встроенных боевых пресетов (`guard`, `dog`, `barrel`) `params[0]`,
  если задан, переопределяет health (clamp ≥ 1). Для `door` `params[0]`
  остаётся `state` 0..1 (как сейчас).
- Для остальных типов `params` — opaque-числа для скрипта.
- `GetParam(id, index)` / `SetParam(id, index, value)`; отсутствующий
  параметр читается как `0`.

**Тесты:** `guard 3 4` → 100; `guard 3 4 60` → 60; `barrel 3 4` → 20;
`health 3 4` → 0; `door 3 4 1` → state 1, health 100; `GetParam`.

### 2.5. Диагностика «кнопка действия не работает»

Сейчас вероятные причины (проверить и зафиксировать в отчёте):

1. В демо действие — `BTN_B` (клавиша `B`), а пользователь мог нажимать
   `A` (`BTN_A`) или `Z/X`, которых пока нет в маппинге.
2. Действие срабатывает только рядом с ключом/дверью (`< 1.0`), а на
   спавне (1.5, 1.5) ключ в (1.5, 6.5) — визуального отклика нет.
3. `IsButtonDown` читает `SDL_GetKeyboardState`, окно должно быть в фокусе.

В рамках 5c-0 **не** переписывать ввод. В 5c-2 добавить `Print` и
on-screen debug, перейти на `Z/X` и проверить. Если после этого действие
всё ещё не работает — проверить таблицу сканкодов, фокус SDL, что
`SDL_PollEvent` вызывается каждый кадр, и что скрипт вызывает именно
`IsButtonDown(BTN_B)`.

### 2.6. Приёмка 5c-0

- `src/entity.h/.cpp` удалены, ссылок нет.
- Спрайты совпадают по высоте со стеной на той же дистанции.
- `ctest` зелёный (6/6 + обновлённые тесты).
- В отчёте агента — причина/подтверждение по кнопке действия.

---

## 3. Шаг 5c-1 — HUD-проход и `draw()`

**Цель:** скрипт может рисовать HUD и меню поверх мира. Ядро получает
универсальные примитивы, без знания о жанре.

### 3.1. Новый модуль `src/hud.{h,cpp}` (без SDL)

API (namespace `hud`):

```cpp
constexpr int kGlyphW = 5;
constexpr int kGlyphH = 7;
constexpr int kGlyphSpacing = 1;

int  TextWidth(const char* text, int scale = 1);
int  TextHeight(int scale = 1);

// '\n' — перенос строки. Неизвестный символ -> '?'.
void DrawText(uint32_t* pixels, int w, int h,
              const char* text, int x, int y,
              uint32_t color, int scale = 1);

// alpha == 0   -> no-op
// alpha == 255 -> copy
// иначе        -> blend RGB, результат непрозрачный (A=255)
void FillRect(uint32_t* pixels, int w, int h,
              int x, int y, int rw, int rh, uint32_t color);

// bits: строки из '0'/'1', разделитель '/' или '\n'; '1' — color.
void DrawBitmap(uint32_t* pixels, int w, int h,
                const char* bits, int x, int y, uint32_t color);
```

Шрифт: встроенный 5×7, ASCII 32..126 (пробел, цифры, латиница,
пунктуация). Строчные и заглавные. Никаких файлов и PNG. Данные шрифта
хранить в `hud.cpp` (`uint8_t kFont5x7[95][7]` или эквивалент), не
генерировать в рантайме.

В `src/texture.h/.cpp` добавить:

```cpp
// Как BlitTexture, но пиксели с alpha < 255 не пишутся.
void BlitTextureMasked(uint32_t* dst, int dstW, int dstH,
                       const Texture& tex, int x, int y);
```

`BlitTexture` не менять (его проверяют тесты каналов).

### 3.2. `FrameRenderer`

Файлы: `src/renderer.{h,cpp}`.

Добавить методы-обёртки (все пишут в `m_buffer`):

```cpp
void DrawText(const char* text, int x, int y, uint32_t color, int scale = 1);
int  TextWidth(const char* text, int scale = 1);
void DrawRect(int x, int y, int w, int h, uint32_t color);
void DrawBitmap(const char* bits, int x, int y, uint32_t color);
void DrawSpriteScaled(int textureId, int x, int y, int scale);
```

`DrawSprite` перевести на `BlitTextureMasked` (иначе прозрачные пиксели
станут чёрными: `Present()` не включает blending).

### 3.3. `draw()` в AngelScript

Файлы: `src/engine.{h,cpp}`, `src/main.cpp`.

- В `ScriptEngineHost` добавить `asIScriptFunction* m_drawFn` и
  `bool RunDraw()`.
- В `BuildModule` искать необязательный `draw`:
  - 0 параметров, возврат `void`;
  - если сигнатура неверная — warning и игнорировать (не ломать картридж).
- `RunDraw()` использует тот же контекст (`Prepare/Execute/Unprepare`),
  ошибка логируется как `draw()`.
- `main.cpp`: после `renderer.RenderWorld(...)` вызвать
  `engine.RunDraw()`, затем `renderer.Present()`.
- Host-функции рисования доступны и из `update()`, но официально
  предназначены для `draw()`: в `update()` их затрёт `RenderWorld`.

Зарегистрировать:

```angelscript
void  DrawText(const string &in text, int x, int y, uint color);
void  DrawTextScaled(const string &in text, int x, int y, int scale, uint color);
int   TextWidth(const string &in text, int scale);
void  DrawRect(int x, int y, int w, int h, uint color);
void  DrawBitmap(const string &in bits, int x, int y, uint color);
void  DrawSprite(int tileId, int x, int y);              // уже есть
void  DrawSpriteScaled(int tileId, int x, int y, int scale);
uint  PaletteColor(int index);                            // Sweetie16, index & 15
void  Print(const string &in text);                       // stderr + as_log.txt
```

C++-имена: `HostDrawText` и т.п. `DrawText` — макрос Win32, поэтому
регистрировать строкой, а C++-функцию называть `HostDrawText`.
Аналогично остальным.

### 3.4. Мини-карта

- `SetMinimap(bool)` глобально в хосте (по умолчанию `true`).
- `raycast::RenderWorld(..., bool drawMinimap = true)`; `FrameRenderer`
  прокидывает флаг; `main` передаёт `engine.MinimapVisible()`.
- Тесты рейкастера не меняются (default `true`).
- Скрипт может выключить мини-карту в `init()` или в меню.

### 3.5. Тесты 5c-1

Новая цель `test_hud` (`tests/test_hud.cpp` + `src/hud.cpp`):

- `TextWidth("AB", 1) == 2*5 + 1 = 11`;
- `TextWidth` с scale 2; `\n` даёт `TextHeight` из двух строк;
- отрисовка в маленький буфер с отрицательными координатами и выходом
  за правый/нижний край — без падений и без записи за пределами;
- `FillRect` alpha 128 на чёрном даёт ожидаемый blend;
- `DrawBitmap` рисует только '1';
- `BlitTextureMasked` не трогает dst под alpha < 255 (в `test_texture`).

### 3.6. Приёмка 5c-1

- В `main.tsrc` временно:

```angelscript
void draw() {
    DrawText("HUD OK", 4, 4, PaletteColor(15));
    DrawText("HP 100", 4, 12, PaletteColor(10));
    DrawRect(4, 20, 40, 3, PaletteColor(8));
}
```

- Текст и прямоугольник видны поверх мира; мини-карта не перекрывает HUD,
  если вызвать `SetMinimap(false)`.
- `ctest` зелёный.
- Ошибка в `draw()` не роняет приложение, а пишется в `as_log.txt`.

---

## 4. Шаг 5c-2 — ввод Z/X, `IsButtonPressed`, действие

**Цель:** удобный PC-ввод, один отклик на нажатие, меню и «использовать»
работают. Это же закрывает баг «кнопка действия не работает».

### 4.1. Маппинг

Файл: `src/engine.cpp`, `SDLScancodeForButton` → заменить на таблицу
нескольких сканкодов на кнопку:

| Логическая | PC (SDL scancode) | RetroPad (позже) |
|---|---|---|
| `BTN_UP` | `UP`, `W` | D-pad Up |
| `BTN_DOWN` | `DOWN`, `S` | D-pad Down |
| `BTN_LEFT` | `LEFT`, `A` | D-pad Left |
| `BTN_RIGHT` | `RIGHT`, `D` | D-pad Right |
| `BTN_A` | `Z` | A (огонь/подтвердить) |
| `BTN_B` | `X` | B (использовать/назад) |
| `BTN_START` | `RETURN` | Start |
| `BTN_SELECT` | `TAB`, `ESCAPE` | Select |

Важно: `BTN_A` больше **не** клавиша `A` — иначе конфликт с WASD.
`IsButtonDown` возвращает true, если нажат любой сканкод из списка.
Libretro-бэкенд позже меняет только эту таблицу.

### 4.2. Edge detection

Новый `src/input.h` (header-only, без SDL):

```cpp
class ButtonEdge {
public:
    bool Update(bool down) {           // true только в первый кадр
        const bool pressed = down && !m_prev;
        m_prev = down;
        return pressed;
    }
    void Reset() { m_prev = false; }
private:
    bool m_prev = false;
};
```

В хосте:

- `ButtonEdge m_edges[8]`;
- в начале `RunUpdate()` снять текущее состояние всех кнопок в
  `m_buttonsDown[8]` (через `HostIsButtonDown`), затем обновить edges;
- `IsButtonDown` читает `m_buttonsDown` (консистентно в течение кадра);
- `IsButtonPressed(btn)` возвращает результат edge;
- если `RunUpdate` не вызывается, снимок не нужен.
- `IsAnyButtonPressed()` — удобно для меню.

Зарегистрировать:

```angelscript
bool IsButtonPressed(int btn);
bool IsAnyButtonPressed();
```

`BTN_*` не меняются.

### 4.3. Отклик на действие

- Добавить `Print` (из 5c-1) в демо: при нажатии `X` печатать
  `"use"`, при `Z` — `"fire"`.
- В `draw()` временно показывать состояние кнопок:

```angelscript
DrawText("A:" + (IsButtonDown(BTN_A) ? 1 : 0), 4, 40, PaletteColor(15));
```

(В AngelScript нет неявного int→bool, но тернарник с int и `bool`
работает; при сомнении писать `if` и строки.)

- Проверить у ключа (1.5, 6.5): подойти, нажать `X` → `hasKey = true`,
  напечатать `"key"`. Дверь (3.5, 3.5) → `SetEntityDoorState`.
- Если действие всё ещё не срабатывает:
  1. проверить, что скрипт вызывает `BTN_B`, а не `BTN_A`;
  2. проверить фокус окна и что `SDL_PollEvent` вызывается;
  3. вывести в лог `SDL_GetKeyboardState` для `SDL_SCANCODE_X`;
  4. проверить, что `IsButtonDown` не возвращает false из-за guard
     `sc < 0 || sc > 511`.

### 4.4. Тесты 5c-2

- `tests/test_input.cpp`: `ButtonEdge` — одно нажатие даёт один `true`,
  удержание — нет, повторное нажатие — снова `true`, `Reset` работает.
- Маппинг SDL не тестируется headless; проверяется вручную по приёмке.

### 4.5. Приёмка 5c-2

- Стрелки и WASD двигают, Z/X/Enter/Tab доступны скрипту.
- В HUD видно, какие кнопки нажаты.
- `X` рядом с ключом подбирает ключ и даёт видимый отклик; у двери с
  ключом открывает.
- Удержание `X` не открывает дверь/не подбирает повторно каждый кадр —
  используется `IsButtonPressed`.
- `ctest` зелёный.

---

## 5. Шаг 5c-3 — универсальное API сущностей, мира, математики

**Цель:** скрипт может писать AI, стрельбу, подбор и взаимодействия для
любого жанра, не зная внутренностей C++.

### 5.1. Математика

Файлы: `CMakeLists.txt`, `src/engine.cpp`.

- Добавить `third_party/angelscript/src/sdk/add_on/scriptmath/scriptmath.cpp`
  в `AS_SOURCES`, include-путь add-on.
- `#include <scriptmath.h>`, вызвать `RegisterScriptMath(m_engine)`.
- В скрипте появятся `sin/cos/tan/asin/acos/atan/atan2/sqrt/abs/pow/...`
  (float-версии).
- Проверка: в `init()` напечатать `sqrt(16.0)` → 4; `atan2(1.0, 1.0)`.

### 5.2. Произвольные типы сущностей

Файлы: `src/tsrc.cpp`, `src/entities.h`, `tests/test_tsrc.cpp`,
`tests/test_entities.cpp`.

- Заменить жёсткий whitelist `IsEntityType` на проверку **имени**:
  1..32 символа, `[A-Za-z][A-Za-z0-9_]*`.
- `__entities__`, `SpawnEntity`, inline-легенда `__map__` принимают любой
  валидный идентификатор. Для неизвестного (не встроенного) типа —
  warning, не ошибка.
- Встроенные пресеты остаются для удобства и debug-цветов:
  `guard`, `dog`, `barrel`, `health`, `ammo`, `door`, `key`, `exit`.
- `DefaultHealthForType` — только для пресетов; custom-тип получает 0,
  скрипт выставляет health/params сам.

### 5.3. API сущностей

`EntityStore` (header-only, без SDL/AS):

```cpp
const Entity* At(int index) const;          // nullptr вне диапазона
const Entity* Get(int id) const;
bool  EntityExists(int id) const;
bool  TryMove(const WorldMap& map, int id, float dx, float dy, float radius = 0.25f);
int   Nearest(const std::string& type, float x, float y, float maxDist) const;
```

`TryMove`:

- движение ось-за-осью, как у игрока;
- проверяет `CellPassable` (стены, закрытые двери, `solid`-сущности);
- не двигает дверь/себя; для несуществующего id — false;
- радиус 0.25 по умолчанию.

Регистрация в скрипте:

```angelscript
bool   EntityExists(int id);
int    EntityCount();
int    EntityIdAt(int index);          // 0, если index вне диапазона
string GetEntityType(int id);
bool   TryMoveEntity(int id, float dx, float dy);
float  GetEntityParam(int id, int index);
void   SetEntityParam(int id, int index, float value);
void   SetEntityBlocking(int id, bool blocking);
bool   IsEntityBlocking(int id);
void   SetEntitySprite(int id, int textureId);
int    NearestEntity(const string &in type, float x, float y, float maxDist);
```

Существующие функции (`SpawnEntity`, `SetEntityPos`, `GetEntityPos`,
`SetEntityHealth`, `GetEntityHealth`, `RemoveEntity`, door API) остаются.

Важно для скрипта: при удалении сущности индексы `EntityIdAt` сдвигаются.
Правильный паттерн: сначала собрать id в массив, потом работать по id и
проверять `EntityExists`. Или идти с конца.

### 5.4. API мира и игрока

Новый `src/world_query.{h,cpp}` (без SDL) + регистрация:

```cpp
namespace world_query {
float CastRayWall(const WorldMap&, const EntityStore&,
                  float x, float y, float angle, float maxDist);
bool  IsWallAt(const WorldMap&, const EntityStore&, int cx, int cy);
bool  HasLineOfSight(const WorldMap&, const EntityStore&,
                     float x1, float y1, float x2, float y2);
}
```

Правила:

- стена — `map.At != 0` или выход за карту;
- закрытая дверь (`state < 0.5`) — стена;
- `solid`-сущности **не** считаются стеной для LOS/луча (это не геометрия
  мира; стрельба по ним — логика скрипта);
- `CastRayWall` — DDA/шаг по лучу, возвращает дистанцию до стены
  (или `maxDist`, если не попал).

Скриптовые обёртки:

```angelscript
bool  IsWallAt(int cx, int cy);
bool  IsCellPassable(int cx, int cy);
float CastRay(float x, float y, float angle, float maxDist);
bool  HasLineOfSight(float x1, float y1, float x2, float y2);

void  SetPlayerPos(float x, float y);
float GetPlayerAngle();
void  SetPlayerAngle(float angle);       // нормализация в [0, 2*pi)
```

`RaycastEntity` в C++ **не добавляем**: перебор сущностей + LOS — это
игровая логика, она остаётся в скрипте. В демо будет скриптовая функция
`PickEntityAlongRay()`.

### 5.5. Тесты 5c-3

- `test_entities`:
  - custom-тип (`npc`) спавнится и существует;
  - `EntityIdAt`/`EntityCount`/`EntityExists`;
  - `TryMove` блокируется стеной, закрытой дверью, `solid`-сущностью;
  - после `SetEntityBlocking(false)` проходит;
  - `Nearest` находит ближайшего нужного типа;
  - параметры и health.
- `test_world_query` (новая цель):
  - `CastRayWall` в пустой комнате, в стену, мимо стены;
  - закрытая/открытая дверь;
  - `HasLineOfSight` через угол, через дверь;
  - выход за карту;
  - `IsWallAt`/`IsCellPassable`.
- `test_tsrc`: custom-тип в `__entities__` и в легенде `G=npc`.

### 5.6. Приёмка 5c-3

- Скрипт без хардкода ID перечисляет сущности, двигает guard к игроку,
  проверяет LOS, стреляет по ближайшему врагу в конусе.
- `barrel` блокирует движение только если скрипт вызвал
  `SetEntityBlocking(id, true)`.
- `ctest` зелёный.

---

## 6. Шаг 5c-4 — уровни и переходы

**Цель:** несколько уровней в одном картридже; переход не пересобирает
модуль и сохраняет hp/ammo/keys.

### 6.1. Единый формат и роли файлов

Один формат секций (`__section__`) и один парсер (`tsrc.cpp`) для всех
файлов. Роль файла определяется не расширением, а тем, откуда на него
сослались:

| Роль | Подключение | Когда читается | Разрешённые секции |
|---|---|---|---|
| корень | `main.tsrc` | старт / cartridge reload | `__meta__`, `__include__`, `__code__`, `__atlases__`, `__textures__`, `__sprites__`, `__map__`, `__entities__`, `__floors__`, `__ceilings__`, `__levels__` |
| статический фрагмент | путь в `__include__` | сразу при сборке картриджа, рекурсивно | `__include__`, `__code__`, `__atlases__`, `__textures__`, `__sprites__` |
| уровень | `имя = путь` в `__levels__` | лениво, при `LoadLevel` | `__spawn__`, `__map__`, `__entities__`, `__floors__`, `__ceilings__` |

- `__meta__` и `__levels__` — только в корне.
- `__meta__` и `__code__` в корне обязательны (как сейчас); `update`,
  `init`, `draw` определяет только корневой `__code__`.
- `__map__`/`__entities__`/`__floors__`/`__ceilings__` в статическом
  фрагменте — ошибка: это данные уровня, его надо объявить в `__levels__`.
- `__code__`/`__atlases__`/`__textures__`/`__sprites__`/`__include__` в
  уровне — ошибка: код и ресурсы общие для всех уровней.
- `__spawn__` — только в уровне.
- Секция, известная в другой роли, — ошибка с подсказкой; полностью
  неизвестная секция — warning (как сейчас).
- Расширения — соглашение, парсер их не проверяет: `.tsrc` для корня,
  `.tsinc` для фрагментов, `.tslvl` для уровней (можно и `.tsrc`).

### 6.2. `__include__` — статические фрагменты

```text
__include__
# Пути относительно файла, в котором написана секция.
# Порядок = порядок слияния.
atlases/world.tsinc
logic/guard.tsinc
logic/items.tsinc
```

- `#`-комментарии и пустые строки; одна строка — один путь. Путь
  абсолютный или относительный к каталогу текущего файла.
- Вложенные `__include__` разрешены (depth-first). Лимит глубины — 8,
  суммарно — 64 файла.
- Цикл (файл уже есть в стеке) — ошибка; повторный include того же файла
  вне стека — warning и пропуск (идемпотентность).
- Отсутствующий файл, пустой путь, превышение лимита — ошибка загрузки.
- Ошибки форматируются как `path:line: ...` (в `Section`/`SourceLine`
  добавляется имя файла).

Правила слияния (сначала корень, затем include'ы depth-first в порядке
объявления):

- `__code__` — конкатенация. Сначала корневой `__code__`, затем фрагменты
  (depth-first в порядке объявления). AngelScript видит все глобальные
  объявления модуля, поэтому порядок влияет только на инициализацию
  глобальных переменных. `init()`/`update()`/`draw()` определяет только
  корень; фрагменты содержат хелперы, константы и типы.
  Каждый фрагмент передаётся в `CScriptBuilder` отдельной секцией со своим
  именем файла — ошибки компилятора указывают на реальный файл и строку.
- `__atlases__` — декларации собираются со всех файлов, затем один раз
  раздаются ID. Корень идёт первым, чтобы номера его атласов не менялись
  от добавления include'ов (важно для raw-ID легенд и `TILE_*`).
  Имена глобально уникальны; `start:N` учитывается; пересечения диапазонов
  и нехватка ID 1..255 — ошибка. Путь PNG считается от каталога фрагмента
  (`AtlasDecl::baseDir`), а не от корня; `tile:N` по умолчанию берётся из
  `__meta__.atlas_tile` корня.
- `__textures__` — объединяются; дубликат id — ошибка.
- `__sprites__` — объединяются после всех атласов; `name:tile` разрешается
  по общему списку атласов; дубликат типа — ошибка.

`Cartridge::sourceFiles` хранит resolved-пути всех включённых файлов
(без корня и без уровней) — используются в `ClassifyChange` и тестах
(hot-reload не реализован: правки применяются перезапуском хоста).

Пример фрагмента с атласом:

```text
# atlases/world.tsinc
__atlases__
walls = atlas.png
brick = ascii 16
ffffffffffffffff
ff00ff00ff00ff00
...
```

Пример фрагмента с логикой:

```text
# logic/guard.tsinc
__code__
const float GUARD_SPEED = 1.2;

void GuardUpdate(int id, float dt)
{
    ...
}
```

Как выглядит корень:

```text
# main.tsrc
__meta__
title: TasySole Demo
...

__include__
atlases/world.tsinc
logic/guard.tsinc

__levels__
start  = level1
level1 = levels/level1.tslvl
level2 = levels/level2.tslvl

__code__
void update(float dt)
{
    ...
    GuardUpdate(guardId, dt);
}
```

### 6.3. `__levels__` и файл уровня

`__levels__` в корне:

```text
__levels__
start  = level1
level1 = levels/level1.tslvl
level2 = levels/level2.tslvl
```

- `#`-комментарии, пустые строки.
- Имена — идентификаторы (≤ 32 символов); файлы — пути относительно
  `main.tsrc`.
- Дубликат имени → ошибка загрузки.
- `start` обязателен, если есть `__levels__`; ссылается на существующее имя.
- Нет `__levels__` → уровни недоступны, работает базовый `__map__` корня.
- Лимит уровней — 64 (см. TDD §13).

Файл уровня — тот же формат секций, но свой whitelist:

```text
__spawn__                # опционально: x/y/angle
x: 1.5
y: 1.5
angle: 0

__map__                  # обязательно
@=walls:1
................
@..............@
...

__entities__             # опционально
guard 5.5 3.5 60
dog 9.5 6.5
barrel 6.5 2.5
health 2.5 6.5
ammo 12.5 1.5
key 1.5 6.5
door 8.5 4.5 0
exit 14.5 7.5

__floors__               # опционально
FULL=walls:5

__ceilings__             # опционально
FULL=walls:8
```

- `__map__` обязателен. `__entities__`/`__floors__`/`__ceilings__` — как в
  корне.
- Ссылки `name:tile` в легендах разрешаются через атласы **базового**
  картриджа (передаются в парсер). Неизвестное имя — ошибка.
- `__spawn__` опционален; без него — первая свободная клетка (как сейчас).
  Ключи `x`, `y`, `angle`; неизвестный ключ — warning.
- `exit` — просто маркер; куда переходить, решает скрипт (по
  `GetLevelName()` или своему состоянию). Никаких «магических» параметров.
- Секции `__code__`, `__atlases__`, `__textures__`, `__sprites__`,
  `__include__`, `__meta__`, `__levels__` в уровне — ошибка с подсказкой,
  где их объявлять.
- Неизвестная секция — warning.

### 6.4. Парсер и типы

Файлы: `src/tsrc.{h,cpp}`.

```cpp
struct CodePart {
    std::string file;   // имя для CScriptBuilder и ошибок
    std::string text;
};

struct AtlasDecl {
    // ... существующие поля ...
    std::string baseDir; // каталог фрагмента для file (PNG)
};

struct LevelDecl {
    std::string name;
    std::string file;
};

struct Level {
    std::string name;
    WorldMap map;
    std::vector<Entity> entities;
    std::vector<uint8_t> floors;
    std::vector<uint8_t> ceilings;
    bool hasFloors = false;
    bool hasCeilings = false;
    bool hasSpawn = false;
    float spawnX = 1.5f;
    float spawnY = 1.5f;
    float spawnAngle = 0.0f;
};
```

- `Cartridge` получает:
  - `std::vector<CodePart> codeParts;` — для `BuildModule` (по секции на
    файл, реальные имена);
  - `std::string code;` — конкатенация (для `ClassifyChange` и тестов);
  - `std::vector<std::string> sourceFiles;` — resolved-пути include-файлов;
  - `std::vector<LevelDecl> levels; std::string startLevel;`
- `AtlasDecl::baseDir` участвует в `operator==` (перенос атласа между
  файлами — CodeOnly reload).
- `LevelDecl` получает `operator==` (сравнение `levels` в
  `ClassifyChange`).
- Публичные функции:
  - `bool ParseCartridge(const std::string& text, Cartridge& out,
    std::string& error, const char* baseDir = nullptr);` — рекурсивно
    читает `__include__` относительно `baseDir`; при ошибке `out` не
    меняется.
  - `bool LoadCartridge(const char* path, Cartridge& out, std::string& error);`
  - `bool ParseLevel(const std::string& text, Level& out, std::string& error,
    const char* baseDir,
    const std::vector<AtlasDecl>& inheritedAtlases);`
  - `bool LoadLevelFile(const char* path, Level& out, std::string& error,
    const std::vector<AtlasDecl>& inheritedAtlases);`
- `ParseLevels` (разбор секции `__levels__`) остаётся внутренним: он
  вызывается из `ParseCartridge` и складывает `LevelDecl` + `startLevel`.
- Порядок сборки корня и фрагментов:
  1. разобрать все файлы на секции (рекурсивно раскрыть `__include__`);
  2. собрать все `__atlases__` и раздать ID;
  3. разобрать `__map__`/`__entities__`/`__floors__`/`__ceilings__` корня;
  4. собрать `__sprites__` и разрешить `name:tile`;
  5. собрать `__code__` (корень, затем фрагменты) и `__textures__`.
- `ClassifyChange`: изменение `levels`/`startLevel` → `Full`; изменение
  `code` (конкатенации)/`textures`/`atlases`/`sprites` → `CodeOnly`;
  `codeParts` и `sourceFiles` не участвуют в классификации.
- Лимиты: уровней — 64, имя типа/уровня ≤ 32 символов, глубина include —
  8, файлов include — 64, файл — 10 МБ.
- Ошибки: `path:line: message`; для ошибок, не привязанных к строке
  (например, «нет `__map__`»), — `path: message`.

### 6.5. Хост, hot-reload и CMake

Примечание: механизм `TryReload`/hot-reload не реализован — хост
перезапускается при правках картриджа. Ниже описано проектное поведение;
реализованы `LoadLevel`/`GetLevelName`/`GetLevelGeneration`, `BuildModule`
по `codeParts` и `ClassifyChange` (утилита, `test_tsrc`).

Файлы: `src/engine.{h,cpp}`, `src/main.cpp`, `CMakeLists.txt`.

Состояние:

- `Level m_activeLevel; int m_levelGeneration = 0; std::string m_levelPath;`
- `uint64_t m_levelMtime = 0;`
- `std::map<std::string, uint64_t> m_sourceMtimes;` — корень + include-файлы.
- `const WorldMap& Map() const` → `m_activeLevel.map` (или базовый
  `m_cartridge.map`, если активного уровня нет).
- `Floors()/Ceilings()` → активного уровня; `main.cpp` больше не берёт
  `CartridgeData().floors/ceilings`.
- `Entities()` → `g_entities.All()` (как сейчас).

`bool LoadLevel(const std::string& name)`:

1. найти `LevelDecl`; нет — лог + false;
2. `LoadLevelFile` атомарно; ошибка — лог + false, текущий уровень цел;
3. `m_activeLevel = level; m_levelPath = path;
   m_levelMtime = FileMtime(path); ++m_levelGeneration;`
4. `g_entities.LoadCartridge(level.entities);`
5. игрок в `spawn` уровня (или первая свободная клетка);
6. модуль и текстуры **не трогать**.

Регистрация:

```angelscript
bool   LoadLevel(const string &in name);
string GetLevelName();
int    GetLevelGeneration();
```

- `GetLevelName()` — имя активного уровня или `""`, если уровня нет.
- `GetLevelGeneration()` увеличивается при каждом успешном `LoadLevel`
  (включая стартовый уровень).

Стартовый уровень:

- при первом успешном `LoadCartridge`, если есть `__levels__.start`,
  применить его после сборки модуля и до `init()`;
- при `Full` reload — применить `start` (или базовый `__map__`, если
  уровней нет; тогда `m_activeLevel` очищается);
- при `CodeOnly` — **не трогать** активный уровень.

`TryReload`:

- сравнивать mtime корня и всех `m_cartridge.sourceFiles`; изменение
  любого → перечитать и пересобрать картридж целиком (include-ы
  статические). Снимок mtime обновлять до разбора, чтобы ошибка не
  спамила каждый кадр; исправление файла меняет mtime и снова триггерит
  reload;
- `ClassifyChange` сравнивает **базовый** `m_cartridge` с новым; активный
  уровень не участвует;
- при `CodeOnly` игрок, сущности и активный уровень сохраняются; при
  `Full` — стартовый уровень и spawn;
- при `None` обновить `sourceFiles`/`m_sourceMtimes`, модуль не трогать;
- atlas PNG — как сейчас: mtime → перечитать только текстуры;
- hot-reload `.tslvl`: если `m_levelPath` непустой и его mtime изменился —
  перечитать только уровень (`LoadLevelFile`), модуль и глобалы скрипта
  сохранить; игрока в spawn (карта могла поменяться); ошибка — оставить
  старый уровень;
- после `LoadLevel`/успешного reload уровня обновить `m_levelMtime`.

`BuildModule`:

- принимает `const std::vector<CodePart>&`;
- каждая непустая часть добавляется отдельной секцией
  `AddSectionFromMemory(part.file.c_str(), ...)`;
- `update(float)` обязателен, `init()`/`draw()` — опциональны (как сейчас).

`main.cpp` передаёт `engine.Map()`, `engine.Floors()`,
`engine.Ceilings()`, `engine.Entities()`, `engine.CartridgeData().sprites`.

CMake:

- копировать `levels/`, `atlases/`, `logic/` (или общий `content/`) рядом
  с exe (POST_BUILD): `copy_directory` для каталогов,
  `copy_if_different` для `main.tsrc`;
- добавить тестовую цель `test_levels` (tsrc.cpp + texture.cpp, без SDL).

### 6.6. Тесты 5c-4

`tests/test_levels.cpp`:

- валидный `__levels__` + `.tslvl` (map/entities/floors/ceilings/spawn);
- дубликат имени, отсутствующий `start`, ссылка на несуществующий файл;
- битая карта/несовпадение сеток — ошибка;
- `name:tile` из базового атласа;
- неизвестная секция — warning; `__code__` в уровне — ошибка;
- `__spawn__` и fallback на первую свободную клетку;
- `exit` как обычная сущность;
- применение уровня: `EntityStore::LoadCartridge` + spawn игрока
  (headless, без AngelScript/SDL).

`test_tsrc` (include):

- корень + `__include__` с атласом и кодом собираются; `sourceFiles`
  содержит resolved-пути фрагментов;
- отсутствующий, циклический и повторный include; лимит глубины;
- общий список атласов: дубликат имени и пересечение `start:` между
  файлами — ошибка;
- код: порядок частей, `codeParts[].file`, `init`/`update` только в корне;
- `ClassifyChange`: правка include-кода → `CodeOnly`; изменение
  `levels`/`startLevel` → `Full`;
- ошибка в include не меняет выходной `Cartridge`.

`test_entities`: сущности из уровня.

### 6.7. Приёмка 5c-4

- В игре два уровня, переход через `exit`.
- При переходе hp/ammo/keys (глобалы скрипта) сохраняются.
- Правка `__code__` (Ctrl+S) не телепортирует на уровень 1: остаётся
  активный уровень, позиция игрока сохраняется.
- Правка include-файла с `__code__`/`__atlases__` сохраняет активный
  уровень и позицию игрока (`CodeOnly`).
- Ошибка в include-файле не ломает текущий картридж.
- Правка `.tslvl` перезагружает уровень без пересборки модуля.
- `ctest` зелёный.

---

## 6.8. Шаг 5c-4a — UTF-8, кириллица, пропорциональный шрифт

**Цель:** меню, диалоги и HUD на русском без внешних файлов шрифта и без
зависимости от локали — так, чтобы тот же код собирался в libretro-ядро.

### 6.8.1. Шрифт (`src/font.h`)

- `struct Glyph { uint32_t cp; uint8_t w; uint8_t rows[8]; }`; таблицы
  `kAscii[95]` и `kExtra[]` — `inline constexpr`, данные лежат в `.rodata`.
- Пропорциональные ширины 1..6 px + 1 px зазор. Ячейка 8 px: строки 0..6 —
  тело (капитальная высота), строка 6 — базовая линия, строка 7 — выносные
  (`g`, `j`, `p`, `q`, `y`, `р`, `у`, `ф`, `ц`, `щ`).
- Нижний регистр — x-height строки 2..6; `б`/`ф` — с ascender'ом.
- Покрытие: ASCII 32..126, `U+0401`, `U+0410..U+044F`, `U+0451`,
  `U+00AB`, `U+00BB`, `U+2013`, `U+2014`, `U+2026`; остальное → `?`.
- ASCII-ширины сохранены (`"AB"` = 11), чтобы не ломать существующие
  HUD-раскладки и тесты.

### 6.8.2. Текст (`src/hud.cpp`)

- `NextCodepoint()` — ручной UTF-8 декодер: 1..4 байта, overlong/суррогат/
  обрезанная последовательность → один `U+FFFD`, без чтения за `'\0'`.
- `DrawText` рисует по кодовым точкам, поддерживает `\n`, clip по буферу;
  `TextWidth` суммирует `w + kGlyphSpacing` по строке (максимум из строк);
  `TextHeight(text, scale)` — число строк × 8 px × scale.
- API скрипта не менялся: картридж просто пишет UTF-8 в `DrawText`;
  добавлен `int TextHeight(int scale)` для вёрстки меню/диалогов.

### 6.8.3. Демо и инструменты

- `main.tsrc::draw()` — русский HUD (`ЗДОРОВЬЕ`, `КЛЮЧ`, `УРОВЕНЬ`).
- `tools/font_preview.cpp` + цель `font_preview` (не в `ctest`): печатает
  глифы `#`/`.` с разделителем `|`, удобно проверять формы и выравнивание.

### 6.8.4. Приёмка 5c-4a

- `test_hud`: пропорциональные ширины, UTF-8/кириллица, `Ё`/`Й`, выносные,
  битые и 4-байтовые последовательности, целостность таблиц — PASS.
- `"AB"` = 11 px; `TextWidth("Привет")` = 35 (не байтовая длина 12×6−1).
- В игре HUD читается по-русски, кириллица не распадается на `?`.
- Полный `ctest` — 10/10 PASS.
- Документация: `TDD.txt` §8.6/§13, `progress.md`, этот шаг.

---

## 7. Шаг 5c-5 — демо-игра в `main.tsrc`

**Цель:** доказать, что играбельный прототип собирается **скриптом**.

### 7.0. Статус (5c-5a, 5c-5b выполнено)

Готово (по решению пользователя — сначала меню, без доп. врагов/патронов):

- Меню: `MODE_MENU`, пункты «СТАРТ ИГРЫ»/«ОПЦИИ»; выбор — те же кнопки,
  что и для передвижения (`BTN_UP`/`BTN_DOWN`), подтверждение — кнопка
  выстрела (`BTN_A`/Z). Визуализация выбора — стрелка `arrow_8x8.txt`
  (атлас `arrow`, тайл 1) над выбранным пунктом.
- Экран «ОПЦИИ» пока один пункт — «НАЗАД» (`BTN_A` — назад в меню).
- `startGame()` — `LoadLevel("level1")`, `MODE_PLAY`.
- Вспышка попадания: любой враг, по которому попал выстрел, получает эффект
  `explosion_8x8.txt` (2 кадра, атлас `boom`), удаление через 0.2 c.
- Багфикс level1: guard и barrel стояли в клетках столбов `C=5` (guard не
  двигался и был невидим для LOS) — перенесены в свободные клетки
  (guard 2.5 4.5, barrel 4.5 2.5); `test_tsrc` сверяет позиции.
- NPC-диалог (5c-5b): `MODE_DIALOG` — X (`BTN_B`) рядом с NPC (< 1.0)
  открывает диалог: нижняя половина экрана затемнена
  (`DrawRect(0, 100, 320, 100, 0x99000000)`, сквозь неё виден мир), текст
  «привет, я NPC» и кнопки «Выбор1»/«Выбор2»; выбор — `BTN_UP`/`BTN_DOWN`,
  подтверждение — `BTN_A` (Z). Каждое нажатие кнопки выводится в консоль
  (`Print`) и закрывает диалог — управление возвращается к передвижению.
  Спрайт NPC: атлас `npc = ascii 16` (1 тайл, startId 75), сущность
  `npc 1.5 3.5` в level1 (всего 7 сущностей).
- Цветовая схема (Sweetie16): основной текст — белый (12), выбранный вариант
  — жёлтый (4) + стрелка, неактивный — синий (9); применяется к меню,
  экрану «ОПЦИИ» и диалогу.

Осталось (демо-контент, скрипт без изменений движка): победа (exit level2,
MODE_WIN + джингл `win`), патроны (счётчик + HUD), dog,
2–4 guard / 2–3 barrel (§7.1), HUD-перекрестие и вспышка урона.

### 7.1. Контент

- `assets/atlas.png`/именованные атласы: стены, пол, потолок, спрайты.
- Спрайты (ASCII или атлас): guard, dog, barrel, health, ammo, key, door,
  exit, оружие в HUD, 2 кадра ходьбы (по возможности).
- Два уровня `levels/level1.tslvl`, `levels/level2.tslvl` 16×16/20×20.
- В уровнях: 2–4 guard, 1 dog, 2–3 barrel, pickups, key, door, exit.

### 7.2. Скрипт (структура)

```angelscript
// Состояние игры
enum { MODE_MENU, MODE_PLAY, MODE_PAUSE, MODE_DEAD, MODE_WIN }
int   mode = MODE_MENU;
int   hp = 100;
int   ammo = 24;
bool  hasKey = false;
float fireCd = 0;
// AI-состояние по id: массивы/структуры скрипта
```

Функции:

- `startGame()` — сброс, `LoadLevel("level1")`, `mode = PLAY`;
- `onLevelLoaded()` — инициализация уровня: пересканировать сущности,
  собрать массивы guard/dog/barrel/pickups, выставить HP,
  `SetEntityBlocking(barrel, true)`;
- `updatePlayer(dt)` — движение/поворот, огонь, использование;
- `updateEnemies(dt)` — AI (LOS, дистанция, cooldown, `TryMoveEntity`);
- `shoot()` — трата патрона, скриптовый луч по сущностям + `HasLineOfSight`,
  урон/удаление;
- `use()` — `NearestEntity("key"/"health"/"ammo"/"door"/"exit", ...)`;
- `update(dt)` — switch по `mode`, фиксированный порядок;
- `draw()` — HUD/меню/пауза/смерть/победа.

Правила:

- стрельба — `IsButtonPressed(BTN_A)`, использование — `BTN_B`;
- огонь с cooldown, патроны, урон;
- guard: idle → alert при LOS + дистанции; движение к игроку; выстрел с
  cooldown; dog — быстрый melee; barrel — статичный, ломается от выстрела;
- AI throttle: LOS/пересканирование не каждый кадр (например, 10 Гц),
  движение — каждый кадр;
- при смерти `mode = DEAD`, `Z` → меню;
- `exit` → следующий уровень или `WIN`;
- HUD: HP, ammo, key, crosshair, вспышка урона (DrawRect с alpha);
- меню: заголовок, `Z` — старт; пауза `SELECT` (Esc/Tab).

### 7.3. Приёмка 5c-5

- Меню → игра → уровень 1 → уровень 2 → победа.
- Враги видят/преследуют/стреляют; игрок стреляет, тратит патроны,
  подбирает health/ammo/key, открывает дверь.
- Смерть и рестарт; пауза.
- HUD читается, мини-карта не мешает (или выключена).
- Нет ошибок в `as_log.txt`, 60 fps.

---

## 7a. Шаг 6a — процедурный звук и музыка из кода (выполнен)

**Статус:** выполнен. Пользователь поставил звук до 5c-6: сначала SFX и
музыка из текста, затем полировка и web. Реализовано: `src/music.{h,cpp}`,
`src/audio.{h,cpp}`, `src/audio_device.{h,cpp}`, секция `__music__` в
`tsrc`, API в AngelScript, песни/триггеры в `main.tsrc`, `tests/test_audio.cpp`
и дополнения `tests/test_tsrc.cpp`; `ctest` 13/13 PASS. `music.png` (6b),
web-аудио и libretro-аудио — не в этом шаге. Промпт для агента был
`prompt_6a_audio.md`; архитектура — `TDD.txt` §9.

**Зачем.** До этого шага игра была полностью немая. Нужен звук без
внешних ассетов:
выстрел, попадание, подбор, дверь, меню и фоновая музыка, которую автор
пишет текстом в картридже. Это проверяет философию «всё в `.tsrc`» и
готовит 6b (`music.png`) и web/libretro-аудио.

**Границы.** Только процедурный синтез и трекерный текст. Никаких `.wav`,
`.ogg`, `sfx.png`; `music.png` не читается. C++ не решает, какой звук
играть: события и вызовы — в `main.tsrc`.

### 7a.1. Формат `__music__`

Секция разрешена в корневом `.tsrc` и в `.tsinc`-фрагментах (как
`__atlases__`/`__sprites__`); в `.tslvl` — ошибка. Порядок: корневая
секция первой, затем фрагменты depth-first в порядке `__include__` (как
`__code__`).

```text
__music__
# комментарии — '#'
# заголовок: name=<id> [bpm=<30..300>] [loop=0|1]
name=dungeon bpm=120 loop=1
# трек: <имя> <волна> <ячейки...>
# волны: sq | tri | saw | sin | nz
lead    sq   C4 .  E4 .  G4 .  E4 .  C5 .  ~  ~  .  .  .  .
pad     tri  .  .  .  .  C3 .  .  .  .  .  .  .  C3 .  .  .
bass    saw  C2 .  .  .  G1 .  .  .  C2 .  .  .  G1 .  .  .
drums   nz   k  .  s  .  k  k  s  .  k  .  s  .  k  k  s  o
```

- Заголовок: `name=` обязателен; `bpm` по умолчанию — `__meta__.bpm`
  (120), допустим 30..300; `loop` — `0/1/on/off/true/false`, по умолчанию
  `1`. Неизвестный ключ — warning.
- Трек: имя (уникальное в песне), волна, 1..256 ячеек. ≤8 треков. Треки
  разной длины дополняются паузами до длины песни (максимум по трекам),
  без индивидуального зацикливания.
- Ячейки: `.` — пауза; `~` — продлить предыдущую ноту/аккорд на 16-ю;
  нота `[A-G][s|b]?[0-8]` (`C4` = MIDI 60, `Fs5`, `Bb3`); аккорд до 4 нот
  через `+` (`C4+E4+G4`); барабаны `k/s/h/o` (бочка/снейр/закрытый
  хэт/открытый хэт) — только в `nz`.
- Шаг = `60 / bpm / 4` секунды. Имя песни уникально во всей библиотеке.
- Ошибки — `file:line`; лимиты: ≤8 песен, ≤8 треков, ≤256 шагов.

### 7a.2. Слои и файлы

- `src/music.{h,cpp}` — без SDL/I/O: `MusicSource`, `Song`, `MusicTrack`,
  `SongLibrary`, `ParseSongs(sources, defaultBpm, ...)`. `tsrc.h` хранит
  `Cartridge::music` как `std::vector<MusicSource>`.
- `src/audio.{h,cpp}` — без SDL/I/O: PCM 22050 Гц/S16/моно, ADSR, банк
  инструментов/сэмплов, 8 SFX-каналов, 1 музыкальный трек, ленивый рендер
  песни, ресемплинг в частоту устройства, громкости.
- `src/audio_device.{h,cpp}` — SDL2 queue (`SDL_QueueAudio`), `Pump(dt)` из
  `main.cpp`; ошибка аудио не фатальна.
- `src/engine.{h,cpp}` — `AudioSystem m_audio`, `Audio()`; регистрация API
  и констант; `ParseSongs` до `init()`; ошибка `__music__` → лог и игра
  без музыки, не краш.
- `tests/test_audio.cpp` — headless-тесты; `tests/test_tsrc.cpp` —
  секция в корне/фрагменте и запрет в `.tslvl`.

### 7a.3. API

```angelscript
const int WAVE_SQUARE   = 0;
const int WAVE_TRIANGLE = 1;
const int WAVE_SAW      = 2;
const int WAVE_SINE     = 3;
const int WAVE_NOISE    = 4;

int  Instrument(int wave, float a, float d, float s, float r); // 1..32
int  Note(int instrument, int note, float seconds);            // 1..64
int  Hit(int wave, float freqStart, float freqEnd, float seconds); // 1..64
void PlaySound(int sampleId);
bool PlayMusic(const string &in name);
void StopMusic();
void SetMusicTempo(float bpm);     // 30..300, пере-рендер текущей
void SetMasterVolume(float v);     // 0..1
```

- `Instrument` — волна + ADSR (a/d/r в секундах, s — уровень 0..1).
- `Note` — рендер одного сэмпла в банк (22050, S16), `seconds` клампится
  0.01..2.0, MIDI 12..119.
- `Hit` — тон/шум со сдвигом частоты `f0→f1` и спадом; `f0/f1` 20..12000 Гц.
- `PlaySound` — 8 каналов; свободный, иначе вытесняется самый старый.
- `PlayMusic` — по имени из `__music__`; неизвестное имя → `false`,
  текущая музыка не меняется. Песня рендерится один раз при первом
  запуске и кэшируется; `loop` зацикливает; `SetMusicTempo` пере-рендерит
  текущую и запоминает темп для следующей.
- Ноты-константы: `C0..B8` в энгармонических вариантах (`Cs`/`Db`,
  `Fs`/`Gb`, `As`/`Bb` и т.д.). В AngelScript нет `F#5` — писать `Fs5`.
- Отклонение от старого наброска TDD: `PlayMusic` принимает **имя
  строкой**, а не handle `Song`; `Song` — внутренний тип.

### 7a.4. Синтез и микс

- Внутренний формат — 22050 Гц, S16, моно. `Render(frames, outRate, out)`
  отдаёт ровно `frames` сэмплов, ресемплинг линейной интерполяцией с
  дробным курсором.
- Уровни: master 0.8, music 0.55, sfx 0.9; сумма с насыщением в int16.
- Барабаны: `k` sine 120→45 Гц 0.12 с; `s` noise 0.10 с; `h` noise 0.03 с;
  `o` noise 0.20 с. Шум — фиксированный xorshift (детерминизм для тестов).
- Лимиты: 32 инструмента, 64 сэмпла, банк ≤1 МБ PCM, все песни ≤8 МБ PCM;
  при превышении — warning и отказ, не краш.
- `AudioDevice`: `AUDIO_S16SYS`, 1 канал, `samples=1024`, частота 48000
  (или фактическая `have.freq`); очередь не длиннее ~0.25 с; `Pump` без
  `SDL_Delay`.
- `main.cpp`: `AudioDevice::Init(engine.Audio())` после `engine.Init`,
  `Pump(kDt)` после `RunUpdate`, `Shutdown` до `engine.Shutdown`.

### 7a.5. Демо в `main.tsrc`

- `__music__`: `menu` (bpm 90, loop, tri/sin/sq) и `dungeon` (bpm 120,
  loop, sq lead + tri pad + saw bass + nz drums); опционально `win`.
- `init()`: инструменты и сэмплы (`sShoot`, `sHit`, `sPickup`, `sDoor`,
  `sMenu`, `sSelect`), затем `PlayMusic("menu")`.
- `startGame()`: `PlayMusic("dungeon")`.
- Триггеры: смена пункта меню, подтверждение/назад/выбор в диалоге,
  открытие диалога, выстрел (до проверки попадания), попадание,
  уничтожение, ключ, дверь, переход уровня.
- HUD/опции не меняются; `SetMasterVolume` в игре не вызывать.

### 7a.6. Тесты

`test_audio` (без SDL): парсер (ноты/бемоли/аккорды/`~`/барабаны/ошибки/
лимиты/несколько источников), синтез (ADSR, длина, детерминизм шума),
ресемплинг (ровно N кадров на 22050/48000), 8 каналов и вытеснение,
музыка (play/stop/loop/темп/неизвестное имя), master volume 0 → тишина.
`test_tsrc`: `main.tsrc` содержит `__music__`; фрагмент добавляет песню;
`.tslvl` с `__music__` — ошибка. Старые тесты не ломать.

### 7a.7. Приёмка

- `ctest`: все старые цели + `test_audio` — PASS.
- В игре слышны меню/выстрел/попадание/ключ/дверь/переход; музыка в меню и
  на уровнях, зацикливается, меняется при старте.
- `as_log.txt` без ошибок `[music]`; fps 60; звук не влияет на тайминг.
- В `music`/`audio` нет SDL; бинарных ассетов нет.

### 7a.8. Риски / грабли

- SDL queue: без накопителя кадров и ограничения очереди — щелчки и
  растущая задержка.
- Ресемплинг: курсор `double`, иначе на 48000 будет дрейф/артефакты.
- `#` в нотах недопустим в AngelScript: `F#5` → `Fs5`, `Bb3` → `As3`/`Bb3`.
- `init()` вызывается один раз: сэмплы создавать только там, не в `update()`.
- `LoadLevel` не сбрасывает аудио: музыка живёт всю сессию, `PlayMusic`
  вызывать в `startGame()`, а не в каждом уровне.
- Ошибка `__music__` не должна ронять картридж: лог `file:line`, игра без
  музыки.
- `__music__` не должна попадать в `__textures__`/`ApplyCodeTextures`.
- Дефолтное устройство: на Windows `SDL_OpenAudioDevice("")` может дать
  "No such device" при наличии устройств (системный дефолт — Bluetooth
  A2DP, waveOut-драйвер SDL его не открывает). Фолбэк: открыть первое
  из `SDL_GetNumAudioDevices`/`SDL_GetAudioDeviceName` по имени.

**Порядок.** `music` + тесты парсера → `tsrc` → `audio` + тесты микшера →
`audio_device`/CMake/`main.cpp` → `engine` API → `main.tsrc` → сборка/ctest →
документация.

**Файлы.** `src/music.{h,cpp}`, `src/audio.{h,cpp}`,
`src/audio_device.{h,cpp}`, `src/tsrc.{h,cpp}`, `src/engine.{h,cpp}`,
`src/main.cpp`, `CMakeLists.txt`, `main.tsrc`, `tests/test_audio.cpp`,
`tests/test_tsrc.cpp`, `TDD.txt`, `progress.md`, `scripting_doc.md`.

**Отчёт.** Изменённые файлы, API, формат `__music__`, песни/триггеры,
новые тесты, результат `ctest`, ручная проверка (что слышно), грабли.

---

## 8. Шаг 5c-6a — хук `onLevelLoaded()`

**Статус:** выполнен. Хук ищется в `BuildModule` как `draw()`
(неверная сигнатура — warning + игнор), вызывается на собственном
контексте `m_hookCtx` после каждой успешной `LoadLevel` (включая
стартовый уровень и fallback-карту; порядок при старте — `init()` →
хук), рекурсивный `LoadLevel()` отклоняется флагом `m_inOnLevel`.
Цикл HP стражей перенесён из `update()` в `onLevelLoaded()` в
`main.tsrc`; тесты — `tests/test_onlevel.cpp` (ctest `test_onlevel`),
`ctest` — 14/14 PASS.

**Цель.** Новый API движка: метод скрипта, вызываемый движком после каждой
успешной загрузки уровня. Инициализация уровня (HP врагов, блокировки,
состояние AI) переезжает из пофреймового `update()` в выделенный вызов.

**API.**
- `void onLevelLoaded()` — опциональная функция (как `draw()`): нет функции —
  ничего не происходит; неверная сигнатура — warning + игнор; ошибка внутри —
  лог, приложение не роняется.
- Движок вызывает её после каждой успешной `ScriptEngineHost::LoadLevel`,
  включая стартовый уровень.
- Порядок при старте хоста: картридж → `init()` → стартовый уровень →
  `onLevelLoaded()`.
- Рекурсивный `LoadLevel()` внутри `onLevelLoaded()` запрещён: движок
  отклоняет его с ошибкой (защита от бесконечного цикла).

**Реализация.**
- `BuildModule` (`src/engine.cpp`): поиск `onLevelLoaded` как для `draw()`
  (сигнатура `void onLevelLoaded()`, без аргументов).
- `ScriptEngineHost`: член `m_onLevelFn`; вызов после `ResetPlayerToSpawn()`
  в `LoadLevel`; флаг `m_inOnLevel` — защита от рекурсии.
- Стартовая загрузка: `LoadCartridge` вызывает `LoadLevel(startLevel)`
  без хука, затем `init()`, затем хук для стартового уровня (порядок
  `init()` → `onLevelLoaded()`).

**Демо.** Цикл «каждый кадр ставим guard'ам HP=100» из `update()`
(`main.tsrc`) переезжает в `onLevelLoaded()`.

**Тесты.**
- Хост-тесты: картридж с `onLevelLoaded()` — вызов при стартовой загрузке и
  при `LoadLevel`; без функции — без ошибок; неверная сигнатура — warning;
  рекурсивный `LoadLevel` внутри хука — ошибка.
- `ctest` — все цели зелёные.

**Документация.** TDD §8.1 (цикл), §8.9 (уровни), §10.2, §14;
`progress.md`, `steps.md`.

---

## 9. Шаг 5c-6b — полный набор кнопок RetroPad и настраиваемая desktop-раскладка

**Цель.** Логический набор кнопок покрывает весь RetroPad: A, B, X, Y, L1,
R1, Start, Select + 4 направления = 12 кнопок (`BTN_*` 0..11).
Libretro-backend мапит контроллер 1:1 без трансляции. На desktop кнопки
назначаются на клавиатуру и геймпад.

**API.**
- Скрипт-константы: `BTN_LEFT`, `BTN_RIGHT`, `BTN_UP`, `BTN_DOWN`, `BTN_A`,
  `BTN_B`, `BTN_X`, `BTN_Y`, `BTN_L1`, `BTN_R1`, `BTN_START`, `BTN_SELECT`.
  Новые константы добавляются в конец (8..11); существующие значения
  не меняются.
- `IsButtonDown(int btn)` / `IsButtonPressed(int btn)` принимают 0..11;
  `IsAnyButtonPressed()` — по всем 12.
- Снимок кнопок в начале кадра (`m_buttonsDown[12]`, `m_pressed[12]`) —
  как сейчас.

**Раскладка desktop.**
- Дефолт (клавиатура): стрелки/WASD — направления, Z = A, X = B, C = X,
  V = Y, Q = L1, E = R1, Enter = Start, Tab/Esc = Select.
- `input.cfg` рядом с картриджем: строки `BTN_<имя> = <клавиши через
  запятую>` (одна или несколько клавиш; нажатие любой из них = кнопка
  нажата). Файл отсутствует — дефолт. Неизвестная клавиша/кнопка —
  warning, остальные строки применяются.
- Геймпад: SDL_GameController, стандартная раскладка (A/B/X/Y/LB/RB/Start/
  Guide + dpad). Кнопка нажата, если нажат любой назначенный источник
  (клавиша или геймпад) — OR.

**Реализация.**
- `src/engine.h`: enum — новые константы `BTN_X`, `BTN_Y`, `BTN_L1`,
  `BTN_R1` (8..11).
- `src/engine.cpp`: таблица трансляции расширяется до 12 кнопок
  (перечень сканкодов + геймпад-кнопки); `RawButtonDown` читает клавиатуру
  (`SDL_GetKeyboardState`) и геймпад (`SDL_GameControllerGetButtonState`).
- Парсер `input.cfg` — отдельная чистая функция (без SDL), тестируется
  headless.
- Регистрация 12 констант `BTN_*` для скрипта.

**Что не трогаем.**
- Демо-скрипт (`main.tsrc`) — работает без изменений (использует
  `BTN_A`/`BTN_B`/`BTN_START`/`BTN_SELECT` по имени).
- Все текущие тесты остаются зелёными.

**Тесты.**
- `test_input`: 12 кнопок, edge detection, OR-приоритет
  клавиатура/геймпад (логика трансляции без SDL — headless: таблица +
  парсер `input.cfg`).
- Полный `ctest` зелёный.

**Документация.** TDD §8.2, §14; `progress.md`, `steps.md`. Обновить
§11.5 (5c-7): `App::SetInput(const bool down[12])`.

---

## 10. Шаг 5c-6c — визуальные эффекты (выполнен)

**Статус:** выполнен. Математика эффектов — header-only `src/effects.h`
без SDL (Lerp/FogFactor/TopLightFactor/ScaleRGB/таблица виньетки/
ApplyVignette/ApplyScreenTint/ShiftFrame/Shake); применение — `raycast.cpp`
(туман: стены по колонке, пол/потолок по ряду; верхний свет),
`renderer.cpp` (`ApplyFrameFx()` в
`Present()`: тряска → виньетка → тинт кадра) и `engine.cpp` (регистрация
семи функций, включая `SetEntityFade` — затухание спрайта через альфа-канал
непрозрачных пикселей). Все эффекты выключены по умолчанию — демо-скрипт и
все тесты работают без изменений. Headless-тест — `tests/test_effects.cpp`
(ctest `test_effects`); полный `ctest` — 15/15 PASS.

**Цель.** Лёгкие визуальные эффекты, улучшающие восприятие глубины и
«ощущение игры», без изменения игровой логики. Все эффекты живут в ядре
без SDL (`raycast.cpp`/`renderer.cpp`) и тестируются headless. Логика
статусов (заморозка/яд/поджог, вспышки урона) пишется в `__code__` через
эти примитивы. Опциональный шаг: не блокирует 5c-7/5c-8.

**API (регистрируется для скрипта).**
- `SetFog(int color, float maxDist)` — дымка по глубине: стены лерпятся
  к `color` по `perpDist / maxDist`; ряды пола/потолка — по собственному
  расстоянию точки ряда (`t * rayLen`) / `maxDist` (clamp 0..1): дальние
  ряды дымчатее ближних.
- `SetTopLight(float k)` — градиент яркости стен сверху вниз
  (`1 - k * (y - top) / colHeight`); `k = 0` — выключено.
- `SetVignette(float strength)` — радиальное затемнение краёв кадра;
  таблица коэффициентов 320×200 считается один раз.
- `SetScreenTint(int r, int g, int b, float alpha)` — тинт всего кадра
  (красная вспышка урона, белая — выстрел); затухание анимирует скрипт.
- `AddScreenShake(float mag)` — затухающий случайный сдвиг кадра.
- `SetEntityTint(int id, int r, int g, int b, float strength)` — тинт
  спрайта сущности (синий — заморозка, зелёный — отравление, красный —
  урон/поджог); `strength = 0` — выключено.
- `SetEntityFade(int id, float k)` — затухание спрайта сущности через
  альфа-канал непрозрачных пикселей: эффективная альфа = 255*k (k зажат
  в 0..1); `Present()` не смешивает альфу, поэтому спрайт смешивается с
  уже нарисованным фоном в `raycast.cpp` (tint сначала, затем fade);
  k <= 0 — спрайт не рисуется; нет сущности — тихо игнорируется.

**Реализация.**
- `src/world.h`: `Entity` — поля `uint32_t tint`, `float tintStrength`
  (по умолчанию 0) и `float fade` (по умолчанию 1.0 — полностью
  непрозрачен; учитывается в `operator==`).
- `src/raycast.cpp`: дымка и верхний свет в цикле столбцов стен/пола/
  потолка: стены — один коэффициент по perpDist колонки, пол/потолок —
  по расстоянию каждого ряда (один множитель на пиксель); в блоке
  спрайтов: проверка `tintStrength > 0` и `fadeK = e.fade` поднимаются на
  уровень сущности; тинт — лерп непрозрачных пикселей к `tint`, затем
  fade — лерп результата с фоном кадра по эффективной альфе (`fadeK <= 0`
  — спрайт пропускается целиком).
- `src/entities.h`: `SetFade(id, k)` (clamp 0..1) и `GetFade(id)`.
- `src/renderer.cpp` (без SDL): виньетка (таблица) и тинт кадра — один
  проход по 320×200; тряска — сдвиг начала кадра.
- `src/engine.cpp`: регистрация семи функций.
- Нагрузка: худший случай ~3–4 умножения на пиксель поверх уже
  существующего сэмплинга текстур; спрайты ≤ 32×32.

**Что не трогаем.**
- Демо-скрипт (`main.tsrc`) — работает без изменений: эффекты выключены
  по умолчанию (`maxDist` = ∞, `strength` = 0).
- Все текущие тесты остаются зелёными.

**Тесты.**
- Новая ctest-цель `test_effects` (headless, без SDL): лерп дымки на
  известных расстояниях; градиент верхнего света; таблица виньетки
  (центр = 1, углы < 1); тинт кадра (кадр = lerp(кадр, color, alpha));
  тинт спрайта (пиксель спрайта = ожидаемый лерп, без тинта — без
  изменений); fade спрайта (fade 1 — непрозрачен, fade 0.5 — лерп с
   фоном, fade 0 — фон не тронут, tint+fade — tint затем лерп с фоном).
- Полный `ctest` зелёный.

**Документация.** TDD §8.7, §14; `progress.md`, `steps.md`.

---

## 11. Шаг 5c-7 — платформенные швы, AngelScript portability, VFS и `.tsol`

**Статус:** выполнен. `FrameBuffer` (без SDL) + `SdlPresenter` (единственный
`<SDL.h>` ядра) + `App::Start/Tick/Render/Stop/Buffer/SetInput`; ввод —
`bool down[12]` из `main.cpp` (`input_layout` + геймпад + `input.cfg`).
`src/as_portability.h` (`GenericThunk<&Fn>`, `TS_REGISTER_GLOBAL`) перевёл все
host-функции на generic-путь под `AS_MAX_PORTABILITY`; опция
`TASYSOLE_FORCE_PORTABILITY` проверена desktop-сборкой. `src/vfs.{h,cpp}` +
miniz: каталог или `.tsol` (ZIP в памяти, 10 МБ, ≤128 файлов, запрет `..`),
`tsrc`/`engine`/`map_png`/`texture` читают через VFS, PNG —
`stbi_load_from_memory`. Новые `test_as_portability` и `test_tsol`; `ctest` —
17/17 PASS в обычной и portability-сборке; `tasysole.exe main.tsrc` и
`tasysole.exe game.tsol` грузят `level1`; `grep -R "SDL_" src/engine.cpp
src/app.cpp` пуст. Формат `.tsrc`/`.tslvl` не менялся.

**Цель:** убрать из игрового ядра последние зависимости от SDL и от «файлов
рядом с exe», чтобы один и тот же код могли запускать desktop, web
(Emscripten) и libretro. Формат картриджа не меняется; текущий `main.tsrc`
продолжает работать.

**Почему до web:** без этого web-сборка потребует правок в `engine.cpp` и
`main.cpp`, а libretro-ядро — второго такого же набора. Шаг делает швы один
раз. Web-аудио сюда не входит: 6a даёт звук на desktop, а web-аудио
потребует user gesture и делается после 5c-8.

### 11.0. Что не трогаем

- `raycast.cpp`, `hud.cpp`, `world_query.cpp`, `entities.h`, `font.h`,
  формат `.tsrc`/`.tslvl`, поведение desktop-сборки.
- Все текущие тесты должны остаться зелёными.

### 11.1. `FrameBuffer` без SDL + `SdlPresenter`

- Вынести из `FrameRenderer` (`src/renderer.h/cpp`) всё, что не SDL:
  буфер кадра, `ClearFrame`, `SetPixel`, `DrawText`/`DrawRect`/`DrawBitmap`/
  `DrawSprite*`, `RenderWorld`, `TextureTable`. Новый
  `src/framebuffer.{h,cpp}`; `ScriptEngineHost::Init(..., FrameBuffer&)`.
- Оставить `src/sdl_presenter.{h,cpp}`: `Init(title)`,
  `Present(const FrameBuffer&)`, `PollEvents`, `Now`, `Shutdown`. Только здесь
  `#include <SDL.h>`.
- `main.cpp`: `FrameBuffer` + `SdlPresenter` + `ScriptEngineHost`.
- Критерий: desktop выглядит и работает как раньше; `engine.cpp` и `app.cpp`
  не включают SDL.

### 11.2. `App`: Tick/Render вместо `main`-цикла

- `src/app.{h,cpp}`: `bool Start(const char* cartridgePath)`,
  `void Tick(float dt)`, `void Render()`, `void Stop()`,
  `FrameBuffer& Buffer()`, `void SetInput(const bool down[12])`,
  `void SetHotReload(bool)`.
- `Tick(dt)`: `TryReload` (если включён) + `RunUpdate(dt)`.
- `Render()`: `ClearFrame` + `RenderWorld` + `RunDraw`.
- Desktop: `while` → `Tick(1/60); Render(); presenter.Present(app.Buffer());`.
- Web: `emscripten_set_main_loop` → аккумулятор фиксированного шага, затем
  один `Render()` на кадр.
- Libretro (позже): `retro_run` → `Tick(1/60); Render(); video_cb(...)`.
- Критерий: `main.cpp` содержит только desktop-цикл; `App` не знает про окно,
  SDL и libretro.

### 11.3. AngelScript portability helper

- `src/as_portability.h` (header-only): `GenericThunk<&HostFn>` + макросы
  регистрации. Под `AS_MAX_PORTABILITY` (Emscripten) — `asCALL_GENERIC`,
  иначе — `asCALL_CDECL`.
- Поддержать возвраты `void/bool/int/float/uint/string` и аргументы
  `int/float/uint/bool/const string&/float& out`.
- Заменить все `RegisterGlobalFunction(..., asCALL_CDECL)` в `engine.cpp`
  на `TS_REGISTER_GLOBAL(...)` (около 58 вызовов).
- `SetMessageCallback` оставить `asCALL_CDECL` — движок его принимает;
  `RegisterStdString`/`RegisterScriptMath` сами выбирают generic-ветку.
- CMake: опция `TASYSOLE_FORCE_PORTABILITY` (добавляет
  `target_compile_definitions(tasysole PRIVATE AS_MAX_PORTABILITY)`), чтобы
  проверять generic-путь desktop-сборкой без emsdk. При ней MASM-файл можно
  не добавлять, если он конфликтует.
- Новый `tests/test_as_portability.cpp`: регистрирует функции с `string`,
  `float&`, `bool`, вызывает их из скрипта и проверяет возвраты/out-параметры.
  Плюс прогон `main.tsrc` в сборке с `TASYSOLE_FORCE_PORTABILITY`.
- Критерий: скрипт компилируется и играет под `AS_MAX_PORTABILITY`; нативная
  сборка не меняется.

### 11.4. VFS и `.tsol`

- `src/vfs.{h,cpp}`: `ReadFile(path, std::string&, error)`,
  `ReadFileBytes(path, std::vector<uint8_t>&, error)`, `FileExists`,
  `FileMtime`, `MountCartridge(path, error)`.
- Directory-backend: текущие `ifstream`/`stat`, поведение не меняется.
- ZIP-backend: miniz, `.tsol` = ZIP; лимиты TDD §4.1 (10 МБ, ≤128 файлов,
  запрет `..`, кэш в памяти).
- Заменить прямые `ifstream`/`stat` в `tsrc.cpp`, `engine.cpp`,
  `map_png.cpp`, `texture.cpp`; для PNG из ZIP — `stbi_load_from_memory`.
- `App::Start` принимает и `main.tsrc`/каталог, и `game.tsol`; ZIP read-only
  (hot-reload отсутствует).
- Новый `tests/test_tsol.cpp`: собрать маленький ZIP, загрузить `main.tsrc` +
  уровень + PNG, сравнить с directory-загрузкой; кейсы `..`, >128 файлов,
  >10 МБ, отсутствующий файл.
- Критерий: `tasysole.exe main.tsrc` и `tasysole.exe game.tsol` дают одну игру;
  формат `.tsrc` не изменился.
- Зачем: libretro получает один файл контента (`block_extract = true`), а
  web-плеер — возможность грузить `.tsol` без пересборки. Для первого
  itch-билда достаточно preload-каталога: 11.4 можно сделать после 11.1–11.3.

### 11.5. Ввод без SDL

- Сейчас `engine.cpp` читает `SDL_GetKeyboardState` напрямую. Убрать:
  `App::SetInput(const bool down[12])` заполняет `m_buttonsDown`; таблица
  трансляции (сканкоды + геймпад, `input.cfg`) переезжает в
  `sdl_presenter.cpp`/`main.cpp`.
- Для libretro позже: `retro_input_state_cb` → тот же `bool down[12]`
  (RetroPad 1:1).
- Критерий: `engine.cpp`/`app.cpp` не включают SDL; `IsButtonDown`/
  `IsButtonPressed` работают как раньше.

### 11.6. Что это даёт libretro (фаза 7)

- `App::Tick`/`Render` — готовое тело `retro_run`; `FrameBuffer` — источник
  `video_cb`, без копирования и без SDL.
- `bool down[12]` — из `retro_input_state_cb`; RetroPad мапится на `BTN_*`
  1:1 (A/B/X/Y/L/R/Start/Select + dpad), таблица остаётся единственной
  точкой трансляции.
- `.tsol` через VFS — `retro_load_game` с одним файлом,
  `block_extract = true`, `need_fullpath = true`.
- `AS_MAX_PORTABILITY`-путь уже проверен desktop-сборкой — wasm-ядро не
  потребует второго портирования AngelScript.
- Остаётся на фазу 7: `retro_*` entry points, `video_cb`/`audio_batch_cb`,
  `retro_get_system_info`/`av_info`, сборка под ARM/wasm, save states (не
  поддерживаются), SRAM 8 КБ.

### 11.7. Приёмка 5c-7

- `ctest` — все цели PASS, включая `test_as_portability`; `test_tsol` — если
  11.4 уже сделано.
- Desktop-сборка с `TASYSOLE_FORCE_PORTABILITY` проходит тесты и запускает
  `main.tsrc`.
- `tasysole.exe game.tsol` работает.
- `grep -R "SDL_" src/engine.cpp src/app.cpp` пуст.
- Один картридж по-прежнему запускается без изменений в `.tsrc`/`.tslvl`.

**Оценка:** 4–6 дней. Порядок: 11.1 → 11.2 → 11.3 (главный риск) → 11.5 → 11.4.

---

## 11b. Шаг 5c-7b — AngelScript-sandbox: лимиты инструкций, памяти, стека

**Статус:** выполнен. Выполнен после 5c-7 (закрыт) и **до 5c-8**:
публикация чужих картриджей (web, позже file picker/`?cart=`, libretro фаза
7) — недоверенный код в рантайме. Браузер изолирует wasm, поэтому риск не
утечка за страницу, а self-DoS: зависание вкладки (цикл), краш вкладки
(память), падение (стек). Тот же лимит защищает desktop от багующего
картриджа. 5c-7 не переоткрывается — отдельный шаг.

### 11b.0. Что не трогаем

- Ядро, VFS, `as_portability.h`, `test_tsol`/`test_as_portability` — без
  изменений; добавляется только слой ограничений вокруг контекста и тест.
- Формат `.tsrc`/`.tslvl` — без изменений (ключ в `__meta__` опционален).

### 11b.1. Бюджет инструкций на кадр

- `asIScriptContext::SetLineCallback(line, ctx, cb)` на первой строке
  `update()`; счётчик выполнений строк ≈ инструкций (одна длинная строка =
  один тик; зацикливатель — цикл, повторно входит в строку, — бюджет
  срабатывает).
- Превышение → `ctx->Abort()`; состояние `asEXECUTION_STATE_ABORTED`; перед
  следующим кадром — `Reset()`. Ошибка логируется, движок не роняется.
- Бюджет настраивается в `__meta__`, дефолт 1 млн на `update()`-кадр;
  сбрасывается каждый кадр.

### 11b.2. Память

- `asSetGlobalMemoryFunctions(allocate, free)` — все выделения AngelScript
  идут через наш аллокатор; пул ~4 МБ (аллокатор глобальный для движка,
  учёт «на контекст» — внутри аллокатора).
- Переполнение пула → чистая ошибка/аборт, не краш.

### 11b.3. Стек и execution policy

- `asIScriptContext::SetStackSize(...)` — переполнение VM-стека →
  VM-ошибка (не краш); глубина рекурсии ограничена размером стека.
- `asIScriptContext::SetExecutionPolicy(...)` без `asEP_ALLOW_UNSAFE_*`
  (unsafe globals/methods/props) — I/O, сеть, прямое обращение к памяти
  недоступны скрипту; доступны только зарегистрированные host-функции.

### 11b.4. Приёмка 5c-7b

- `test_sandbox` (headless): бесконечный цикл в `update()` абортится в
  пределах бюджета и следующий кадр работает после `Reset()`; выделение
  сверх пула падает чисто; глубокая рекурсия абортится; обычный картридж
  (`main.tsrc`) работает без изменений.
- `ctest` — все цели PASS в обеих сборках (обычная и
  `TASYSOLE_FORCE_PORTABILITY=ON`).
- TDD §12.1 — статус обновлён на «выполнен в 5c-7b».

**Итог (выполнено):** реализовано в `src/engine.{h,cpp}` + `tests/test_sandbox.cpp`
(cast `test_sandbox`, аргумент — путь к `main.tsrc`). Бюджет —
`SetLineCallback` + счётчик + `Abort()`; в AngelScript 2.38 `Reset()`
отсутствует, переиспользование контекста — через `Unprepare()`. Память —
`asSetGlobalMemoryFunctions`, пул ~4 МБ (перебор → nullptr → VM-ошибка
«Out of memory», поймается try/catch). Стек — `asEP_MAX_STACK_SIZE`
(1 МБ) + `asEP_MAX_CALL_STACK_SIZE` (10 000 кадров; без второго лимита при
исчерпании пула рост m_callStack молча не происходит и запись идёт за
пределы выделения). Policy — `asEP_ALLOW_UNSAFE_REFERENCES = 0`; JIT выключен
по умолчанию (интерпретатор всегда исполняет asBC_SUSPEND). Бюджет —
`__meta__ budget` (дефолт 1 млн), сброс каждый кадр; оба контекста
(`m_context`, `m_hookCtx`) под линк-колбэком. `ctest` — 18/18 PASS в обеих
сборках.

**Оценка:** 1–2 дня. Порядок: 11b.1 → 11b.2 → 11b.3 → тест.

---

## 12. Шаг 5c-8 — Web-сборка и публикация на itch.io

**Цель:** один картридж играется в браузере на itch.io. Смена картриджа — это
замена каталога или `-DTASYSOLE_CARTRIDGE_DIR=...`, без правок C++.

**Предпосылки:** 5c-7 (достаточно 11.1–11.3 и 11.5; 11.4 — по желанию),
5c-7b (sandbox — публикация чужих картриджей), emsdk.
Web-аудио не входит в шаг (нужен user gesture); звук 6a проверяется
на desktop-сборке.

### 12.1. CMake web-цель

- `if(EMSCRIPTEN)` в `CMakeLists.txt`: та же игра, но цель `tasysole_web`
  с выходом `index.html`.
- Флаги: `-sUSE_SDL=2 -sALLOW_MEMORY_GROWTH=1 -sFORCE_FILESYSTEM=1`
  `-sEXIT_RUNTIME=0 -sSTACK_SIZE=1048576 -O3`.
- `--preload-file ${TASYSOLE_CARTRIDGE_DIR}@/cartridge`;
  `TASYSOLE_CARTRIDGE_DIR` — cache-переменная, default `web/cartridge`
  (для старта — копия текущих `main.tsrc`, `levels/`, `logic/`, `atlases/`,
  `assets/`; для другого картриджа — путь к его каталогу, без `build/` и
  `third_party/`).
- `--shell-file web/shell.html`; `set_target_properties(... SUFFIX ".html")`.
- POST_BUILD-копирования (`main.tsrc`, DLL, уровни) — только для
  не-EMSCRIPTEN.
- Критерий: `emcmake cmake -B build-web ... && cmake --build build-web` даёт
  `index.html` + `.js` + `.wasm` + `.data`.

### 12.2. Цикл и ввод в браузере

- `main.cpp` под `__EMSCRIPTEN__`: `App` в куче/статике,
  `emscripten_set_main_loop_arg`, без живых объектов на стеке `main`.
- Аккумулятор фиксированного шага 1/60, `dt` clamp; один `Render()` на кадр
  `requestAnimationFrame`.
- `SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT` = `#canvas`; клик по canvas — фокус;
  `preventDefault` для стрелок/пробела; пауза на `blur`/`visibilitychange`.
- `SDL_RENDERER_ACCELERATED` — fallback на `0`, если рендерер не создался.
- Canvas 320×200, CSS `image-rendering: pixelated`, вписывание по размеру
  контейнера; fullscreen — по кнопке itch/жесту.
- `Print`/`MessageCallback` — в `console.log`; hot reload выключен;
  `as_log.txt` можно достать через `Module.FS` для отладки.
- Критерий: локально `emrun build-web/index.html` — меню, движение, стрельба,
  уровни.

### 12.3. `web/shell.html`

- Минимальная оболочка: контейнер canvas, «Загрузка…», overlay
  «Click to play» (фокус + будущий звук), сообщение об ошибке, без внешних
  CDN.
- Никакой логики картриджа в HTML: только загрузка модуля и canvas.
- `?cart=`/file picker — не в этом шаге (см. 11.6).

### 12.4. Публикация на itch.io

- Собрать zip: `index.html` в корне + `.js` + `.wasm` + `.data`.
- itch.io → New project → HTML5 → загрузить zip → «This file will be played
  in the browser».
- Сначала private draft: проверить iframe, фокус клавиатуры, fullscreen,
  60 fps, отсутствие ошибок в консоли.
- Проверить размер и время загрузки; release-сборка без `ASSERTIONS`.
- Web-аудио/save/мобильные контролы — не в этом шаге.
- Критерий: приватная itch-страница играбельна; после проверки — publish.

### 12.5. Тесты web

- `emrun` — ручная проверка.
- Headless smoke (Playwright/Chromium или puppeteer): открыть страницу,
  дождаться загрузки, проверить, что canvas не полностью чёрный и в консоли
  нет ошибок. Скрипт в `tools/web_smoke.*`, не в `ctest`.
- Desktop `ctest` и `TASYSOLE_FORCE_PORTABILITY` — без изменений.

### 12.6. Другой картридж без переписывания

- В репозитории — один `web/cartridge/` (`main.tsrc`, `levels/`, `logic/`,
  `atlases/`, `assets/`).
- Другой картридж: `-DTASYSOLE_CARTRIDGE_DIR=C:/games/mygame` (или заменить
  каталог) → пересобрать только web-цель. C++ не трогаем.
- В `main.cpp`/`App::Start` нет захардкоженного имени картриджа: путь приходит
  из `TASYSOLE_DEFAULT_CART`/аргумента.
- Универсальный плеер (загрузка произвольного `.tsol` через file picker/
  `?cart=`) — следующий шаг после 5c-8; VFS из 5c-7 уже готов.

### 12.7. Приёмка 5c-8

- itch draft: меню → level1 → level2, клавиатура, fullscreen, 60 fps,
  консоль без ошибок.
- Desktop-сборка не изменилась.
- Смена картриджа — только путь/каталог, без правок C++.
- `.tsol`-плеер и libretro-ядро не входят в шаг, но `App`/VFS/portability
  готовы.

**Оценка:** 2–4 дня (после 5c-7).

---

## 13. Матрица тестов (итог)

| Цель | Что проверяет | Шаг |
|---|---|---|
| `test_texture` | TextureTable, ASCII, BlitTexture, masked blit | 5c-0/1 |
| `test_atlas` | PNG-атлас, каналы | существует |
| `test_raycaster` | DDA, пол/потолок, двери, спрайты, масштаб | 5c-0 |
| `test_tsrc` | секции, `__include__`, `__levels__`, custom-типы, ClassifyChange | 5c-3/4 |
| `test_onlevel` | хук `onLevelLoaded()`: вызов при старте/`LoadLevel`, без функции, неверная сигнатура, рекурсия | 5c-6a |
| `test_entities` | store, solid, sprite, params, TryMove, Nearest | 5c-0/3 |
| `test_map_png` | map.png | существует |
| `test_hud` | шрифт/UTF-8/кириллица, клиппинг, alpha, bitmap | 5c-1/4a |
| `test_input` | ButtonEdge, 12 кнопок, парсер `input.cfg` | 5c-2/5c-6b |
| `test_effects` | дымка, верхний свет, виньетка, тинт кадра, тряска, тинт спрайта | 5c-6c |
| `test_world_query` | CastRay/LOS/IsWallAt | 5c-3 |
| `test_levels` | `.tslvl`, spawn, применение | 5c-4 |
| `test_as_portability` | generic thunks, `string`/`float&`, `AS_MAX_PORTABILITY` | 5c-7 |
| `test_tsol` | ZIP VFS, лимиты, `..`, отсутствующие файлы | 5c-7 |
| `test_sandbox` | бюджет инструкций (`SetLineCallback`+`Abort()`, `__meta__ budget`), память (пул ~4 МБ), стек (`asEP_MAX_STACK_SIZE`/`asEP_MAX_CALL_STACK_SIZE`), реальный `main.tsrc` | 5c-7b |
| `web_smoke` | canvas не чёрный, нет ошибок в консоли (не `ctest`) | 5c-8 |

---

## 14. Полная приёмка «играбельного прототипа»

1. `cmake --build build --config Release` — без ошибок.
2. `ctest` — все цели PASS.
3. Запуск → меню → `Z` → уровень 1.
4. Стрелки/WASD, поворот; коллизии со стенами/дверями/бочками.
5. `Z` — выстрел, патроны, урон, смерть врага.
6. `X` — ключ, аптечка, патроны, дверь, выход.
7. Guard видит игрока, преследует, стреляет; dog атакует вблизи.
8. Переход на уровень 2 сохраняет hp/ammo/keys.
9. HUD: HP, ammo, key, crosshair, меню/пауза/смерть/победа.
10. `as_log.txt` без ошибок; 60 fps.
11. `onLevelLoaded()` вызывается после загрузки уровня (HP врагов
    инициализируется там, а не пофреймово).
12. Libretro/ImGui/save states ещё нет — это следующие фазы; музыка —
    шаг 6a (выполнен); web/itch — шаг 5c-8.
13. (Если 5c-6c выполнен) дымка/виньетка/тинт/тряска/тинт спрайтов
    работают и покрыты `test_effects`.

---

## 15. Чего НЕ делать в этих шагах

- 6a (SFX + код-музыка) выполнен; 6b (`music.png`) — после 5c-8;
  web-аудио — после 5c-8.
- Libretro-обёртка (7) — в 5c-7 только швы (`App`, ввод, VFS), сам core в
  фазе 7.
- Атмосфера: остаток (например, `SetViewBob`) — фаза 8; базовые эффекты
  (дымка, верхний свет, виньетка, тинт кадра, тряска, тинт спрайтов) —
  шаг 5c-6c (опционально). ImGui (9).
- Save states, сериализация AngelScript.
- ZIP-картриджи: не делать запись/редактор; в 5c-7 только чтение `.tsol`.
- Универсальный web-плеер с загрузкой произвольных `.tsol` и `?cart=` —
  после 5c-8.
- Sandbox AngelScript (лимиты инструкций/памяти/стека) — не в 5c-8,
  отдельный шаг 5c-7b до него.
- RetroArch/EmulatorJS-бандл и wasm-сборка libretro — не в 5c-8.
- Тач-контролы, геймпады, mobile-полировка — не в 5c-8.
- Встроенный AI, оружие, инвентарь, «правила победы» в C++.
- Автоматическая анимация спрайтов в ядре.
- Переписывание рейкастера или TextureTable без необходимости.
- Хардкод ID сущностей в демо-скрипте.
- Изменение формата `.tsrc`/`.tslvl` ради web/libretro.

---

## 16. Формат отчёта агента после каждого шага

1. Что изменено (файлы).
2. Какие API добавлены (точные сигнатуры).
3. Какие тесты добавлены/обновлены и результат `ctest`.
4. Ручная проверка (что видно/работает).
5. Найденные расхождения с `TDD.txt`/`progress.md`.
6. Что осталось на следующий шаг.
7. Для web-шага: команда сборки, размер бандла, результат `web_smoke`.
