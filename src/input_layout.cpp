#include "input_layout.h"

namespace input_layout {

namespace {

// Имена клавиш для input.cfg -> сканкоды (значения SDL2).
struct KeyDef { const char* name; int scan; };

const KeyDef kKeys[] = {
    {"Left",  scan::LEFT},  {"Right", scan::RIGHT},
    {"Up",    scan::UP},     {"Down",  scan::DOWN},
    {"A", scan::A}, {"B", scan::B}, {"C", scan::C}, {"D", scan::D},
    {"E", scan::E}, {"F", scan::F}, {"G", scan::G}, {"H", scan::H},
    {"I", scan::I}, {"J", scan::J}, {"K", scan::K}, {"L", scan::L},
    {"M", scan::M}, {"N", scan::N}, {"O", scan::O}, {"P", scan::P},
    {"Q", scan::Q}, {"R", scan::R}, {"S", scan::S}, {"T", scan::T},
    {"U", scan::U}, {"V", scan::V}, {"W", scan::W}, {"X", scan::X},
    {"Y", scan::Y}, {"Z", scan::Z},
    {"0", scan::DIGIT0}, {"1", scan::DIGIT1}, {"2", scan::DIGIT2},
    {"3", scan::DIGIT3}, {"4", scan::DIGIT4}, {"5", scan::DIGIT5},
    {"6", scan::DIGIT6}, {"7", scan::DIGIT7}, {"8", scan::DIGIT8},
    {"9", scan::DIGIT9},
    {"Enter", scan::RETURN}, {"Esc", scan::ESCAPE},
    {"Backspace", scan::BACKSPACE}, {"Tab", scan::TAB},
    {"Space", scan::SPACE},
    {"Minus", scan::MINUS}, {"Equals", scan::EQUALS},
    {"LeftBracket", scan::LEFTBRACKET}, {"RightBracket", scan::RIGHTBRACKET},
    {"Backslash", scan::BACKSLASH}, {"Semicolon", scan::SEMICOLON},
    {"Apostrophe", scan::APOSTROPHE}, {"Grave", scan::GRAVE},
    {"Comma", scan::COMMA}, {"Period", scan::PERIOD}, {"Slash", scan::SLASH},
    {"CapsLock", scan::CAPSLOCK},
    {"F1", scan::F1}, {"F2", scan::F2}, {"F3", scan::F3}, {"F4", scan::F4},
    {"F5", scan::F5}, {"F6", scan::F6}, {"F7", scan::F7}, {"F8", scan::F8},
    {"F9", scan::F9}, {"F10", scan::F10}, {"F11", scan::F11},
    {"F12", scan::F12},
    {"PrintScreen", scan::PRINTSCREEN}, {"ScrollLock", scan::SCROLLLOCK},
    {"Pause", scan::PAUSE}, {"Insert", scan::INSERT}, {"Home", scan::HOME},
    {"PageUp", scan::PAGEUP}, {"Delete", scan::DEL}, {"End", scan::END},
    {"PageDown", scan::PAGEDOWN}
};

// Имена логических кнопок (порядок = значения BTN_*).
const char* const kButtonNames[kButtonCount] = {
    "BTN_LEFT", "BTN_RIGHT", "BTN_UP", "BTN_DOWN",
    "BTN_A", "BTN_B", "BTN_START", "BTN_SELECT",
    "BTN_X", "BTN_Y", "BTN_L1", "BTN_R1"
};

// Регистронезависимое сравнение.
bool IEquals(const char* a, const std::string& b)
{
    size_t i = 0;
    while (a[i] != '\0' && i < b.size()) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z')
            ca = char(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = char(cb - 'A' + 'a');
        if (ca != cb)
            return false;
        ++i;
    }
    return a[i] == '\0' && i == b.size();
}

int FindKeyScan(const std::string& name)
{
    for (const auto& k : kKeys)
        if (IEquals(k.name, name))
            return k.scan;
    return -1;
}

int FindButton(const std::string& name)
{
    for (int i = 0; i < kButtonCount; ++i)
        if (IEquals(kButtonNames[i], name))
            return i;
    return -1;
}

std::string Trim(const std::string& s)
{
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t'))
        ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r'))
        --e;
    return s.substr(b, e - b);
}

// Одна строка input.cfg: "BTN_<имя> = <клавиши через запятую>".
void HandleLine(const std::string& line, ButtonLayout& out,
                std::vector<std::string>& warnings)
{
    if (line.empty() || line[0] == '#')
        return;
    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
        warnings.push_back("input.cfg: строка без '=' игнорируется: \"" +
                           line + "\"");
        return;
    }
    const std::string btnName = Trim(line.substr(0, eq));
    const int btn = FindButton(btnName);
    if (btn < 0) {
        warnings.push_back("input.cfg: неизвестная кнопка \"" + btnName +
                           "\" — строка игнорируется");
        return;
    }
    const std::string right = line.substr(eq + 1);
    std::vector<int> keys;
    for (size_t i = 0;; ++i) {
        const size_t comma = right.find(',', i);
        const std::string piece = (comma == std::string::npos)
            ? right.substr(i)
            : right.substr(i, comma - i);
        const std::string t = Trim(piece);
        if (!t.empty()) {
            const int sc = FindKeyScan(t);
            if (sc < 0)
                warnings.push_back("input.cfg: неизвестная клавиша \"" + t +
                                   "\" — игнорируется");
            else
                keys.push_back(sc);
        }
        if (comma == std::string::npos)
            break;
        i = comma + 1;
    }
    if (keys.empty()) {
        warnings.push_back("input.cfg: " + btnName + ": нет валидных клавиш —"
                           " дефолт сохранён");
        return;
    }
    out.keys[btn] = keys;
}

} // namespace

bool ButtonDown(const ButtonLayout& layout, int btn,
                const uint8_t* keyState, const uint8_t* padState)
{
    if (btn < 0 || btn >= kButtonCount)
        return false;
    if (keyState)
        for (int sc : layout.keys[btn])
            if (sc >= 0 && sc < 512 && keyState[sc] != 0)
                return true;
    if (padState)
        for (int b : layout.padButtons[btn])
            if (b >= 0 && b < kPadButtonCount && padState[b] != 0)
                return true;
    return false;
}

ButtonLayout DefaultLayout()
{
    ButtonLayout l;
    // Направления: стрелки + WASD.
    l.keys[0] = {scan::LEFT,  scan::A};       // BTN_LEFT
    l.keys[1] = {scan::RIGHT, scan::D};       // BTN_RIGHT
    l.keys[2] = {scan::UP,    scan::W};       // BTN_UP
    l.keys[3] = {scan::DOWN,  scan::S};       // BTN_DOWN
    // Лицевые кнопки: Z = A, X = B, C = X, V = Y, Q = L1, E = R1.
    l.keys[4]  = {scan::Z};                   // BTN_A
    l.keys[5]  = {scan::X};                   // BTN_B
    l.keys[6]  = {scan::RETURN};              // BTN_START
    l.keys[7]  = {scan::TAB, scan::ESCAPE};   // BTN_SELECT
    l.keys[8]  = {scan::C};                   // BTN_X
    l.keys[9]  = {scan::V};                   // BTN_Y
    l.keys[10] = {scan::Q};                   // BTN_L1
    l.keys[11] = {scan::E};                   // BTN_R1
    // Геймпад — стандартная SDL_GameController.
    l.padButtons[0]  = {pad::DPAD_LEFT};      // BTN_LEFT
    l.padButtons[1]  = {pad::DPAD_RIGHT};     // BTN_RIGHT
    l.padButtons[2]  = {pad::DPAD_UP};        // BTN_UP
    l.padButtons[3]  = {pad::DPAD_DOWN};      // BTN_DOWN
    l.padButtons[4]  = {pad::A};              // BTN_A
    l.padButtons[5]  = {pad::B};              // BTN_B
    l.padButtons[6]  = {pad::START};          // BTN_START
    l.padButtons[7]  = {pad::GUIDE};          // BTN_SELECT
    l.padButtons[8]  = {pad::X};              // BTN_X
    l.padButtons[9]  = {pad::Y};              // BTN_Y
    l.padButtons[10] = {pad::LEFTSHOULDER};   // BTN_L1
    l.padButtons[11] = {pad::RIGHTSHOULDER};  // BTN_R1
    return l;
}

void ParseInputConfig(const char* text, ButtonLayout& out,
                      std::vector<std::string>& warnings)
{
    out = DefaultLayout();
    if (!text)
        return;
    // BOM (UTF-8) в начале файла.
    const char* p = text;
    if (p[0] == '\xEF' && p[1] == '\xBB' && p[2] == '\xBF')
        p += 3;
    std::string line;
    for (const char* c = p; *c; ++c) {
        if (*c == '\n') {
            HandleLine(Trim(line), out, warnings);
            line.clear();
        } else {
            line += *c;
        }
    }
    HandleLine(Trim(line), out, warnings);
}

} // namespace input_layout
