#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Шаг 5c-6b: desktop-раскладка логических кнопок (BTN_* 0..11).
//
// Чистый модуль без SDL: раскладка = для каждой логической кнопки список
// «источников» — сканкоды клавиатуры и кнопки геймпада. Целые — значения
// backend'а (сегодня SDL2: SDL_SCANCODE_*, SDL_CONTROLLER_BUTTON_* — стабильные
// ABI-значения; engine.cpp сверяет их со значениями SDL через static_assert).
// Backend (engine.cpp) читает состояние клавиатуры/геймпада в массивы и
// вызывает ButtonDown; libretro-backend использует те же структуры со
// своими значениями (RETRO_DEVICE_ID_JOYPAD_*).

namespace input_layout
{

// Количество логических кнопок (TDD §8.2): A/B/X/Y/L1/R1/Start/Select +
// 4 направления.
constexpr int kButtonCount = 12;

// Кнопок геймпада (SDL_GameControllerButton: A..TOUCHPAD, MAX = 21).
constexpr int kPadButtonCount = 21;

// Сканкоды клавиатуры (значения SDL2; engine.cpp сверяет их со
// SDL_SCANCODE_* через static_assert).
namespace scan
{
    constexpr int UNKNOWN = 0;
    constexpr int A = 4, B = 5, C = 6, D = 7, E = 8, F = 9, G = 10, H = 11,
                  I = 12, J = 13, K = 14, L = 15, M = 16, N = 17, O = 18,
                  P = 19, Q = 20, R = 21, S = 22, T = 23, U = 24, V = 25,
                  W = 26, X = 27, Y = 28, Z = 29;
    constexpr int DIGIT1 = 30, DIGIT2 = 31, DIGIT3 = 32, DIGIT4 = 33,
                   DIGIT5 = 34, DIGIT6 = 35, DIGIT7 = 36, DIGIT8 = 37,
                   DIGIT9 = 38, DIGIT0 = 39;
    constexpr int RETURN = 40, ESCAPE = 41, BACKSPACE = 42, TAB = 43,
                   SPACE = 44;
    constexpr int MINUS = 45, EQUALS = 46, LEFTBRACKET = 47,
                   RIGHTBRACKET = 48, BACKSLASH = 49, SEMICOLON = 51,
                   APOSTROPHE = 52, GRAVE = 53, COMMA = 54, PERIOD = 55,
                   SLASH = 56;
    constexpr int CAPSLOCK = 57;
    constexpr int F1 = 58, F2 = 59, F3 = 60, F4 = 61, F5 = 62, F6 = 63,
                   F7 = 64, F8 = 65, F9 = 66, F10 = 67, F11 = 68, F12 = 69;
    constexpr int PRINTSCREEN = 70, SCROLLLOCK = 71, PAUSE = 72,
                   INSERT = 73, HOME = 74, PAGEUP = 75, DEL = 76,
                   END = 77, PAGEDOWN = 78;
    constexpr int RIGHT = 79, LEFT = 80, DOWN = 81, UP = 82;
}

// Кнопки геймпада (значения SDL_GameControllerButton).
namespace pad
{
    constexpr int A = 0, B = 1, X = 2, Y = 3, BACK = 4, GUIDE = 5,
                   START = 6, LEFTSTICK = 7, RIGHTSTICK = 8,
                   LEFTSHOULDER = 9, RIGHTSHOULDER = 10,
                   DPAD_UP = 11, DPAD_DOWN = 12, DPAD_LEFT = 13,
                   DPAD_RIGHT = 14;
}

struct ButtonLayout
{
    // Сканкоды клавиатуры, назначенные кнопке (нажатие любого = нажата).
    std::vector<int> keys[kButtonCount];
    // Кнопки геймпада, назначенные кнопке (нажатие любой = нажата).
    std::vector<int> padButtons[kButtonCount];
};

// OR по всем источникам: кнопка нажата, если нажат любой из её сканкодов
// или кнопок геймпада. keyState — массив [512] (сканкод -> down);
// padState — массив [kPadButtonCount] (кнопка геймпада -> down).
bool ButtonDown(const ButtonLayout& layout, int btn,
                const uint8_t* keyState, const uint8_t* padState);

// Дефолтная desktop-раскладка: стрелки/WASD — направления, Z = A, X = B,
// C = X, V = Y, Q = L1, E = R1, Enter = Start, Tab/Esc = Select;
// геймпад — стандартная SDL_GameController (A/B/X/Y/LB/RB/Start/Guide + dpad).
ButtonLayout DefaultLayout();

// Парсер input.cfg (рядом с картриджем): строки
// "BTN_<имя> = <клавиши через запятую>". Чистая функция без SDL:
// стартует с DefaultLayout() и применяет валидные строки. Неизвестная
// клавиша/кнопка — warning в `warnings`, остальные строки применяются.
// Имена регистронезависимы; комментарии начинаются с '#'; пустые строки
// игнорируются. Строка без ни одной валидной клавиши оставляет дефолт
// для этой кнопки (warning).
void ParseInputConfig(const char* text, ButtonLayout& out,
                      std::vector<std::string>& warnings);

} // namespace input_layout
