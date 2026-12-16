// Headless-тест логического ввода (input.h, input_layout.h, TDD §4, §8.2).
//
// ButtonEdge: «нажатие» = rising edge (переход false -> true). Удержание
// кнопки повторного нажатия не даёт; после отпускания и нового нажатия —
// новый фронт. Reset() обнуляет состояние.
//
// input_layout (шаг 5c-6b): раскладка 12 логических кнопок (BTN_* 0..11)
// — клавиатура + геймпад, OR по источникам; дефолтная desktop-раскладка
// и парсер input.cfg. Чистый модуль без SDL.
//
// Сборка через CMake: цель test_input (без SDL/AngelScript).
// Запуск: ctest -C Release  (или напрямую test_input.exe)

#include "input.h"
#include "input_layout.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool ok, const char* what)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failures;
}

// Равенство списков сканкодов/кнопок.
bool Same(const std::vector<int>& a, const std::vector<int>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i] != b[i])
            return false;
    return true;
}

} // namespace

int main()
{
    using namespace input_layout;

    // --- 1. Идл: кнопка не нажата — фронтов нет.
    {
        ButtonEdge e;
        Check(e.Update(false) == false, "idle: no press");
        Check(e.Update(false) == false, "idle twice: still no press");
    }

    // --- 2. Одно нажатие: первый кадр down -> pressed, удержание -> нет.
    {
        ButtonEdge e;
        Check(e.Update(true) == true, "press: rising edge on first down");
        Check(e.Update(true) == false, "hold frame 2: no repeat");
        Check(e.Update(true) == false, "hold frame 3: no repeat");
    }

    // --- 3. Отпускание и повторное нажатие.
    {
        ButtonEdge e;
        e.Update(true);   // нажали
        Check(e.Update(false) == false, "release: no press");
        Check(e.Update(false) == false, "released twice: no press");
        Check(e.Update(true) == true, "re-press: rising edge again");
        Check(e.Update(true) == false, "hold after re-press: no repeat");
    }

    // --- 4. Reset: после сброса следующее down — нажатие.
    {
        ButtonEdge e;
        e.Update(true);   // удерживаем
        e.Update(true);
        e.Reset();
        Check(e.Update(true) == true, "after Reset: next down is a press");
        e.Reset();
        Check(e.Update(false) == false, "Reset while up: no press");
        Check(e.Update(true) == true, "down after idle Reset: press");
    }

    // --- 5. Несколько кнопок независимо (массив как в хосте, 12 кнопок).
    {
        ButtonEdge edges[kButtonCount];
        edges[0].Update(true);  // BTN_LEFT нажат
        edges[1].Update(false);
        Check(edges[0].Update(true) == false, "btn0 hold: no repeat");
        Check(edges[1].Update(true) == true, "btn1 first down: press");
        edges[0].Update(false);
        Check(edges[0].Update(true) == true, "btn0 re-press after release");
        Check(edges[11].Update(false) == false, "btn11 never pressed: no press");
    }

    // --- 6. Дефолтная раскладка: содержимое (TDD §8.2).
    {
        const ButtonLayout l = DefaultLayout();
        Check(Same(l.keys[0], {scan::LEFT, scan::A}),   "default BTN_LEFT: Left+A");
        Check(Same(l.keys[1], {scan::RIGHT, scan::D}),   "default BTN_RIGHT: Right+D");
        Check(Same(l.keys[2], {scan::UP, scan::W}),      "default BTN_UP: Up+W");
        Check(Same(l.keys[3], {scan::DOWN, scan::S}),    "default BTN_DOWN: Down+S");
        Check(Same(l.keys[4], {scan::Z}),               "default BTN_A: Z");
        Check(Same(l.keys[5], {scan::X}),               "default BTN_B: X");
        Check(Same(l.keys[6], {scan::RETURN}),          "default BTN_START: Enter");
        Check(Same(l.keys[7], {scan::TAB, scan::ESCAPE}),"default BTN_SELECT: Tab+Esc");
        Check(Same(l.keys[8], {scan::C}),               "default BTN_X: C");
        Check(Same(l.keys[9], {scan::V}),               "default BTN_Y: V");
        Check(Same(l.keys[10], {scan::Q}),              "default BTN_L1: Q");
        Check(Same(l.keys[11], {scan::E}),              "default BTN_R1: E");
        Check(Same(l.padButtons[0], {pad::DPAD_LEFT}),   "default pad BTN_LEFT: dpad-left");
        Check(Same(l.padButtons[1], {pad::DPAD_RIGHT}),  "default pad BTN_RIGHT: dpad-right");
        Check(Same(l.padButtons[2], {pad::DPAD_UP}),     "default pad BTN_UP: dpad-up");
        Check(Same(l.padButtons[3], {pad::DPAD_DOWN}),   "default pad BTN_DOWN: dpad-down");
        Check(Same(l.padButtons[4], {pad::A}),           "default pad BTN_A: A");
        Check(Same(l.padButtons[5], {pad::B}),           "default pad BTN_B: B");
        Check(Same(l.padButtons[6], {pad::START}),       "default pad BTN_START: Start");
        Check(Same(l.padButtons[7], {pad::GUIDE}),       "default pad BTN_SELECT: Guide");
        Check(Same(l.padButtons[8], {pad::X}),           "default pad BTN_X: X");
        Check(Same(l.padButtons[9], {pad::Y}),           "default pad BTN_Y: Y");
        Check(Same(l.padButtons[10], {pad::LEFTSHOULDER}),"default pad BTN_L1: LB");
        Check(Same(l.padButtons[11], {pad::RIGHTSHOULDER}),"default pad BTN_R1: RB");
    }

    // --- 7. OR между клавиатурой и геймпадом.
    {
        const ButtonLayout l = DefaultLayout();
        uint8_t keys[512] = {};
        uint8_t pads[kPadButtonCount] = {};

        // Клавиатура: любой назначенный сканкод.
        keys[scan::W] = 1;
        Check(ButtonDown(l, 2, keys, pads), "OR: keyboard (W -> BTN_UP)");
        keys[scan::W] = 0;
        Check(!ButtonDown(l, 2, keys, pads), "OR: nothing down");

        // Геймпад: любая назначенная кнопка.
        pads[pad::DPAD_UP] = 1;
        Check(ButtonDown(l, 2, keys, pads), "OR: gamepad (dpad-up -> BTN_UP)");
        pads[pad::DPAD_UP] = 0;
        Check(!ButtonDown(l, 2, keys, pads), "OR: released");

        // Оба источника сразу.
        keys[scan::W] = 1;
        pads[pad::DPAD_UP] = 1;
        Check(ButtonDown(l, 2, keys, pads), "OR: keyboard + gamepad");

        // неназначенные источники не считаются.
        for (size_t i = 0; i < sizeof(keys); ++i) keys[i] = 0;
        for (int i = 0; i < kPadButtonCount; ++i) pads[i] = 0;
        keys[scan::B] = 1;
        pads[pad::A] = 1;
        Check(!ButtonDown(l, 2, keys, pads), "OR: unassigned sources don't count");

        // Вне диапазона — false.
        Check(!ButtonDown(l, -1, keys, pads), "OR: btn -1");
        Check(!ButtonDown(l, kButtonCount, keys, pads), "OR: btn 12");
    }

    // --- 8. Фронты нажатий по 12 кнопкам (как в хосте: снимок -> Update).
    {
        const ButtonLayout l = DefaultLayout();
        ButtonEdge edges[kButtonCount];
        uint8_t keys[512] = {};
        uint8_t pads[kPadButtonCount] = {};

        bool pressed[kButtonCount] = {};
        // Нажатие через клавиатуру: Z -> BTN_A.
        keys[scan::Z] = 1;
        for (int i = 0; i < kButtonCount; ++i)
            pressed[i] = edges[i].Update(ButtonDown(l, i, keys, pads));
        Check(pressed[4], "edge: Z -> BTN_A press");
        Check(!pressed[0], "edge: others not pressed");
        for (int i = 0; i < kButtonCount; ++i)
            pressed[i] = edges[i].Update(ButtonDown(l, i, keys, pads));
        Check(!pressed[4], "edge: hold — no repeat");

        // Отпускание клавиатуры, нажатие через геймпад: pad A -> BTN_A.
        keys[scan::Z] = 0;
        for (int i = 0; i < kButtonCount; ++i)
            pressed[i] = edges[i].Update(ButtonDown(l, i, keys, pads));
        Check(!pressed[4], "edge: release — no press");
        pads[pad::A] = 1;
        for (int i = 0; i < kButtonCount; ++i)
            pressed[i] = edges[i].Update(ButtonDown(l, i, keys, pads));
        Check(pressed[4], "edge: gamepad press after keyboard release");
        Check(!pressed[0], "edge: other buttons untouched");
    }

    // --- 9. Парсер input.cfg.
    {
        ButtonLayout l;
        std::vector<std::string> w;

        // Пустой текст — дефолт.
        ParseInputConfig("", l, w);
        Check(Same(l.keys[4], {scan::Z}), "cfg: empty -> default");
        Check(w.empty(), "cfg: empty -> no warnings");

        // Переопределение одной кнопки; остальные — дефолт.
        w.clear();
        ParseInputConfig("BTN_A = Q, W\n", l, w);
        Check(Same(l.keys[4], {scan::Q, scan::W}), "cfg: BTN_A = Q, W");
        Check(Same(l.keys[5], {scan::X}), "cfg: other buttons unchanged");
        Check(w.empty(), "cfg: no warnings");

        // Имена регистронезависимы.
        w.clear();
        ParseInputConfig("btn_start = space\n", l, w);
        Check(Same(l.keys[6], {scan::SPACE}), "cfg: case-insensitive");
        Check(w.empty(), "cfg: no warnings");

        // Неизвестная клавиша — warning, остальные в строке применяются.
        w.clear();
        ParseInputConfig("BTN_X = C, F13\n", l, w);
        Check(Same(l.keys[8], {scan::C}), "cfg: unknown key ignored, C applied");
        Check(w.size() == 1, "cfg: one warning for unknown key");

        // Неизвестная кнопка — строка игнорируется.
        w.clear();
        ParseInputConfig("BTN_C = Z\n", l, w);
        Check(w.size() == 1, "cfg: warning for unknown button");

        // Строка без ни одной валидной клавиши — дефолт сохранён.
        w.clear();
        ParseInputConfig("BTN_B = F13\n", l, w);
        Check(Same(l.keys[5], {scan::X}), "cfg: no valid keys -> default kept");
        Check(w.size() == 2, "cfg: warnings (unknown key + default kept)");

        // BOM, CRLF, комментарии, пустые строки.
        w.clear();
        ParseInputConfig("\xEF\xBB\xBF# comment\r\n\r\nBTN_R1 = F9\r\n", l, w);
        Check(Same(l.keys[11], {scan::F9}), "cfg: BOM/CRLF/comments");
        Check(w.empty(), "cfg: no warnings");
    }

    if (g_failures > 0)
    {
        std::printf("test_input: %d FAILURES\n", g_failures);
        return 1;
    }
    std::printf("test_input: all tests passed\n");
    return 0;
}
