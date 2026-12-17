// TasySole — хосты: desktop (SDL-окно) и web (Emscripten/WASM).
//
// Шаг 5c-7: игровой цикл, ввод и звук живут здесь; App/Framebuffer/engine
// не включают SDL. Тот же App::Tick/Render позже станет телом retro_run,
// а SdlPresenter заменится на web/libretro backend без правок ядра.
//
// Шаг 5c-8: web-backend без SDL — Emscripten html5-glue: DOM-клавиатура
// (keydown/keyup на canvas -> сканкоды -> input_layout), кадр в canvas
// через 2D putImageData (EM_JS ts_frame_upload в scope модуля читает
// RGBA-буфер презентера), картридж preload'ится в /cartridge,
// input.cfg читается оттуда же.
// WebGL/glemu не используется: фиксированная пиксельная картинка 320x200
// не требует GPU-пайплайна. Звук на web вне шага 5c-8 (нужен user gesture)
// — AudioDevice в web-сборке не инициализируется.
// Web-сборка с SDL2 (-sUSE_SDL=2): CMake определяет TASYSOLE_WEB_SDL для
// веб-таргета — тогда веб использует тот же SDL-слой, что и десктоп
// (SdlPresenter/DesktopInput/AudioDevice). Канвас-2D fallback (WebPresenter)
// компилируется только при отсутствии SDL.
#if defined(__EMSCRIPTEN__) && defined(TASYSOLE_WEB_SDL)
#define TASYSOLE_USE_SDL 1
#else
#define TASYSOLE_USE_SDL 0
#endif

#if !defined(__EMSCRIPTEN__) || TASYSOLE_USE_SDL
#define SDL_MAIN_HANDLED
#endif

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#if !defined(__EMSCRIPTEN__) || TASYSOLE_USE_SDL
#include <SDL.h>
#endif

#include "app.h"
#include "input_layout.h"
#include "vfs.h"

#if !defined(__EMSCRIPTEN__) || TASYSOLE_USE_SDL
#include "audio_device.h"
#include "sdl_presenter.h"
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#include <emscripten/em_js.h>
#include <emscripten/html5.h>
// Картридж preload'ится в /cartridge (CMake: --preload-file ...@/cartridge).
#ifndef TASYSOLE_DEFAULT_CART
#define TASYSOLE_DEFAULT_CART "/cartridge/main.tsrc"
#endif

// Пауза/возобновление: потеря фокуса окна и скрытие вкладки — одинаково
// для обоих веб-вариантов (SDL и канвас-fallback).
bool OnBlur(int type, const EmscriptenFocusEvent* e, void* ud)
{
    (void)type; (void)e; (void)ud;
    emscripten_pause_main_loop();
    return true;
}

bool OnFocus(int type, const EmscriptenFocusEvent* e, void* ud)
{
    (void)type; (void)e; (void)ud;
    emscripten_resume_main_loop();
    return true;
}

bool OnVisibility(int type, const EmscriptenVisibilityChangeEvent* e, void* ud)
{
    (void)type; (void)e; (void)ud;
    if (e->visibilityState == EMSCRIPTEN_VISIBILITY_HIDDEN)
        emscripten_pause_main_loop();
    else
        emscripten_resume_main_loop();
    return true;
}
#endif

namespace
{

// Шаг 5c-9: overlay логических кнопок для touch-кнопок web-сборки.
// JS вызывает экспортированную ts_touch_set_btn(buttonIndex, down) — она пишет
// во временный массив по индексу BTN_* (0..11); Poll() OR'ит его с результатом
// ButtonDown. Touch следует за любой раскладкой input.cfg (в отличие от seam
// на scancodes клавиш) и зеркалит libretro (RETRO_DEVICE_ID_JOYPAD_* → кнопки).
static uint8_t g_touchButtons[input_layout::kButtonCount] = {};

#ifdef __EMSCRIPTEN__
// Экспорт для JS (shell.html): EMSCRIPTEN_KEEPALIVE добавляет символ в
// exports без явного -sEXPORTED_FUNCTIONS (тот бы DCE-ил main).
EMSCRIPTEN_KEEPALIVE extern "C" void ts_touch_set_btn(int btn, int down)
{
    if (btn < 0 || btn >= input_layout::kButtonCount)
        return;
    g_touchButtons[btn] = down ? 1 : 0;
}
#endif

void OrTouchButtons(bool* down)
{
    for (int b = 0; b < input_layout::kButtonCount; ++b)
        if (g_touchButtons[b])
            down[b] = true;
}

// Раскладка из input.cfg рядом с картриджем (или внутри .tsol) — одна логика
// для desktop- и web-backend.
void LoadLayoutForCartridge(const char* cartridgePath,
                            input_layout::ButtonLayout& out)
{
    out = input_layout::DefaultLayout();
    const std::string cart = cartridgePath ? cartridgePath : "";
    std::string path;
    const bool archive = cart.size() >= 5 &&
        cart.compare(cart.size() - 5, 5, ".tsol") == 0;
    if (archive) {
        path = "input.cfg"; // внутри .tsol
    } else {
        const size_t slash = cart.find_last_of("/\\");
        path = (slash == std::string::npos ? std::string("./")
                                           : cart.substr(0, slash + 1)) +
               "input.cfg";
    }

    std::string text;
    std::string error;
    bool loaded = vfs::ReadFile(path, text, error);
    // Каталог: если рядом с картриджем input.cfg нет — пробуем CWD
    // (историческое поведение: input.cfg рядом с exe).
    if (!loaded && !archive && path != "input.cfg") {
        error.clear();
        loaded = vfs::ReadFile("input.cfg", text, error);
    }
    if (!loaded)
        return; // нет input.cfg — дефолтная раскладка

    std::vector<std::string> warnings;
    input_layout::ParseInputConfig(text.c_str(), out, warnings);
    for (const std::string& w : warnings)
        std::fprintf(stderr, "[input] %s\n", w.c_str());
    std::fprintf(stderr, "[input] загружен input.cfg\n");
}

#if !defined(__EMSCRIPTEN__) || TASYSOLE_USE_SDL

// Значения input_layout — стабильные ABI-константы SDL2: сверяем, чтобы
// таблица раскладки не разъехалась с backend'ом (ср. 5c-6b).
static_assert(input_layout::scan::A == SDL_SCANCODE_A, "scan code table != SDL2");
static_assert(input_layout::scan::Z == SDL_SCANCODE_Z, "scan code table != SDL2");
static_assert(input_layout::scan::LEFT == SDL_SCANCODE_LEFT,
              "scan code table != SDL2");
static_assert(input_layout::scan::UP == SDL_SCANCODE_UP, "scan code table != SDL2");
static_assert(input_layout::scan::TAB == SDL_SCANCODE_TAB, "scan code table != SDL2");
static_assert(input_layout::scan::ESCAPE == SDL_SCANCODE_ESCAPE,
              "scan code table != SDL2");
static_assert(input_layout::pad::A == SDL_CONTROLLER_BUTTON_A,
              "pad button table != SDL2");
static_assert(input_layout::pad::DPAD_UP == SDL_CONTROLLER_BUTTON_DPAD_UP,
              "pad button table != SDL2");

// Desktop-трансляция логических кнопок (BTN_* 0..11): клавиатура + геймпад,
// раскладка из input.cfg рядом с картриджем. Единственное место, знающее
// про SDL-ввод (шаг 5c-7/11.5).
class DesktopInput
{
public:
    void Init(const char* cartridgePath)
    {
        LoadLayoutForCartridge(cartridgePath, m_layout);
        if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
            std::fprintf(stderr, "[input] SDL game controller init failed: %s\n",
                         SDL_GetError());
            return;
        }
        const int count = SDL_NumJoysticks();
        for (int i = 0; i < count; ++i) {
            if (!SDL_IsGameController(i))
                continue;
            m_pad = SDL_GameControllerOpen(i);
            if (m_pad) {
                std::fprintf(stderr, "[input] game controller: %s\n",
                             SDL_GameControllerName(m_pad));
                break;
            }
        }
    }

    void Poll(bool down[input_layout::kButtonCount])
    {
        const uint8_t* keys = SDL_GetKeyboardState(nullptr);
        uint8_t padState[input_layout::kPadButtonCount] = {};
        if (m_pad) {
            for (int i = 0; i < input_layout::kPadButtonCount; ++i)
                padState[i] =
                    SDL_GameControllerGetButton(
                        m_pad, static_cast<SDL_GameControllerButton>(i))
                        ? 1 : 0;
        }
        for (int b = 0; b < input_layout::kButtonCount; ++b)
            down[b] = input_layout::ButtonDown(m_layout, b, keys, padState);
        OrTouchButtons(down);
    }

    void Shutdown()
    {
        if (m_pad) {
            SDL_GameControllerClose(m_pad);
            m_pad = nullptr;
        }
    }

private:
    input_layout::ButtonLayout m_layout = input_layout::DefaultLayout();
    SDL_GameController* m_pad = nullptr;
};

#endif // SDL-слой (desktop + web с SDL)

#if defined(__EMSCRIPTEN__) && !TASYSOLE_USE_SDL

// DOM KeyboardEvent.code -> сканкод (значения SDL2 ABI, те же, что
// input_layout::scan). Таблица покрывает все клавиши из kKeys input.cfg.
struct DomKey { const char* code; int scan; };

const DomKey kDomKeys[] = {
    {"KeyA", input_layout::scan::A},   {"KeyB", input_layout::scan::B},
    {"KeyC", input_layout::scan::C},   {"KeyD", input_layout::scan::D},
    {"KeyE", input_layout::scan::E},   {"KeyF", input_layout::scan::F},
    {"KeyG", input_layout::scan::G},   {"KeyH", input_layout::scan::H},
    {"KeyI", input_layout::scan::I},   {"KeyJ", input_layout::scan::J},
    {"KeyK", input_layout::scan::K},   {"KeyL", input_layout::scan::L},
    {"KeyM", input_layout::scan::M},   {"KeyN", input_layout::scan::N},
    {"KeyO", input_layout::scan::O},   {"KeyP", input_layout::scan::P},
    {"KeyQ", input_layout::scan::Q},   {"KeyR", input_layout::scan::R},
    {"KeyS", input_layout::scan::S},   {"KeyT", input_layout::scan::T},
    {"KeyU", input_layout::scan::U},   {"KeyV", input_layout::scan::V},
    {"KeyW", input_layout::scan::W},   {"KeyX", input_layout::scan::X},
    {"KeyY", input_layout::scan::Y},   {"KeyZ", input_layout::scan::Z},
    {"Digit1", input_layout::scan::DIGIT1}, {"Digit2", input_layout::scan::DIGIT2},
    {"Digit3", input_layout::scan::DIGIT3}, {"Digit4", input_layout::scan::DIGIT4},
    {"Digit5", input_layout::scan::DIGIT5}, {"Digit6", input_layout::scan::DIGIT6},
    {"Digit7", input_layout::scan::DIGIT7}, {"Digit8", input_layout::scan::DIGIT8},
    {"Digit9", input_layout::scan::DIGIT9}, {"Digit0", input_layout::scan::DIGIT0},
    {"Enter", input_layout::scan::RETURN}, {"Escape", input_layout::scan::ESCAPE},
    {"Backspace", input_layout::scan::BACKSPACE}, {"Tab", input_layout::scan::TAB},
    {"Space", input_layout::scan::SPACE},
    {"Minus", input_layout::scan::MINUS}, {"Equal", input_layout::scan::EQUALS},
    {"BracketLeft", input_layout::scan::LEFTBRACKET},
    {"BracketRight", input_layout::scan::RIGHTBRACKET},
    {"Backslash", input_layout::scan::BACKSLASH},
    {"Semicolon", input_layout::scan::SEMICOLON},
    {"Quote", input_layout::scan::APOSTROPHE},
    {"Backquote", input_layout::scan::GRAVE},
    {"Comma", input_layout::scan::COMMA}, {"Period", input_layout::scan::PERIOD},
    {"Slash", input_layout::scan::SLASH},
    {"CapsLock", input_layout::scan::CAPSLOCK},
    {"F1", input_layout::scan::F1},   {"F2", input_layout::scan::F2},
    {"F3", input_layout::scan::F3},   {"F4", input_layout::scan::F4},
    {"F5", input_layout::scan::F5},   {"F6", input_layout::scan::F6},
    {"F7", input_layout::scan::F7},   {"F8", input_layout::scan::F8},
    {"F9", input_layout::scan::F9},   {"F10", input_layout::scan::F10},
    {"F11", input_layout::scan::F11}, {"F12", input_layout::scan::F12},
    {"PrintScreen", input_layout::scan::PRINTSCREEN},
    {"ScrollLock", input_layout::scan::SCROLLLOCK},
    {"Pause", input_layout::scan::PAUSE},
    {"Insert", input_layout::scan::INSERT}, {"Home", input_layout::scan::HOME},
    {"PageUp", input_layout::scan::PAGEUP}, {"Delete", input_layout::scan::DEL},
    {"End", input_layout::scan::END}, {"PageDown", input_layout::scan::PAGEDOWN},
    {"ArrowRight", input_layout::scan::RIGHT},
    {"ArrowLeft", input_layout::scan::LEFT},
    {"ArrowDown", input_layout::scan::DOWN},
    {"ArrowUp", input_layout::scan::UP},
};

int DomCodeToScan(const char* code)
{
    if (!code || !code[0])
        return -1;
    for (const DomKey& k : kDomKeys)
        if (std::strcmp(code, k.code) == 0)
            return k.scan;
    return -1;
}

// Web-ввод: DOM keydown/keyup на canvas -> сканкоды -> ButtonDown.
// Геймпад на web вне шага 5c-8 (padState всегда нулевой).
class WebInput
{
public:
    void Init(const char* cartridgePath)
    {
        LoadLayoutForCartridge(cartridgePath, m_layout);
        emscripten_set_keydown_callback("#canvas", this, true, OnKeyDown);
        emscripten_set_keyup_callback("#canvas", this, true, OnKeyUp);
    }

    void Poll(bool down[input_layout::kButtonCount])
    {
        uint8_t padState[input_layout::kPadButtonCount] = {};
        for (int b = 0; b < input_layout::kButtonCount; ++b)
            down[b] = input_layout::ButtonDown(m_layout, b, m_keys, padState);
        OrTouchButtons(down);
    }

    static bool OnKeyDown(int type, const EmscriptenKeyboardEvent* e, void* ud)
    {
        (void)type;
        auto* self = static_cast<WebInput*>(ud);
        const int sc = DomCodeToScan(e->code);
        if (sc >= 0 && sc < 512)
            self->m_keys[sc] = 1;
        return sc >= 0; // preventDefault для маппированных клавиш
    }

    static bool OnKeyUp(int type, const EmscriptenKeyboardEvent* e, void* ud)
    {
        (void)type;
        auto* self = static_cast<WebInput*>(ud);
        const int sc = DomCodeToScan(e->code);
        if (sc >= 0 && sc < 512)
            self->m_keys[sc] = 0;
        return sc >= 0;
    }

private:
    uint8_t m_keys[512] = {};
    input_layout::ButtonLayout m_layout;
};

// Web-презентер: FrameBuffer ARGB8888 -> RGBA8888-буфер. Кадр на canvas
// вытаскивает EM_JS ts_frame_upload (putImageData) — без WebGL/glemu.
// CSS-масштабирование canvas с image-rendering: pixelated.
class WebPresenter
{
public:
    bool Init()
    {
        emscripten_set_canvas_element_size("canvas",
                                           FrameBuffer::kWidth,
                                           FrameBuffer::kHeight);
        return true;
    }

    void Present(const uint32_t* argb)
    {
        // ARGB8888 -> RGBA8888 (формат canvas 2D).
        const int n = FrameBuffer::kWidth * FrameBuffer::kHeight;
        for (int i = 0; i < n; ++i) {
            const uint32_t c = argb[i];
            m_rgba[i * 4 + 0] = uint8_t((c >> 16) & 0xFF);
            m_rgba[i * 4 + 1] = uint8_t((c >> 8) & 0xFF);
            m_rgba[i * 4 + 2] = uint8_t(c & 0xFF);
            m_rgba[i * 4 + 3] = uint8_t((c >> 24) & 0xFF);
        }
    }

    const uint8_t* Pixels() const { return m_rgba; }

private:
    uint8_t m_rgba[FrameBuffer::kWidth * FrameBuffer::kHeight * 4];
};

// Кадр на canvas: EM_JS-функция в scope модуля (имеет доступ к HEAPU8 —
// Module.HEAPU8 в minified-сборке не существует, а Module["preMainLoop"]
// emscripten вырезает при линке: 'preMainLoop' нет в INCOMING_MODULE_JS_API).
// Вызывается из WebFrame после каждого Present — кадр попадает на экран
// в той же rAF-итерации, в которой отрендерился.
EM_JS(void, ts_frame_upload, (const uint8_t* rgba), {
  var n = 320 * 200 * 4;
  if (!ts_frame_upload._src ||
      ts_frame_upload._src.buffer !== HEAPU8.buffer) {
    var cv = document.getElementById('canvas');
    if (!cv) return;
    ts_frame_upload._cv = cv;
    ts_frame_upload._g2 = cv.getContext('2d');
    ts_frame_upload._img = ts_frame_upload._g2.createImageData(320, 200);
    ts_frame_upload._src = new Uint8Array(HEAPU8.buffer, rgba, n);
  }
  ts_frame_upload._img.data.set(ts_frame_upload._src);
  ts_frame_upload._g2.putImageData(ts_frame_upload._img, 0, 0);
});

// Фиксированный шаг: rAF-кадр -> dt (clamp 0.25 с) -> до 8 шагов по 1/60.
struct WebLoop
{
    App app;
    WebPresenter presenter;
    WebInput input;
    double lastMs = -1.0;
    double accum = 0.0;
};

void WebFrame(void* userData)
{
    WebLoop* s = static_cast<WebLoop*>(userData);
    const double now = emscripten_get_now();
    if (s->lastMs < 0.0)
        s->lastMs = now;
    double dt = (now - s->lastMs) / 1000.0;
    s->lastMs = now;
    if (dt > 0.25)
        dt = 0.25; // вкладка была скрыта: мир не докручиваем
    s->accum += dt;

    bool down[input_layout::kButtonCount] = {};
    s->input.Poll(down);
    s->app.SetInput(down);

    const double kStep = 1.0 / 60.0;
    int steps = 0;
    while (s->accum >= kStep && steps < 8) {
        s->app.Tick(float(kStep));
        s->accum -= kStep;
        ++steps;
    }
    if (steps == 8)
        s->accum = 0.0; // медленный браузер: остаток отбрасываем

    s->app.Render();
    s->presenter.Present(s->app.Buffer().Data());
    ts_frame_upload(s->presenter.Pixels());
}

#endif // __EMSCRIPTEN__

} // namespace

#ifndef __EMSCRIPTEN__

int main(int argc, char** argv)
{
#ifdef _WIN32
    // UTF-8 в консоли, чтобы сообщения AngelScript читались корректно.
    SetConsoleOutputCP(65001);
#endif

    const char* cartridge = (argc > 1) ? argv[1] : "main.tsrc";

    SdlPresenter presenter;
    if (!presenter.Init("TasySole — AngelScript host"))
        return 1;

    // App: картридж (каталог или .tsol) + движок + буфер кадра. Ядро не
    // знает про окно и SDL.
    App app;
    if (!app.Start(cartridge)) {
        std::fprintf(stderr, "Cannot start cartridge: %s\n", cartridge);
        presenter.Shutdown();
        return 1;
    }

    // Шаг 6a: вывод звука (SDL queue mode). Ошибка — игра без звука.
    AudioDevice audio;
    audio.Init(app.Engine().Audio(), 48000);

    DesktopInput input;
    input.Init(cartridge);

    const int kFrameMs = 1000 / 60;              // целевой FPS = 60
    const float kDt = float(kFrameMs) / 1000.0f; // детерминированный шаг

    bool running = true;
    while (running) {
        if (!presenter.PollEvents())
            break; // SDL_QUIT

        const uint32_t frameStart = presenter.Now();

        // Ввод — снимок логических кнопок; ядро само ведёт фронты нажатий.
        bool down[input_layout::kButtonCount] = {};
        input.Poll(down);
        app.SetInput(down);

        // Скрипт двигает мир, C++ рисует кадр в FrameBuffer.
        app.Tick(kDt);
        audio.Pump(kDt);
        app.Render();

        presenter.Present(app.Buffer());

        // Frame limiting: SDL_Delay компенсирует только остаток времени кадра.
        const int elapsed = int(presenter.Now() - frameStart);
        if (elapsed < kFrameMs)
            SDL_Delay(kFrameMs - elapsed);
    }

    input.Shutdown();
    audio.Shutdown();
    app.Stop();
    presenter.Shutdown();
    return 0;
}

#elif TASYSOLE_USE_SDL

// Web-сборка на SDL2 (-sUSE_SDL=2): тот же SDL-слой, что и десктоп —
// SdlPresenter (SDL-окно на #canvas, 2D-блит), DOM-клавиатура + геймпад
// через emscripten-бэкенд SDL, звук через Web Audio (SDL_QueueAudio).
// Кадры тактируются requestAnimationFrame: без SDL_Delay — без -sASYNCIFY
// это busy-wait, который голодит rAF.
struct SdlWebLoop
{
    App app;
    SdlPresenter presenter;
    DesktopInput input;
    AudioDevice audio;
    double lastMs = -1.0;
    double accum = 0.0;
};

void SdlWebFrame(void* userData)
{
    SdlWebLoop* s = static_cast<SdlWebLoop*>(userData);
    if (!s->presenter.PollEvents())
        return; // SDL_QUIT: вкладка всё равно закрыта

    const double now = emscripten_get_now();
    if (s->lastMs < 0.0)
        s->lastMs = now;
    double dt = (now - s->lastMs) / 1000.0;
    s->lastMs = now;
    if (dt > 0.25)
        dt = 0.25; // вкладка была скрыта: мир не докручиваем
    s->accum += dt;

    bool down[input_layout::kButtonCount] = {};
    s->input.Poll(down);
    s->app.SetInput(down);

    const double kStep = 1.0 / 60.0;
    int steps = 0;
    while (s->accum >= kStep && steps < 8) {
        s->app.Tick(float(kStep));
        s->accum -= kStep;
        ++steps;
    }
    if (steps == 8)
        s->accum = 0.0; // медленный браузер: остаток отбрасываем

    s->app.Render();
    s->audio.Pump(float(dt));
    s->presenter.Present(s->app.Buffer());
}

int main(int argc, char** argv)
{
    const char* cartridge = (argc > 1) ? argv[1] : TASYSOLE_DEFAULT_CART;

    // App + backend живут в статике: main_loop_arg держит указатель.
    static SdlWebLoop loop;

    if (!loop.presenter.Init("TasySole — AngelScript host")) {
        std::fprintf(stderr, "Web: SDL init failed\n");
        return 1;
    }
    if (!loop.app.Start(cartridge)) {
        std::fprintf(stderr, "Cannot start cartridge: %s\n", cartridge);
        loop.presenter.Shutdown();
        return 1;
    }
    // Звук через Web Audio (SDL queue mode). Ошибка не фатальна: игра
    // работает без звука.
    loop.audio.Init(loop.app.Engine().Audio(), 48000);
    loop.input.Init(cartridge);

    emscripten_set_blur_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW,
                                nullptr, false, OnBlur);
    emscripten_set_focus_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW,
                                 nullptr, false, OnFocus);
    emscripten_set_visibilitychange_callback(nullptr, false, OnVisibility);

    // rAF-цикл: частота 0 = requestAnimationFrame.
    emscripten_set_main_loop_arg(SdlWebFrame, &loop, 0, false);
    return 0;
}

#else // __EMSCRIPTEN__ без SDL

int main(int argc, char** argv)
{
    const char* cartridge = (argc > 1) ? argv[1] : TASYSOLE_DEFAULT_CART;

    // App + backend живут в статике: main_loop_arg держит указатель.
    static WebLoop loop;

    if (!loop.presenter.Init()) {
        std::fprintf(stderr, "Web: canvas unavailable\n");
        return 1;
    }
    if (!loop.app.Start(cartridge)) {
        std::fprintf(stderr, "Cannot start cartridge: %s\n", cartridge);
        return 1;
    }
    loop.input.Init(cartridge);

    emscripten_set_blur_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW,
                                nullptr, false, OnBlur);
    emscripten_set_focus_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW,
                                 nullptr, false, OnFocus);
    emscripten_set_visibilitychange_callback(nullptr, false, OnVisibility);

    // rAF-цикл: частота 0 = requestAnimationFrame.
    emscripten_set_main_loop_arg(WebFrame, &loop, 0, false);
    return 0;
}

#endif // __EMSCRIPTEN__
