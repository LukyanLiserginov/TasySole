cmake_minimum_required(VERSION 3.16)
project(TasySole CXX)
# Шаг: портативная Windows-сборка — статический CRT (/MT, /MTd для Debug).
# При ON все таргеты MSVC линкуются со статической runtime библиотекой и не
# требуют vcruntime140/msvcp140 из системы. SDL2 остаётся prebuilt DLL рядом с exe.
option(TASYSOLE_STATIC_CRT "Static CRT linking for MSVC targets (portable build)" ON)
if(MSVC AND TASYSOLE_STATIC_CRT)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "MSVC runtime library" FORCE)
endif()
# miniz (VFS/.tsol, шаг 5c-7) — C-исходники.
enable_language(C)
if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    # MASM (ml64) для as_callfunc_x64_msvc_asm.asm.
    # ВАЖНО: enable_language(ASM_MASM), а не project(... ASM) — иначе
    # .asm-файл выбирает cl.exe как ассемблер и остаётся несобранным
    # (LNK2019: CallX64, GetReturnedFloat, GetReturnedDouble).
    enable_language(ASM_MASM)
endif()

# Шаг 5c-7: проверить generic-путь AngelScript без emsdk. При ON
# AS_MAX_PORTABILITY определяется и для angelscript, и для приложения:
# host-функции регистрируются через asCALL_GENERIC (src/as_portability.h).
option(TASYSOLE_FORCE_PORTABILITY
       "Build with AS_MAX_PORTABILITY (generic AngelScript calls)" OFF)

# Шаг 5c-8: web-сборка (Emscripten/WASM). AngelScript на wasm требует
# generic-вызовы (AS_MAX_PORTABILITY) — форсируем при EMSCRIPTEN.
if(EMSCRIPTEN)
    set(TASYSOLE_FORCE_PORTABILITY ON)
endif()

# Шаг 5c-8 (редакция 2): web-сборка с SDL2 (-sUSE_SDL=2). emcc собирает
# libSDL2.a из исходников SDL (порт sdl2; кэш в
# C:\emsdk\upstream\emscripten\cache — собран офлайн из локального дерева
# third_party/SDL-release-2.32.10 через EMCC_LOCAL_PORTS). Тогда веб
# использует тот же SDL-слой, что и десктоп: SdlPresenter (окно на #canvas,
# software-рендерер), DesktopInput (DOM-клавиатура + геймпад), AudioDevice
# (Web Audio). При OFF — канвас-fallback без SDL (WebPresenter/putImageData).
option(TASYSOLE_WEB_USE_SDL
       "web build with SDL2 (-sUSE_SDL=2)" ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Пути к зависимостям (third_party)
set(SDL2_ROOT ${CMAKE_SOURCE_DIR}/third_party/sdl2/SDL2-2.32.10)
set(AS_ROOT   ${CMAKE_SOURCE_DIR}/third_party/angelscript/src/sdk/angelscript)

# ---------------------------------------------------------------------------
# SDL2 — prebuilt Windows x64 (DLL + импортная либа). Только desktop:
# web-сборка (5c-8) не использует SDL (canvas/ввод через Emscripten html5).
# ---------------------------------------------------------------------------
if(NOT EMSCRIPTEN)
add_library(SDL2 SHARED IMPORTED)
set_property(TARGET SDL2 APPEND PROPERTY IMPORTED_LOCATION_RELEASE ${SDL2_ROOT}/lib/x64/SDL2.dll)
set_property(TARGET SDL2 APPEND PROPERTY IMPORTED_LOCATION_DEBUG   ${SDL2_ROOT}/lib/x64/SDL2.dll)
set_property(TARGET SDL2 APPEND PROPERTY IMPORTED_LOCATION_MINSIZEREL ${SDL2_ROOT}/lib/x64/SDL2.dll)
set_property(TARGET SDL2 APPEND PROPERTY IMPORTED_LOCATION_RELWITHDEBINFO ${SDL2_ROOT}/lib/x64/SDL2.dll)
set_property(TARGET SDL2 APPEND PROPERTY IMPORTED_IMPLIB_RELEASE ${SDL2_ROOT}/lib/x64/SDL2.lib)
set_property(TARGET SDL2 APPEND PROPERTY IMPORTED_IMPLIB_DEBUG   ${SDL2_ROOT}/lib/x64/SDL2.lib)
set_property(TARGET SDL2 APPEND PROPERTY IMPORTED_IMPLIB_MINSIZEREL ${SDL2_ROOT}/lib/x64/SDL2.lib)
set_property(TARGET SDL2 APPEND PROPERTY IMPORTED_IMPLIB_RELWITHDEBINFO ${SDL2_ROOT}/lib/x64/SDL2.lib)
target_include_directories(SDL2 INTERFACE ${SDL2_ROOT}/include)
endif()

# ---------------------------------------------------------------------------
# AngelScript — статическая либа из исходников
# ---------------------------------------------------------------------------
# Портативность: все as_callfunc_*.cpp защищены #ifdef AS_X64_GCC /
# AS_X64_MSVC и т.п., поэтому глоб *.cpp безопасен для любой платформы:
#   - Linux x86_64: подхватывается as_callfunc_x64_gcc.cpp (asm не нужен);
#   - Windows x64 MSVC: as_callfunc_x64_msvc.cpp + MASM-файл (ниже);
#   - ARM/ARM64: .S-файлы (as_callfunc_arm*.S) глобом НЕ собираются —
#     при портировании добавляйте нужный вручную, например:
#     list(APPEND AS_SOURCES ${AS_ROOT}/source/as_callfunc_arm64_gcc.S)
file(GLOB AS_SOURCES ${AS_ROOT}/source/*.cpp)
# CScriptBuilder — add-on для сборки модуля из __code__ main.tsrc
list(APPEND AS_SOURCES
     ${CMAKE_SOURCE_DIR}/third_party/angelscript/src/sdk/add_on/scriptbuilder/scriptbuilder.cpp)
# scriptstdstring — string для SetWallTexture(id, const string &in)
list(APPEND AS_SOURCES
     ${CMAKE_SOURCE_DIR}/third_party/angelscript/src/sdk/add_on/scriptstdstring/scriptstdstring.cpp)
# scriptmath — sin/cos/atan2/sqrt/abs/pow/... для скрипта (Phase 5c-3)
list(APPEND AS_SOURCES
     ${CMAKE_SOURCE_DIR}/third_party/angelscript/src/sdk/add_on/scriptmath/scriptmath.cpp)
# scriptarray — CScriptArray, нужен scriptdictionary (GetKeys)
list(APPEND AS_SOURCES
     ${CMAKE_SOURCE_DIR}/third_party/angelscript/src/sdk/add_on/scriptarray/scriptarray.cpp)
# scriptdictionary — Dictionary<string, int> для скрипта (ключи — string;
# регистрируется ПОСЛЕ scriptstdstring)
list(APPEND AS_SOURCES
     ${CMAKE_SOURCE_DIR}/third_party/angelscript/src/sdk/add_on/scriptdictionary/scriptdictionary.cpp)
# x64 MSVC: CallX64/GetReturnedFloat/GetReturnedDouble определены в MASM-файле.
# При AS_MAX_PORTABILITY нативные callfunc не используются — MASM не нужен.
if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT TASYSOLE_FORCE_PORTABILITY)
    list(APPEND AS_SOURCES ${AS_ROOT}/source/as_callfunc_x64_msvc_asm.asm)
endif()
add_library(angelscript STATIC ${AS_SOURCES})
if(TASYSOLE_FORCE_PORTABILITY)
    target_compile_definitions(angelscript PUBLIC AS_MAX_PORTABILITY)
endif()
target_include_directories(angelscript PUBLIC
     ${AS_ROOT}/include
     ${CMAKE_SOURCE_DIR}/third_party/angelscript/src/sdk/add_on/scriptbuilder
     ${CMAKE_SOURCE_DIR}/third_party/angelscript/src/sdk/add_on/scriptstdstring
     ${CMAKE_SOURCE_DIR}/third_party/angelscript/src/sdk/add_on/scriptmath
     ${CMAKE_SOURCE_DIR}/third_party/angelscript/src/sdk/add_on/scriptarray
     ${CMAKE_SOURCE_DIR}/third_party/angelscript/src/sdk/add_on/scriptdictionary)
target_compile_definitions(angelscript PRIVATE ANGELSCRIPT_STATIC)

# ---------------------------------------------------------------------------
# miniz + VFS (шаг 5c-7): .tsol = ZIP, чтение в память. VFS — единственная
# точка файлового доступа ядра (tsrc/engine/map_png/texture).
# ---------------------------------------------------------------------------
add_library(miniz STATIC
    third_party/miniz/miniz.c
    third_party/miniz/miniz_tdef.c
    third_party/miniz/miniz_tinfl.c
    third_party/miniz/miniz_zip.c)
target_include_directories(miniz PUBLIC ${CMAKE_SOURCE_DIR}/third_party/miniz)
# miniz — сторонний C-код: не сыпать его warning'ами в наш лог.
if(MSVC)
    target_compile_options(miniz PRIVATE /w)
endif()

add_library(tasysole_vfs STATIC src/vfs.cpp)
target_link_libraries(tasysole_vfs PUBLIC miniz)
target_include_directories(tasysole_vfs PUBLIC ${CMAKE_SOURCE_DIR}/src)

# ---------------------------------------------------------------------------
# Приложение
# ---------------------------------------------------------------------------
# main.cpp — desktop-цикл (SDL-окно/ввод/звук) И web-цикл (Emscripten,
# #ifdef __EMSCRIPTEN__); app.{h,cpp} — App::Tick/Render; framebuffer.{h,cpp}
# — буфер кадра без SDL; sdl_presenter.{h,cpp} — единственный файл ядра с
# <SDL.h>; engine.{h,cpp} — AngelScript-хост; tsrc.{h,cpp} — парсер .tsrc;
# map.h — WorldMap; texture.{h,cpp} — единая TextureTable (атлас + ASCII,
# без SDL); world.h — состояние мира; raycast.{h,cpp} — DDA-рейкастер без
# SDL; vfs.{h,cpp} — диск/.tsol.

# Картридж для сборки (единый источник для desktop и web): main.tsrc +
# опциональные atlases/ + levels/ + logic/ в подпапке cartridges/<имя>.
# По умолчанию Minimal — минимальный ASCII-картридж без PNG и уровней.
set(TASYSOLE_CARTRIDGE_DIR "${CMAKE_SOURCE_DIR}/cartridges/Minimal"
    CACHE PATH "Картридж для сборки: каталог с main.tsrc (+ atlases/ + levels/ + logic/)")
if(EMSCRIPTEN)
    # -----------------------------------------------------------------------
    # Web-сборка (шаг 5c-8): tasysole_web -> index.html + index.js +
    # index.wasm + index.data. Один картридж (preload в /cartridge), тот же
    # ядро без правок. По умолчанию — с SDL2 (-sUSE_SDL=2): SdlPresenter /
    # DesktopInput / AudioDevice, как в десктопной сборке.
    # TASYSOLE_WEB_USE_SDL=OFF — канвас-fallback без SDL.
    # -----------------------------------------------------------------------
    # Windows-пути с обратными слешами ломают LINK_FLAGS (\U = escape) —
    # приводим к прямым.
    string(REPLACE "\\" "/" TASYSOLE_SOURCE_FWD ${CMAKE_SOURCE_DIR})
    string(REPLACE "\\" "/" TASYSOLE_CARTRIDGE_DIR_FWD ${TASYSOLE_CARTRIDGE_DIR})
    set(TASYSOLE_WEB_SOURCES
        src/main.cpp
        src/app.cpp
        src/framebuffer.cpp
        src/engine.cpp
        src/tsrc.cpp
        src/texture.cpp
        src/raycast.cpp
        src/map_png.cpp
        src/hud.cpp
        src/world_query.cpp
        src/music.cpp
        src/audio.cpp
        src/input_layout.cpp)
    if(TASYSOLE_WEB_USE_SDL)
        # Тот же SDL-слой, что и десктоп (SDL2 — порт emcc, libSDL2.a в кэше).
        list(APPEND TASYSOLE_WEB_SOURCES
             src/sdl_presenter.cpp
             src/audio_device.cpp)
    endif()
    add_executable(tasysole_web ${TASYSOLE_WEB_SOURCES})
    set_target_properties(tasysole_web PROPERTIES
        SUFFIX ".html"
        OUTPUT_NAME "index")
    target_link_libraries(tasysole_web PRIVATE angelscript tasysole_vfs)
    # AS_MAX_PORTABILITY приходит PUBLIC от angelscript (форсится выше).
    target_compile_definitions(tasysole_web PRIVATE
        TASYSOLE_DEFAULT_CART=\"/cartridge/main.tsrc\")
    if(TASYSOLE_WEB_USE_SDL)
        # main.cpp/sdl_presenter.cpp выбирают web-SDL-путь по этому макросу.
        target_compile_definitions(tasysole_web PRIVATE TASYSOLE_WEB_SDL=1)
        # -sUSE_SDL=2 нужен и на этапе компиляции: без него emcc резолвит
        # <SDL.h> в fakesdl (он сразу #error'ит), а реальные заголовки SDL
        # из порта попадают в include-path только при включённом порте.
        target_compile_options(tasysole_web PRIVATE "-sUSE_SDL=2")
    endif()
    # stb_image.h — один заголовочный файл; реализация в texture.cpp.
    target_include_directories(tasysole_web PRIVATE ${CMAKE_SOURCE_DIR}/third_party/stb)
    # Один строковый аргумент (set() с несколькими строками делает список с ';').
    # -sUSE_SDL=2: SDL2 для wasm из порта emcc (libSDL2.a в кэше), окно на
    # #canvas, software-рендерер (2D-канвас), DOM-клавиатура/геймпад,
    # Web Audio.
    set(TASYSOLE_WEB_LINK_FLAGS "-sALLOW_MEMORY_GROWTH=1 -sFORCE_FILESYSTEM=1 -sEXIT_RUNTIME=0 -sSTACK_SIZE=1048576 -O3 --preload-file ${TASYSOLE_CARTRIDGE_DIR_FWD}@/cartridge --shell-file ${TASYSOLE_SOURCE_FWD}/web/shell.html")
    if(TASYSOLE_WEB_USE_SDL)
        string(APPEND TASYSOLE_WEB_LINK_FLAGS " -sUSE_SDL=2")
    endif()
    set_target_properties(tasysole_web PROPERTIES LINK_FLAGS "${TASYSOLE_WEB_LINK_FLAGS}")
else()
    add_executable(tasysole
        src/main.cpp
        src/app.cpp
        src/framebuffer.cpp
        src/sdl_presenter.cpp
        src/engine.cpp
        src/tsrc.cpp
        src/texture.cpp
        src/raycast.cpp
        src/map_png.cpp
        src/hud.cpp
        src/world_query.cpp
        src/music.cpp
        src/audio.cpp
        src/audio_device.cpp
        src/input_layout.cpp)
    target_link_libraries(tasysole PRIVATE SDL2 angelscript tasysole_vfs)
    if(TASYSOLE_FORCE_PORTABILITY)
        target_compile_definitions(tasysole PRIVATE AS_MAX_PORTABILITY)
    endif()
    # stb_image.h — один заголовочный файл; реализация в texture.cpp
    # (STB_IMAGE_IMPLEMENTATION).
    target_include_directories(tasysole PRIVATE ${CMAKE_SOURCE_DIR}/third_party/stb)

    # Копируем картридж рядом с exe, чтобы запуск работал из любой папки.
    # main.tsrc обязателен; atlases/levels/logic и PNG в корне каталога —
    # опциональные расширения (минимальный картридж их не имеет).
    add_custom_command(TARGET tasysole POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              ${TASYSOLE_CARTRIDGE_DIR}/main.tsrc $<TARGET_FILE_DIR:tasysole>)
    add_custom_command(TARGET tasysole POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              ${SDL2_ROOT}/lib/x64/SDL2.dll $<TARGET_FILE_DIR:tasysole>)
    file(GLOB TASYSOLE_CARTRIDGE_PNGS "${TASYSOLE_CARTRIDGE_DIR}/*.png")
    foreach(png IN LISTS TASYSOLE_CARTRIDGE_PNGS)
      add_custom_command(TARGET tasysole POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${png} $<TARGET_FILE_DIR:tasysole>)
    endforeach()
    if(EXISTS "${TASYSOLE_CARTRIDGE_DIR}/atlases")
      add_custom_command(TARGET tasysole POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${TASYSOLE_CARTRIDGE_DIR}/atlases $<TARGET_FILE_DIR:tasysole>/atlases)
    endif()
    if(EXISTS "${TASYSOLE_CARTRIDGE_DIR}/levels")
      add_custom_command(TARGET tasysole POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${TASYSOLE_CARTRIDGE_DIR}/levels $<TARGET_FILE_DIR:tasysole>/levels)
    endif()
    if(EXISTS "${TASYSOLE_CARTRIDGE_DIR}/logic")
      add_custom_command(TARGET tasysole POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${TASYSOLE_CARTRIDGE_DIR}/logic $<TARGET_FILE_DIR:tasysole>/logic)
    endif()
endif()

# ---------------------------------------------------------------------------
# Headless-тесты (без SDL): texture.cpp (stb) + raycast.cpp.
# ctest -C Release. Только desktop: web-сборка (emcmake) не включает ctest.
# ---------------------------------------------------------------------------
if(NOT EMSCRIPTEN)
enable_testing()

add_executable(test_texture tests/test_texture.cpp src/texture.cpp)
target_include_directories(test_texture PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
target_link_libraries(test_texture PRIVATE tasysole_vfs)
add_test(NAME test_texture COMMAND test_texture
         ${CMAKE_SOURCE_DIR}/cartridges/AtlasPNG/atlas.png)

add_executable(test_atlas tests/test_atlas.cpp src/texture.cpp)
target_include_directories(test_atlas PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
target_link_libraries(test_atlas PRIVATE tasysole_vfs)
add_test(NAME test_atlas COMMAND test_atlas
         ${CMAKE_SOURCE_DIR}/cartridges/AtlasPNG/atlas.png)

add_executable(test_raycaster tests/test_raycaster.cpp src/raycast.cpp src/texture.cpp)
target_include_directories(test_raycaster PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
target_link_libraries(test_raycaster PRIVATE tasysole_vfs)
add_test(NAME test_raycaster COMMAND test_raycaster)

# Визуальные эффекты (шаг 5c-6c): математика effects.h + применение в
# raycast::RenderWorld — headless, без SDL.
add_executable(test_effects tests/test_effects.cpp src/raycast.cpp src/texture.cpp)
target_include_directories(test_effects PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
target_link_libraries(test_effects PRIVATE tasysole_vfs)
add_test(NAME test_effects COMMAND test_effects)

# Диагностика (Phase 5c-5): спрайты сущностей из shipped-картриджа
# рендерятся headless-ом (парсер -> TextureTable -> RenderWorld).
add_executable(check_sprites tests/check_sprites.cpp
               src/tsrc.cpp src/texture.cpp src/raycast.cpp)
target_include_directories(check_sprites PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
target_link_libraries(check_sprites PRIVATE tasysole_vfs)
add_test(NAME check_sprites COMMAND check_sprites
         ${CMAKE_SOURCE_DIR}/cartridges/RPG/main.tsrc)

# Парсер .tsrc — без SDL/рендера.
# texture.cpp нужен: парсер __atlases__ проверяет PNG через stbi_info.
# music.cpp нужен: __music__ секция (шаг 6a) -> MusicSource + ParseSongs.
add_executable(test_tsrc tests/test_tsrc.cpp src/tsrc.cpp src/texture.cpp
                src/music.cpp)
target_include_directories(test_tsrc PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
target_link_libraries(test_tsrc PRIVATE tasysole_vfs)
add_test(NAME test_tsrc COMMAND test_tsrc ${CMAKE_SOURCE_DIR}/cartridges/RPG/main.tsrc)

# Аудио (шаг 6a): парсер __music__ + микшер/синтез — headless, без SDL.
add_executable(test_audio tests/test_audio.cpp src/music.cpp src/audio.cpp)
target_include_directories(test_audio PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME test_audio COMMAND test_audio)

# Уровни (Phase 5c-4): ParseLevel/LoadLevelFile/__levels__ +
# EntityStore для сущностей уровня — без SDL/AngelScript.
add_executable(test_levels tests/test_levels.cpp src/tsrc.cpp src/texture.cpp)
target_include_directories(test_levels PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
target_link_libraries(test_levels PRIVATE tasysole_vfs)
add_test(NAME test_levels COMMAND test_levels)

# Хранилище сущностей (entities.h, header-only) — без SDL/AngelScript.
add_executable(test_entities
               tests/test_entities.cpp src/tsrc.cpp src/texture.cpp)
target_include_directories(test_entities PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
target_link_libraries(test_entities PRIVATE tasysole_vfs)
add_test(NAME test_entities COMMAND test_entities)

# Карта из map.png (Phase 4c): стb-загрузка, квантизация в Sweetie16,
# приоритет над __map__, ошибки (размер, цвет вне палитры), fallback.
add_executable(test_map_png tests/test_map_png.cpp src/map_png.cpp src/texture.cpp)
target_include_directories(test_map_png PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
target_link_libraries(test_map_png PRIVATE tasysole_vfs)
add_test(NAME test_map_png COMMAND test_map_png)

# HUD (Phase 5c-1): hud.cpp — встроенный шрифт (font.h), UTF-8
# (ASCII + кириллица), TextWidth/TextHeight, DrawText, FillRect
# (альфа-блендинг), DrawBitmap — без SDL.
add_executable(test_hud tests/test_hud.cpp src/hud.cpp)
target_include_directories(test_hud PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME test_hud COMMAND test_hud)

# Dev-инструмент (не тест): ASCII-превью шрифта для правки глифов.
add_executable(font_preview tools/font_preview.cpp src/hud.cpp)
target_include_directories(font_preview PRIVATE ${CMAKE_SOURCE_DIR}/src)

# Ввод (Phase 5c-2, расширен 5c-6b): input.h — ButtonEdge (rising edge),
# header-only; input_layout.{h,cpp} — раскладка 12 кнопок (клавиатура +
# геймпад, input.cfg), чистый модуль без SDL.
add_executable(test_input tests/test_input.cpp src/input_layout.cpp)
target_include_directories(test_input PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME test_input COMMAND test_input)

# Запросы мира (Phase 5c-3): world_query.{h,cpp} — CastRayWall/IsWallAt/
# HasLineOfSight, без SDL (стена = map.At != 0 или выход за карту; закрытая
# дверь — стена; solid-сущности не стены).
add_executable(test_world_query tests/test_world_query.cpp src/world_query.cpp)
target_include_directories(test_world_query PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME test_world_query COMMAND test_world_query)

# Типы AngelScript (массивы/словари): headless — движок + string +
# dictionary + CScriptBuilder, без SDL. Проверяет, что int[]/string[] и
# Dictionary<string, int> компилируются и работают в скрипте картриджа.
add_executable(test_script_types tests/test_script_types.cpp)
target_link_libraries(test_script_types PRIVATE angelscript)
target_include_directories(test_script_types PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME test_script_types COMMAND test_script_types)

# Хук onLevelLoaded() (Phase 5c-6a): headless-тест хоста — ScriptEngineHost
# с картриджами, написанными в каталог сборки (окно SDL не открывается:
# FrameBuffer без окна). SDL не линкуется — ядро без SDL.
add_executable(test_onlevel tests/test_onlevel.cpp
                src/engine.cpp src/tsrc.cpp src/framebuffer.cpp
                src/texture.cpp src/raycast.cpp src/map_png.cpp src/hud.cpp
                src/world_query.cpp src/music.cpp src/audio.cpp
                src/input_layout.cpp)
target_link_libraries(test_onlevel PRIVATE angelscript tasysole_vfs)
target_include_directories(test_onlevel PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
add_test(NAME test_onlevel COMMAND test_onlevel)

# Песочница AngelScript (шаг 5c-7b, TDD §12.1): бюджет инструкций,
# лимит памяти (~4 МБ), лимит стека; реальный картридж main.tsrc.
add_executable(test_sandbox tests/test_sandbox.cpp
                src/engine.cpp src/tsrc.cpp src/framebuffer.cpp
                src/texture.cpp src/raycast.cpp src/map_png.cpp src/hud.cpp
                src/world_query.cpp src/music.cpp src/audio.cpp
                src/input_layout.cpp)
target_link_libraries(test_sandbox PRIVATE angelscript tasysole_vfs)
target_include_directories(test_sandbox PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
add_test(NAME test_sandbox COMMAND test_sandbox ${CMAKE_SOURCE_DIR}/cartridges/RPG/main.tsrc)

# AngelScript portability (шаг 5c-7): GenericThunk + TS_REGISTER_GLOBAL_ON.
# В обычной сборке — asCALL_CDECL, при TASYSOLE_FORCE_PORTABILITY —
# asCALL_GENERIC (AS_MAX_PORTABILITY PUBLIC у angelscript).
add_executable(test_as_portability tests/test_as_portability.cpp)
target_link_libraries(test_as_portability PRIVATE angelscript)
target_include_directories(test_as_portability PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME test_as_portability COMMAND test_as_portability)

# VFS/.tsol (шаг 5c-7): ZIP-картридж, лимиты, '..', PNG из памяти.
add_executable(test_tsol tests/test_tsol.cpp
               src/tsrc.cpp src/texture.cpp src/music.cpp)
target_link_libraries(test_tsol PRIVATE tasysole_vfs)
target_include_directories(test_tsol PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/stb)
add_test(NAME test_tsol COMMAND test_tsol
         ${CMAKE_SOURCE_DIR}/cartridges/AtlasPNG/atlas.png)
endif()
