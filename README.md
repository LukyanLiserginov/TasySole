```
█████  ███   ████ █   █  ████  ███  █     █████
 ░█░░░█ ░░█ █ ░░░░ █ █ ░█ ░░░░█ ░░█ █░    █░░░░░
  █░░░█████░ ███░░░ █ ░ ░███░░█░ ░█░█░░   ████░░░
  █░░ █░░░█░░ ░░█   █░ ░  ░░█ █░░ █░█░░   █░░░░
  █░░ █░░░█░████░░  █░░ ████░░ ███ ░█████ █████░
   ░░  ░░  ░░░░░░ ░  ░░  ░░░░ ░ ░░░ ░░░░░░ ░░░░░
    ░   ░   ░ ░░░░    ░   ░░░░   ░░░  ░░░░░ ░░░░░
```

Пиксельный движок-картриджный симулятор: игра задаётся не только кодом, но и
контентом в формате `.tsrc` (атласы, уровни, логика AngelScript). Движок читает
картридж, компилирует скрипт картриджа через AngelScript и рендерит мир
(DDA-рейкастер, HUD, музыка, ввод) — на десктопе (SDL2) и в браузере (Emscripten/WASM).

## Структура репозитория

```
├── src/            ядро движка (C++17)
├── tests/          headless-тесты ядра (ctest)
├── tools/          dev-инструменты (источники; бинарники не коммитятся)

├── cartridges/    каталог с подпапками картриджей (единый источник для desktop и web)
│   ├── Minimal/    минимальный ASCII-картридж (только main.tsrc)
│   ├── AtlasPNG/   комната из тайлов PNG-атласа (atlas.png + main.tsrc)
│   └── RPG/        полный демо-картридж: meta, __atlases__, __levels__, __code__
│       ├── atlases/world.tsinc   именованные атласы (ascii)
│       ├── levels/               .tslvl уровни
│       └── logic/                .tsinc фрагменты логики (AngelScript)
├── web/shell.html  шаблон оболочки страницы для Emscripten-сборки
├── docs/           документация (TDD, планы, сборка веб)
├── third_party/    angelscript, miniz, stb, SDL2 (vendored исходники)
└── CMakeLists.txt  сборка (desktop + web)
```

## Сборка (desktop, Windows x64)

Требуется MSVC, CMake ≥ 3.16 и prebuilt SDL2 в `third_party/sdl2/SDL2-2.32.10`.

```powershell
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build/Release --output-on-failure
```

Бинарник появится рядом с скопированным картриджем; запуск — `tasysole.exe [путь к main.tsrc]`
(по умолчанию берётся `main.tsrc` рядом с exe).

## Сборка (web, Emscripten/WASM)

См. `docs/как собрать веб.txt`. Кратко:

```powershell
emcmake -S . -B build-web -G Ninja -DTASYSOLE_CARTRIDGE_DIR=<папка картриджа>
cmake --build build-web
```

По умолчанию используется `cartridges/Minimal` — минимальный ASCII-картридж (тот же картридж, что и для desktop).
Для другого картриджа просто задайте `TASYSOLE_CARTRIDGE_DIR=<подпапка>`.

## Скриншоты

![Игра](docs/images/TasySole_gameplay.png)
![Комната](docs/images/TasySole1.png)
![Меню](docs/images/TasySole_menu.png)
![Пауза](docs/images/TasySole_pause.png)
![Туман](docs/images/TasySole_fog.png)
![Web — горизонтальный](docs/images/TasySole_web_h.jpg)
![Web — вертикальный](docs/images/TasySole_web_v.jpg)

## Тесты

Headless-тесты ядра без SDL; запуск через `ctest` после сборки desktop.
Тесты используют PNG атлас из `cartridges/AtlasPNG/atlas.png`; check_sprites / test_tsrc / test_sandbox запускаются на `cartridges/RPG/main.tsrc`.

## Лицензия

MIT — см. [LICENSE](LICENSE).

