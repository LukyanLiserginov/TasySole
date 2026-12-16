#pragma once

// Логический ввод (TDD §4): ButtonEdge — «нажатие» как фронт (rising edge)
// кнопки. Без SDL: хост снимает состояние кнопок в начале кадра и передаёт
// сюда bool; класс только отслеживает переход false -> true.
class ButtonEdge
{
public:
    // Возвращает true только в кадре, когда кнопка перешла из
    // ненажатого в нажатый. Удержание кнопки повторного нажатия не даёт.
    bool Update(bool down)
    {
        const bool pressed = down && !m_prev;
        m_prev = down;
        return pressed;
    }

    // Сброс состояния (Shutdown/новый картридж): следующее down — нажатие.
    void Reset() { m_prev = false; }

private:
    bool m_prev = false;
};
