# Progress — TasySole

Десктопная сборка (SDL2, 320×200) — отладочная площадка для будущего
libretro-ядра. Цель — играбельный прототип; звук — процедурный (6a),
PNG-музыка (`music.png`, 6b) — позже. Максимум игровой логики — в
AngelScript; C++ — универсальное ядро без жанровых правил (шутер, раннер,
пошаговая/экшен-RPG собираются из скриптов и данных).

Стек: C++17, SDL2 2.32.10, AngelScript 2.38.0 stable, stb_image, MSVC 14.41
(VS 2022 x64). Web-сборка (5c-8) — Emscripten c SDL2 (`-sUSE_SDL=2`;
исходники SDL — `third_party/SDL-release-2.32.10`). Детальный план работ —
`steps.md`, архитектура — `TDD.txt`.

## Что работает (кратко)

- Окно 320×200, 60 fps, `void update(float dt)` из `main.tsrc`; масштаб окна
  целыми множителями с letterbox, F11/Alt+Enter — полный экран. Масштаб
  живёт только в слое вывода (`Present`), кадр/HUD/рейкастер — всегда 320×200.
- `.tsrc` — единственный источник картриджа: `__meta__`, `__code__`,
  `__map__`, `__textures__`, `__entities__` (декларации типов),
  `__floors__`, `__ceilings__`, `__atlases__`, `__sprites__`; `__levels__` +
  `.tslvl` (несколько уровней в одном картридже), `__include__` + `.tsinc`
  (атласы и логика-фрагменты). BOM/CRLF, warning на неизвестные секции.
  Hot-reload отсутствует: правки применяются перезапуском.
- DDA-рейкастер без SDL: текстурированные стены, пол/потолок per-cell,
  per-texture сэмплер, тени по стороне, FOV 66°, до 256×256.
- `TextureTable`: PNG-атласы и ASCII-текстуры в одном пространстве ID 1..255;
  `T/t` — прозрачный пиксель (0x00000000); именованные атласы `__atlases__`
  и ссылки `name:tile`. `map.png` переопределяет `__map__` (Sweetie16).
- Сущности: `EntityStore` (до 1024, монотонные id), двери (`state`/`locked`),
  коллизии игрока (скольжение по осям), спрайты-биллборды с Z-buffer;
  ориентации биллборда `face:static-x` / `face:static-y` / `face:two`
  (видимая ширина `|dirX|`/`|dirY|`, «с ребра» не рисуется, «сзади» — зеркало).
- Движение: `TryMovePlayer(dx, dy)` / `TryMoveEntity` — сдвиг в мировых
  координатах с коллизиями (не зависит от направления взгляда).
- `GetEntityHealth`/`GetEntityDoorState` возвращают `-1` для отсутствующей
  сущности/двери (`0` — нулевой HP / закрытая дверь).
- Мини-карта с точками сущностей, отключается `SetMinimap(bool)`.
- HUD `draw()` поверх мира: `DrawText`/`DrawTextScaled` (встроенный
  пропорциональный шрифт 8 px, UTF-8: ASCII + кириллица + « » – — …),
  `DrawRect`, `DrawBitmap`, `DrawSpriteScaled`, `PaletteColor` (Sweetie16),
  `Print` (stderr + `as_log.txt`); ошибки `draw()` логируются, не роняют.
- Ввод через логические `BTN_*` (12: A/B/X/Y/L1/R1/Start/Select + 4
  направления): дефолт — стрелки/WASD, Z=A, X=B, C=X, V=Y, Q=L1, E=R1,
  Enter=Start, Tab/Esc=Select; переназначение — `input.cfg` рядом с
  картриджем (`BTN_<имя> = <клавиши через запятую>`); геймпад —
  SDL_GameController стандартной раскладки; кнопка нажата, если нажат
  любой назначенный источник (клавиша или геймпад) — OR; `IsButtonDown`
  (снимок кадра) и `IsButtonPressed` (rising edge, удержание не
  повторяет действие).
- Сущности из скрипта: произвольные типы, перечисление
  (`EntityCount`/`EntityIdAt`/`GetEntityType`), `NearestEntity`, параметры,
  `SetEntityBlocking`, `SetEntitySprite`.
- Декларативные пресеты `__entities__`: `type = kind [collide:on|off]
  [minimap:<0..15>] [face:...]` — декларации ТИПОВ (не экземпляров).
  `kind: wall` — колонна в DDA (блокирует движение и LOS; дверь = wall +
  `state`); `billboard` — спрайт (не блокирует LOS). Тип без декларации →
  billboard/collide:off/белый + предупреждение. Позиции — в легенде `__map__`
  или `SpawnEntity(type,x,y)`; HP/state — в коде.
- Запросы мира: `CastRay`/`HasLineOfSight` (закрытая дверь — стена для луча;
  `solid`-сущности — не стена для LOS), `IsWallAt`, `IsCellPassable`;
  `SetPlayerPos`/`GetPlayerPos`/`GetPlayerAngle`/`SetPlayerAngle`,
  `MoveForward`/`MoveBackward`/`Rotate`.
- `scriptmath` (sin/cos/tan/abs/sqrt/pow/atan2/asin/acos/ceil/floor); типы
  `array<T>` (add-on `scriptarray`) и `dictionary` (add-on `scriptdictionary`).
- Меню: `MODE_MENU` «СТАРТ ИГРЫ»/«ОПЦИИ», выбор — стрелки/WASD,
  подтверждение — Z; стрелка-указатель `AtlasTile("arrow", 1)`; экран
  «ОПЦИИ» — «НАЗАД». `startGame()` — `LoadLevel("level1")` + `MODE_PLAY`.
- Пауза: `ESC`/`Tab` (`BTN_SELECT`) в игре — `MODE_PAUSE`: ПРОДОЛЖИТЬ /
  СОХРАНИТЬ / ЗАГРУЗИТЬ (не реализованы) / ОПЦИИ; ОПЦИИ — громкость музыки
  и SFX (`SetMusicVolume`/`SetSfxVolume`). Смерть: `playerHp <= 0` →
  `MODE_DEAD` (ПЕРЕЗАПУСТИТЬ / ЗАГРУЗИТЬ); перезапуск — `LoadLevel` текущего
  уровня + сброс глобалов.
- NPC-диалог: X рядом с NPC (< 1.0) — `MODE_DIALOG`: нижняя половина экрана
  затемнена, текст «привет, я NPC», кнопки «Выбор1»/«Выбор2»; выбор —
  стрелки, подтверждение — Z; нажатие — `Print` в консоль и закрытие диалога.
- Цветовая схема меню/диалога (Sweetie16): текст белый (12), выбранный —
  жёлтый (4) + стрелка, неактивный — синий (9).
- Вспышка попадания: `SpawnExplosion(x, y)` — спрайт `boom` (2 кадра,
  ~0.1 с на кадр, удаление через 0.2 с); срабатывает при любом попадании.
- Оружие (Phase 5c-5): выстрел только при `reloadLeft <= 0`; при выстреле —
  анимация `staff` (6 кадров 16×16, `animT`, ~0.04 с/кадр) и полоска
  перезарядки по центру низа экрана (`RELOAD_TIME = 0.5` с, видима только
  при перезарядке). Попадание оглушает врага (параметр сущности 0, 0.2 с):
  страж стоит на месте, пока проигрывается вспышка. Новые спрайты:
  `guard = goblin:1`, `npc = boy:1`, `exit = portal:1` (инлайновые
  16×16-атласы `goblin`/`boy`/`portal` в `atlases/world.tsinc`).
- Уровни: `LoadLevel(name)`/`GetLevelName()`/`GetLevelGeneration()` —
  переход без пересборки модуля (глобалы hp/ammo/keys сохраняются).
- Хук `onLevelLoaded()`: движок вызывает его после каждой успешной
  `LoadLevel` (включая стартовый уровень и fallback-карту); опциональная
  функция — её отсутствие ничего не меняет; неверная сигнатура — warning +
  игнор; ошибка внутри — лог, приложение не роняется; рекурсивный
  `LoadLevel()` внутри хука отклоняется с ошибкой.
- Звук (6a): процедурный SFX из скрипта (`Instrument`/`Note`/`Hit`/
  `PlaySound`, 8 каналов) и музыка из секции `__music__` в `main.tsrc`
  (трекерный текст: ноты/аккорды/`~`/барабаны `k/s/h/o`) через
  `PlayMusic("menu")`/`PlayMusic("dungeon")`, `StopMusic`,
  `SetMusicTempo`. Слышны: меню, подтверждение, выстрел, попадание,
  подбор ключа, дверь, переход уровня; фоновая музыка в меню и уровнях.
  PCM 22050 Гц/S16/моно, SDL2 queue, ошибки аудио не фатальны.
- Визуальные эффекты (5c-6c): `SetFog(color, maxDist)` — дымка по глубине
  (стены/пол/потолок, коэффициент на столбец), `SetTopLight(k)` — градиент
  яркости стен сверху вниз, `SetVignette(strength)` — радиальное затемнение
  краёв, `SetScreenTint(r, g, b, alpha)` — тинт кадра (вспышки),
  `AddScreenShake(mag)` — затухающий сдвиг кадра, `SetEntityTint(id, r, g, b,
  strength)` — тинт спрайта сущности (статусы), `SetEntityFade(id, k)` —
  затухание спрайта через альфа-канал непрозрачных пикселей (смешивание
  с фоном в `raycast.cpp`, `Present()` альфу не смешивает). Математика — header-only
  `src/effects.h` без SDL; все эффекты выключены по умолчанию.
- Платформенные швы (5c-7): ядро без SDL — `FrameBuffer` (320×200 ARGB,
  рендер/HUD/эффекты) + `App::Start/Tick/Render/Stop` + `SdlPresenter`
  (единственный файл ядра с `<SDL.h>`: окно, полный экран, `Present`,
  `PollEvents`, `Now`). Ввод — снимок `bool down[12]` (`App::SetInput`),
  раскладка/геймпад/`input.cfg` — в `main.cpp`; `engine.cpp`/`app.cpp` не
  включают SDL.
- AngelScript portability (5c-7): `src/as_portability.h` (`GenericThunk<&Fn>`,
  `TS_REGISTER_GLOBAL`); под `AS_MAX_PORTABILITY` — `asCALL_GENERIC`, иначе
  `asCALL_CDECL`; опция CMake `TASYSOLE_FORCE_PORTABILITY` проверяет
  generic-путь desktop-сборкой без emsdk.
- VFS/`.tsol` (5c-7): `src/vfs.{h,cpp}` + miniz; каталог или ZIP-архив,
  распакованный в память (10 МБ, ≤128 файлов, запрет `..`, read-only).
  `tsrc`/`engine`/`map_png`/`texture` читают через VFS, PNG — через
  `stbi_load_from_memory`; `App::Start` принимает `main.tsrc` и `game.tsol`.
- Песочница AngelScript (5c-7b): бюджет инструкций на кадр через
  `SetLineCallback` + счётчик + `Abort()` (`__meta__ budget`, дефолт 1 млн,
  сброс каждый кадр; после `Abort()` контекст переиспользуется через
  `Unprepare()`), память — пул ~4 МБ через `asSetGlobalMemoryFunctions`
  (перебор → VM-ошибка «Out of memory», поймается try/catch), стек —
  `asEP_MAX_STACK_SIZE` (1 МБ) + `asEP_MAX_CALL_STACK_SIZE` (10 000 кадров),
  `asEP_ALLOW_UNSAFE_REFERENCES = 0`; оба контекста (`m_context`,
  `m_hookCtx`) под линк-колбэком.
- Headless-тесты: `test_texture`, `test_atlas`, `test_raycaster`,
  `test_effects`, `test_tsrc`, `test_entities`, `test_map_png`, `test_hud`,
  `test_input`, `test_world_query`, `test_levels`, `test_script_types`,
  `test_audio`, `test_onlevel`, `test_sandbox`, `test_as_portability`,
  `test_tsol` — 17 тестов, плюс диагностика `check_sprites`; `ctest` —
  18/18 PASS (включая сборку с `TASYSOLE_FORCE_PORTABILITY=ON`).

## Что мешает играбельному прототипу

- Публикация на itch.io: dist готов (`dist/tasysole-web.zip`), нужен аккаунт
  пользователя (загрузка через itch.io — вручную).

## Touch-кнопки web-сборки (5c-9) — сделано

Touch добавлен как ещё один *источник* логических кнопок через seam `ts_touch_set_btn(buttonIndex, down)` (overlay массив по индексу BTN_*, OR'ится с результатом ButtonDown в `DesktopInput::Poll()` и `WebInput::Poll()`). Ядро не знает про DOM; touch следует за любой раскладкой input.cfg и зеркалит libretro (RETRO_DEVICE_ID_JOYPAD_* → кнопки). Подробности — в разделе «Сделано — 5c-9» ниже.

## Сделано — 5c-7: платформенные швы, AngelScript portability, VFS и `.tsol`

**Итог.** Ядро больше не зависит от SDL и от «файлов рядом с exe»: desktop,
web и libretro смогут запускать один `App`, `FrameBuffer` — источник `video_cb`,
`App::Tick/Render` — тело `retro_run`, ввод — `bool down[12]`, контент —
каталог или единый `.tsol`.

- `src/framebuffer.{h,cpp}` (без SDL) + `src/sdl_presenter.{h,cpp}`
  (окно/масштаб/F11/Alt+Enter/`Present`/`PollEvents`/`Now`); `main.cpp` —
  desktop-цикл, `Tick(1/60) → Render → Present`.
- `src/app.{h,cpp}`: `Start/Tick/Render/Stop/Buffer/Engine/SetInput/
  SetHotReload`; `App` не знает про окно и SDL.
- `src/as_portability.h`: `GenericThunk<&HostFn>` + `TS_REGISTER_GLOBAL`;
  все host-функции `engine.cpp` переведены с `asCALL_CDECL` (generic-путь
  проверен `-DTASYSOLE_FORCE_PORTABILITY=ON`).
- `src/vfs.{h,cpp}` + `third_party/miniz`: `MountCartridge`/`Unmount`/
  `ReadFile`/`ReadFileBytes`/`FileExists`/`FileMtime`; ZIP-лимиты TDD §4.1,
  PNG из памяти. `tsrc`/`engine`/`map_png`/`texture` больше не открывают
  файлы напрямую.
- `test_as_portability` (string/float&/bool/uint/int + generic-флаг) и
  `test_tsol` (ZIP vs каталог, `..`, >128 файлов, >10 МБ, нет файла);
  `ctest` — 17/17 PASS в обычной и portability-сборке.
- Ручная проверка: `tasysole.exe main.tsrc` и `tasysole.exe tmp/game.tsol`
  (ZIP из main/levels/logic/atlases) запускаются и грузят `level1`;
  `grep -R "SDL_" src/engine.cpp src/app.cpp` пуст.

## Сделано — 5c-9: touch-кнопки web-сборки через seam виртуальных клавиш

**Итог.** Web-сборка играется с телефона без второго пути ввода: ввод остаётся
`bool down[12]` через `input_layout::ButtonDown`; touch добавлен как ещё один
*источник* ключей (overlay-массив), OR'ящийся в том же месте, что реальные
клавиатура/геймпад. Ядро не знает про DOM.

- `src/main.cpp`: статический overlay `g_touchButtons[12]` + экспортированная
  `ts_touch_set_btn(buttonIndex, down)` (EMSCRIPTEN_KEEPALIVE, только под __EMSCRIPTEN__;
  JS вызывает её как `Module['_ts_touch_set_btn']` — emscripten ставит префикс `_`).
  `OrTouchButtons()` OR'ит overlay с результатом ButtonDown в обоих Poll()
  (DesktopInput — SDL-путь web и desktop; WebInput — канвас-fallback). Desktop
  не меняется поведением (overlay всегда нулевой). Привязка к индексам BTN_*,
  а не к scancodes клавиш: touch следует за любой раскладкой input.cfg.
- `web/shell.html`: touch-кнопки в двух ориентациях (только на тач-устройствах):
  **портрет** — кнопки под экраном с игрой (D-pad слева + лица справа по центру
  ряда, L1/SELECT/START/R1 рядом ниже; canvas уменьшается через media query так,
  чтобы игра+кнопки помещались на экране); **ландшафт** — фиксированный overlay
  поверх экрана (D-pad слева по центру, лица справа по центру в ромбе X сверху /
  Y слева / A справа / B снизу, L1/R1 сверху по углам, SELECT/START снизу по углам).
  Pointer Events + setPointerCapture на каждую кнопку (мультитач), preventDefault
  на pointer events, `touch-action: none`, viewport `maximum-scale=1` против зума
  двойным тапом; первый тап скрывает оверлей «Клик — играть» и фокусирует canvas;
  кнопки — divs без tabindex (не забирают фокус у canvas). Кнопки вызывают
  `ts_touch_set_btn(...)` напрямую через JS — синтетических KeyboardEvent нет.
  data-btn = индекс BTN_* движка
  (0=LEFT..3=DOWN, 4=A, 5=B, 6=START, 7=SELECT, 8=X, 9=Y, 10=L1, 11=R1).
- Проверка: web-smoke PASS после пересборки оболочки (canvas не-чёрный, консоль
  чистая); desktop-сборка + ctest 18/18 не затронуты.

## Сделано — 5c-7b: AngelScript-sandbox (лимиты инструкций/памяти, стек)

## Сделано — 5c-8: web-сборка (Emscripten) и itch-dist

**Итог.** Картридж играется в браузере на том же SDL-стеке, что и desktop:
`tasysole_web` → `index.html` + `index.js` + `index.wasm` + `index.data`;
картридж preload'ится через `--preload-file`, смена картриджа —
`-DTASYSOLE_CARTRIDGE_DIR=...` без правок C++; smoke-тест
`tools/web_smoke.ps1` — PASS (консоль чистая, canvas не-чёрный);
desktop-сборка не тронута — ctest 18/18. itch-dist: `dist/tasysole-web.zip`
(4 файла в корне).

- Web-SDL (`-sUSE_SDL=2`) из локальных исходников:
  `third_party/SDL-release-2.32.10` (полный исходник SDL2, скачан
  пользователем) скопирован в кэш порта emscripten через
  `EMCC_LOCAL_PORTS=sdl2=<путь>` при первой сборке; `libSDL2.a`
  (wasm32-emscripten) теперь живёт в кэше
  `C:\emsdk\upstream\emscripten\cache\sysroot\lib\wasm32-emscripten\` —
  дальнейшие сборки `-sUSE_SDL=2` идут без сети и без переменных окружения.
- `src/main.cpp`: web-путь `#elif TASYSOLE_USE_SDL` — те же `SdlPresenter` +
  `DesktopInput` + `AudioDevice`, что на desktop; цикл `SdlWebFrame` через
  `emscripten_set_main_loop_arg` (rAF-ритм, фиксированный шаг 1/60;
  `SDL_Delay` на web не используется — без ASYNCIFY он busy-waitит). Старый
  SDL-free путь (`WebPresenter` + EM_JS `ts_frame_upload`) сохранён как
  fallback под `TASYSOLE_WEB_USE_SDL=OFF`.
- `CMakeLists.txt`: опция `TASYSOLE_WEB_USE_SDL` (ON по умолчанию): цель
  `tasysole_web` получает `sdl_presenter.cpp` + `audio_device.cpp`,
  `-DTASYSOLE_WEB_SDL=1` и `-sUSE_SDL=2` и в compile-options, и в link-flags
  (на этапе компиляции без него emcc резолвит `<SDL.h>` в fakesdl, который
  сразу `#error`'ит).
- `src/sdl_presenter.cpp`: на web рендерер принудительно `"software"`
  (fillCanvas2D, без WebGL; 320×200 — дешёво). На web окно создаётся ровно
  320×200 и НЕ с флагом SDL_WINDOW_RESIZABLE: emscripten-драйвер читает computed
  CSS-размер canvas (fake size trick в Emscripten_CreateWindow) и делает его
  внутренним буфером с произвольным соотношением сторон → растяжение кадра.
  Без RESIZABLE buffer всегда равен window->w x window->h = 320x200; масштаб
  делает CSS (canvas { width:100%; height:auto; image-rendering:pixelated }).
  Логический размер / integer scale на web не задаются (desktop сохранён).
- `web/shell.html`: `Module.canvas` задаётся до сгенерированного JS —
  EM_ASM-глю SDL (`Emscripten_UpdateWindowFramebuffer`) читает
  `Module['canvas']` напрямую (DOM-апи emscripten резолвит `#canvas` через
  querySelector, но EM_ASM — нет).
- Web-аудио работает: SDL_emscriptenaudio → Web Audio (в headless smoke
  «[audio] device opened at 44100 Hz»); звук стартует после user gesture.
  Геймпад на web недоступен: порт SDL2 для emscripten не реализует DOM
  Gamepad API (`SDL_NumJoysticks` = 0) — web-ввод только клавиатура,
  геймпад остаётся desktop-функцией.
- `tools/web_smoke.ps1`: статический сервер в дочернем `powershell`-процессе
  (синхронный `HttpListener.GetContext`) + headless Edge (SwiftShader,
  `--virtual-time-budget=30000`) → скриншот + stderr; проверки: нет ошибок
  в консоли, canvas-регион не-чёрный (>1%). Не ctest — отдельный прогон.
- Отклонения от плана (`steps.md` §12) — сняты:
  - `-sUSE_SDL=2` теперь доступен из локальных исходников (см. выше);
    web-бэкенд без SDL остался как fallback (`TASYSOLE_WEB_USE_SDL=OFF`).
  - glemu/ANGLE-путь отброшен (в headless 0/64000 пикселей отрисовалось) →
    software-рендерер SDL + `putImageData`.
  - Web-аудио реализовано вместе с web-SDL.

**Питфоллы Emscripten 7 / этой среды** (для будущих шагов):
- `Module["preMainLoop"]` не входит в `INCOMING_MODULE_JS_API` — хук
  отбрасывается при линке; HEAP-вью (`HEAPU8`) — closure-переменные
  module scope, а не поля `Module`. Рабочий механизм — EM_JS в C++
  (module scope, неявная зависимость `HEAPU8`).
- `-sEXPORTED_FUNCTIONS` без явного `'_main'` DCE-ит `main`.
- Ninja не отслеживает `--shell-file` как зависимость: после правки
  `web/shell.html` удалять `build-web\index.*` и перелинковать.
- Статический сервер обязан ставить Content-Type: без него браузер отдаёт
  `index.html` как text/plain и скрипты не исполняются.
- SDL web: EM_ASM-глю `Emscripten_UpdateWindowFramebuffer` читает
  `Module['canvas']` напрямую — без `Module.canvas = ...` в shell падает
  `Cannot read properties of undefined (reading 'createImageData')`, хотя
  `SDL_CreateWindow` проходит (DOM-апи emscripten резолвит `#canvas` через
  querySelector). `-sUSE_SDL=2` нужен и в compile-options: иначе emcc
  резолвит `<SDL.h>` в fakesdl с `#error`.
- В этой среде `BeginGetContext` не работает (соединения refuse) — только
  синхронный `GetContext()` в цикле (в дочернем процессе); прямой
  `2> $file` для stderr нативной команды не создаёт файл — ловить через
  `2>&1 | Out-File` с временным `$ErrorActionPreference = "Continue"`.

## Структура

```
main.tsrc                     # корневой картридж: meta/code/levels/... + __include__
prompt_6a_audio.md            # готовый промпт шага 6a (SFX + __music__)
levels/                       # .tslvl — уровни (map/spawn/entities/floors/ceilings)
atlases/                      # .tsinc-фрагменты с __atlases__/__sprites__
logic/                        # .tsinc-фрагменты с __code__ (логика)
assets/                      # спрайты-ассеты: staff.txt, goblin/boy/portal_16x16.txt
src/main.cpp                  # desktop-цикл: SdlPresenter + App + AudioDevice + ввод (input.cfg)
src/app.{h,cpp}               # App::Start/Tick/Render/Stop/Buffer (SDK-нейтральное ядро)
src/framebuffer.{h,cpp}       # кадр 320x200 ARGB, HUD, RenderWorld, эффекты (без SDL)
src/sdl_presenter.{h,cpp}     # SDL-окно/масштаб/Present/PollEvents/Now (единственный <SDL.h> ядра)
src/as_portability.h          # GenericThunk + TS_REGISTER_GLOBAL (asCALL_GENERIC/CDECL)
src/vfs.{h,cpp}               # каталог/.tsol (miniz), лимиты ZIP, кэш в памяти
src/engine.{h,cpp}            # AngelScript-хост, API, владеет Cartridge/Player
src/tsrc.{h,cpp}              # парсер .tsrc (секции, легенды, декларации), чтение через VFS
src/world.h                   # PlayerState, движение/поворот, struct Entity
src/entities.h                # EntityStore (header-only): spawn/params/двери/CellPassable
src/world_query.{h,cpp}       # CastRayWall/IsWallAt/HasLineOfSight (без SDL)
src/map.h                     # WorldMap {w,h,cells}, demo/free-cell
src/texture.{h,cpp}           # TextureTable (PNG+ASCII), BlitTexture, stb_image (VFS)
src/palette.h                 # Sweetie16
src/raycast.{h,cpp}           # DDA, пол/потолок, спрайты, мини-карта (без SDL)
src/hud.{h,cpp}               # HUD: UTF-8 текст/метрики, FillRect, DrawBitmap (без SDL)
src/font.h                    # встроенный пропорциональный шрифт (ASCII+кириллица)
src/music.{h,cpp}             # 6a: парсер __music__, Song/SongLibrary (без SDL)
src/audio.{h,cpp}             # 6a: синтез, банк сэмплов, микшер, музыка (без SDL)
src/audio_device.{h,cpp}      # 6a: SDL2 queue (SDL_QueueAudio), Pump(dt)
tests/test_audio.cpp          # 6a: headless-тесты парсера/микшера (ctest test_audio)
tests/test_as_portability.cpp # 5c-7: generic-путь AngelScript (TS_REGISTER_GLOBAL_ON)
tests/test_tsol.cpp           # 5c-7: ZIP vs каталог, лимиты, PNG из памяти
tools/font_preview.cpp        # dev-превью шрифта (цель font_preview, не ctest)
src/input.h                   # ButtonEdge (rising edge), header-only (без SDL)
src/input_layout.{h,cpp}      # 5c-6b: раскладка 12 кнопок (клавиатура + геймпад, OR), парсер input.cfg (без SDL)
src/map_png.{h,cpp}           # map.png -> WorldMap (VFS, stbi_*_from_memory)
tests/                        # headless-цели CMake
third_party/                  # SDL2, stb_image, AngelScript (+ add-ons), miniz
```

## Инварианты

- Ядро (`raycast`, `hud`, `world_query`, `entities`, `level*`) не включает SDL
  и тестируется headless. Для 6a: `music`/`audio` — тоже без SDL, SDL только
  в `audio_device`.
- В C++ нет AI, оружия, подбора, победы, меню, экономики, жанровых звуковых
  правил. Только данные и примитивы; поведение — в `__code__`.
- Статический контент уровня — в файлах, динамические спавны — в `update()`
  (`init()` вызывается один раз при старте хоста; hot-reload отсутствует).
- `LoadLevel` не пересобирает модуль: глобалы скрипта сохраняются, хранилище
  сущностей очищается, ID назначаются заново с `1`.
- Ввод: `BTN_*` в скрипте, платформенная трансляция — в одном месте
  (`input_layout` + `main.cpp`; снимок `bool down[12]` — `App::SetInput` →
  `engine.cpp`).

## Roadmap

| Шаг | Содержание | Статус |
|---|---|---|
| 1–4d | Рейкастер, TextureTable, `.tsrc`, сущности, `map.png`, атласы | done |
| 5a | Пол/потолок, двери | done |
| 5b | Коллизии, спрайты, Z-buffer | done |
| 5c-0 | Мёртвый код, масштаб спрайтов, `solid`/`spriteId`, health/params | done |
| 5c-1 | HUD-модуль, `draw()`, примитивы, мини-карта | done |
| 5c-2 | `Z`/`X`, edge detection, `IsButtonPressed`, действие | done |
| 5c-3 | Произвольные типы, перечисление, `TryMoveEntity`, LOS/луч, `scriptmath` | done |
| 5c-4 | `__levels__` + `.tslvl`, `LoadLevel`, переходы | done |
| 5c-4a | UTF-8 + кириллица, пропорциональный шрифт, `TextHeight` | done |
| 5c-5a | Меню (СТАРТ/ОПЦИИ, стрелка выбора, Z) + вспышка попадания | done |
| 5c-5b | NPC-диалог (X у NPC, затемнение нижней половины, выбор → консоль) + цвета | done |
| 5c-5 | Оружие: анимация атаки, кулдаун + полоска, реакция врага на урон, спрайты goblin/boy/portal | done |
| пресеты-1 | Декларативные пресеты сущностей: wall/billboard, collide, minimap, face | done |
| 6a | Процедурный звук: `Instrument`/`Note`/`Hit`/`PlaySound`, `__music__`, микшер, SDL queue | done |
| 5c-6a | Хук `onLevelLoaded()` | done |
| 5c-6b | Полный набор кнопок RetroPad (12), desktop-раскладка (`input.cfg`, геймпад) | done |
| 5c-6c | Визуальные эффекты: дымка, верхний свет, виньетка, тинт кадра, тряска, тинт спрайтов | done |
| 5c-7 | Платформенные швы, AngelScript portability, VFS/`.tsol` | done |
| 5c-7b | AngelScript-sandbox: лимиты инструкций/памяти, стек, execution policy | pending |
| 5c-8 | Web-сборка (Emscripten) и itch-dist | done |
| 5c-9 | Touch-кнопки web-сборки через seam виртуальных клавиш (libretro-ready) | done |
| 6b | `music.png` → Song, экспорт Song → `music.png` (F6) | later |
| 7–9 | Libretro, атмосфера, ImGui-редакторы | later |

Порядок был изменён пользователем: **6a шёл вне очереди**, до 5c-6, и
выполнен. 6b (`music.png`) остаётся после 5c-8.

## Сборка и тесты

```powershell
cmake --build build --config Release
& "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe" --test-dir build -C Release --output-on-failure

# generic-путь AngelScript (AS_MAX_PORTABILITY) без emsdk:
cmake -S . -B build_portability -DTASYSOLE_FORCE_PORTABILITY=ON
cmake --build build_portability --config Release
ctest --test-dir build_portability -C Release --output-on-failure

# web-сборка (Emscripten, SDL2 wasm из кэша порта):
$env:PATH = "C:\emsdk;C:\emsdk\upstream\emscripten;C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;" + $env:PATH
emcmake cmake -S . -B build-web -G Ninja   # первый аргумент — 'cmake'!
cmake --build build-web
# без SDL: -DTASYSOLE_WEB_USE_SDL=OFF (fallback-бэкенд canvas 2D).
# после правки web/shell.html или src/main.cpp: Remove-Item build-web\index.*
# и пересобрать (ninja не отслеживает --shell-file).

# web-smoke (отдельно от ctest):
powershell -File tools\web_smoke.ps1 -BuildDir build-web -Port 8787
# PASS: консоль чистая + canvas-регион не-чёрный.
```

Запуск: `build\Release\tasysole.exe [main.tsrc | game.tsol]`. POST_BUILD
копирует `main.tsrc`, атлас и `SDL2.dll`.

## Грабли

- **AngelScript 2.38:** `Prepare` + `SetArgFloat`; нет C-кастов и неявного
  int→bool; `MessageCallback` — один аргумент; массивы НЕ встроенный тип —
  `RegisterScriptArray(engine, true)` (add-on `scriptarray`); словарь —
  обычный тип `dictionary` (не шаблон), значение достаётся через
  `get(key, v)` (дик-тип `?`), `cast<T>` — только для handle-типов.
- **Win32-имена:** `DrawText`, `SetPixel`, `GetKeyState` — макросы. C++-функции
  называть `HostDrawText`/`HostSetPixel`/..., имя для скрипта — строкой.
  Windows SDK также определяет `DELETE` (winnt.h) и `GRAVE` (kbd.h) — такие
  имена констант в заголовках, включаемых из файлов с `windows.h`, нельзя.
- **SDL blending:** `Present()` его не включает. Спрайты HUD и мира выводить
  через `BlitTextureMasked`, иначе alpha станет чёрным.
- **moved-from:** после `m_cartridge = std::move(parsed)` читать
  `parsed.startLevel` нельзя (пусто) — брать из `m_cartridge`.
- **Индексы сущностей** сдвигаются после `RemoveEntity`: собирать id и
  проверять `EntityExists`.
- **PNG-каналы:** stb отдаёт RGBA, внутренний формат — `0xAARRGGBB`; не
  переставлять R/B.
- **ASCII-атласы vs `__textures__`:** тайлы `__atlases__` (`ascii N`)
  грузятся с `TextureSource::AsciiAtlas`, а `__textures__`/`SetWallTexture` —
  с `Code`. `ApplyCodeTextures` снимает только `Code`; если сложить
  ASCII-атласы в `Code`, связка `LoadAtlases` → `ApplyCodeTextures` в
  `LoadInitial` стирает все ASCII-спрайты (стрелка меню, оружие, портал,
  NPC), хотя PNG-атласы остаются. Регрессия 5c-5; стережёт
  `check_sprites` (снимает `Code` после загрузки атласов).
- **MSVC:** `enable_language(ASM_MASM)`, `SDL_MAIN_HANDLED`; при смене SDK
  удалять `build/*.dir` и `*.lib`.
- **PowerShell** `Get-Content`/`Set-Content` ломают UTF-8 — править файлы
  инструментами `write`/`edit`.
- **Спавн сущностей:** координаты сущности должны быть в свободной клетке
  (`map.At == 0`). В level1 guard и barrel стояли в клетках столбов `C=5` —
  guard не мог двигаться и был невидим для LOS (луч бьёт в стену его же
  клетки), barrel — непроходная. Проверка: `test_tsrc` сверяет позиции
  сущностей level1 с файлом.
- **UTF-8:** картридж и фрагменты — UTF-8 (BOM срезается парсером). Файл в
  CP1251/Win1251 даст `?` на кириллице: декодер кодировку не угадывает.
  Вывод `font_preview` в PowerShell писать через `Out-File -Encoding utf8`,
  иначе получится двойная перекодировка.
- **Микширование (6a):** `Render` переводит PCM int16 в [-1,+1] делением на
  `32767.0` ПЕРЕД громкостями (music/sfx), затем `sum *= m_master` и
  `Saturate`. Суммирование сырых int16 значений до насыщения клипает всё
  на полную шкалу.
- **SDL2, не SDL3 (6a):** `SDL_OpenAudioDevice` — 5-аргументная форма
  (`SDL_AUDIO_ALLOW_FREQUENCY_CHANGE`); `SDL_DEFAULT_AUDIO_DEVICE` —
  константа SDL3.
- **`#` в нотах (6a):** `F#5` недопустим в AngelScript (имя `#`) — в
  скрипте ноты-константы `Fs5`/`Bb3`; в `__music__` оба варианта
  принимаются, предпочитать `Fs`/`Bb`.
- **`ParseSongs` (6a):** очищает библиотеку при каждом вызове — все песни
  одной загрузки парсить одним вызовом; повторный вызов стирает предыдущие.
- **Тесты каналов (6a):** короткий сэмпл (0.1 с = ровно 2205 сэмплов)
  заканчивается ровно в конце `Render(2205)` — для проверки вытеснения
  каналов брать 0.2 с (4410), чтобы старые каналы жили дольше одного рендера.
- **Дефолтное аудиоустройство (6a):** на Windows `SDL_OpenAudioDevice("")`
  может падать с "No such device", даже когда устройства есть: системный
  дефолт (например, Bluetooth A2DP-гарнитура) не открывается через
  waveOut-драйвер SDL. Фолбэк в `AudioDevice::Init`: перечислить
  `SDL_GetNumAudioDevices`/`SDL_GetAudioDeviceName` и открыть первое по
  имени. Проверено на машине с USB-динамиками: дефолт падал, явное имя
  открывалось 48000 Hz mono.
- **В pwsh emsdk_env.bat не помогает (он меняет PATH только в своём дочернем cmd-процессе) — нужно вручную: 
  $env:PATH = "C:\emsdk;C:\emsdk\upstream\emscripten;" + $env:PATH. Тогда доступны emcc, emcmake, emrun.
- **Web-сборка (5c-9):** `emcmake` требует первым аргументом имя исполняемого файла (`emcmake cmake -S . ...`, а не `emcmake -S . ...`). Кэш `build-web\CMakeCache.txt` может держать устаревший `TASYSOLE_CARTRIDGE_DIR` (например, `web/cartridge`) — при ошибке file_packager «does not exist» удалить `build-web` и переконфигурировать. Экспортированные EMSCRIPTEN_KEEPALIVE функции попадают в JS как `Module['_<имя>']` (префикс подчёркивания). После правки `web/shell.html` удалять `build-web\index.*` и перелинковать (ninja не отслеживает --shell-file).
- **Портативная Windows-сборка (статический CRT):** опция `TASYSOLE_STATIC_CRT` (default ON) в CMakeLists.txt задаёт `CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded$<$<CONFIG:Debug>:Debug>` → Release `/MT`, Debug `/MTd` для всех MSVC-таргетов. exe и SDL2.dll импортируют только системные Windows DLLs (проверено dumpbin'ом) — VC++ Redistributable не требуется. Дистрибутив: `tools/package_win.ps1` → `dist/tasysole-win.zip` (exe + main.tsrc + assets + levels + atlases + logic + SDL2.dll). Сборка в чистом каталоге `build-static` (VS generator игнорирует CMAKE_BUILD_TYPE — конфигурацию передавать через `--config Release`); ctest -C Release из build-static.
