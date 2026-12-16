#pragma once

#include <cstdint>

#include "audio.h"

// ---------------------------------------------------------------------------
// Шаг 6a: вывод звука через SDL2 queue mode (SDL_QueueAudio, без callback) —
// единственный аудио-слой, который трогает SDL (TDD §9). Ошибки не фатальны:
// Enabled() == false и игра работает без звука.
// ---------------------------------------------------------------------------

class AudioDevice
{
public:
    // Открывает устройство в queue mode с preferredRate (SDL может выбрать
    // другой rate — ALLOW_FREQUENCY_CHANGE); используется реальный rate.
    bool Init(AudioSystem& audio, int preferredRate = 48000);
    // Рендерит сэмплы за реально прошедшее время (между вызовами) микшером
    // и кладёт их в очередь; рендер пропускается, пока в очереди > ~0.25 с.
    // dt используется только в первом вызове (пока нет предыдущего тайм-
    // стемпа). Важно: при FPS ниже 60 фиксированный dt сушил бы очередь
    // (SDL потребляет в реальном времени) — отсюда трески.
    void Pump(float dt);
    void Shutdown();
    int SampleRate() const { return m_rate; }
    bool Enabled() const { return m_device != 0; }

private:
    AudioSystem* m_audio = nullptr;
    uint32_t m_device = 0;
    int m_rate = 0;
    double m_frameAccum = 0.0; // накопленные дробные сэмплы
    uint32_t m_lastPumpMs = 0; // SDL_GetTicks() последнего Pump (0 = не было)
};
