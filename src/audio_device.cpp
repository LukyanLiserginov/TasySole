// Шаг 6a: SDL2 queue mode (SDL_QueueAudio, callback == nullptr).
// Единственный слой, который трогает SDL. Ошибка инициализации не фатальна:
// Enabled() == false и игра работает без звука.

#include "audio_device.h"

#include <SDL.h>

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

bool AudioDevice::Init(AudioSystem& audio, int preferredRate)
{
    m_audio = &audio;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
    {
        std::fprintf(stderr, "[audio] SDL_InitSubSystem failed: %s\n",
                      SDL_GetError());
        return false;
    }
    SDL_AudioSpec want;
    std::memset(&want, 0, sizeof(want));
    want.freq = preferredRate;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 1024;
    want.callback = nullptr; // queue mode
    SDL_AudioSpec have;
    std::memset(&have, 0, sizeof(have));
    // device = "" -> устройство по умолчанию; iscapture = 0 (playback).
    const Uint32 dev = SDL_OpenAudioDevice(
        "", 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (dev == 0)
    {
        // Дефолтный endpoint может не открываться через waveOut-драйвер SDL
        // (например, системный дефолт — Bluetooth A2DP-гарнитура). Тогда
        // пробуем открыть перечисленные устройства по имени, по порядку.
        const char *defaultErr = SDL_GetError();
        const int n = SDL_GetNumAudioDevices(0);
        for (int i = 0; i < n && i < 8; ++i)
        {
            const char *name = SDL_GetAudioDeviceName(i, 0);
            if (!name)
                continue;
            std::memset(&have, 0, sizeof(have));
            const Uint32 d = SDL_OpenAudioDevice(
                name, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
            if (d == 0)
                continue;
            std::fprintf(stderr,
                        "[audio] default device unavailable (%s); using %s\n",
                        defaultErr, name);
            m_device = d;
            break;
        }
        if (m_device == 0)
        {
            std::fprintf(stderr,
                        "[audio] SDL_OpenAudioDevice failed: %s — no sound\n",
                        defaultErr);
            return false;
        }
    }
    else
    {
        m_device = dev;
    }
    m_rate = have.freq; // реальный rate устройства
    // Queue mode: старт воспроизведения сразу.
    SDL_PauseAudioDevice(m_device, 0);
    std::fprintf(stderr, "[audio] device opened at %d Hz\n", m_rate);
    return true;
}

void AudioDevice::Pump(float dt)
{
    if (!Enabled() || !m_audio)
        return;
    // Реальное время между вызовами, а не фиксированный dt скрипта: SDL
    // потребляет очередь в реальном времени, и при FPS ниже 60 (SDL_Delay
    // на Windows не гарантирует 16.7 мс) фиксированный dt сушил бы очередь
    // — тишина + щелчок при возобновлении = треск.
    const uint32_t now = SDL_GetTicks();
    double realDt;
    if (m_lastPumpMs == 0)
        realDt = static_cast<double>(dt);
    else
        realDt = static_cast<double>(now - m_lastPumpMs) / 1000.0;
    m_lastPumpMs = now;
    if (realDt <= 0.0)
        return;
    // Длительная пауза (окно свёрнуто): не вываливать больше, чем cap.
    if (realDt > 1.0)
        realDt = 1.0;
    m_frameAccum += realDt * static_cast<double>(m_rate);
    int frames = static_cast<int>(m_frameAccum);
    m_frameAccum -= static_cast<double>(frames);
    if (frames <= 0)
        return;
    // Очередь ограничена ~0.25 с (rate*2 байта/с * 0.25): пока она полна —
    // пропускаем рендер, чтобы не накапливать бесконечно.
    const size_t capBytes = static_cast<size_t>(
        static_cast<double>(m_rate) * 2.0 * 0.25);
    if (SDL_GetQueuedAudioSize(m_device) > capBytes)
    {
        m_frameAccum = 0.0;
        return;
    }
    std::vector<int16_t> pcm;
    m_audio->Render(frames, m_rate, pcm);
    SDL_QueueAudio(m_device, pcm.data(),
                   static_cast<int>(pcm.size() * sizeof(int16_t)));
}

void AudioDevice::Shutdown()
{
    if (m_device != 0)
    {
        SDL_PauseAudioDevice(m_device, 1);
        SDL_CloseAudioDevice(m_device);
        m_device = 0;
    }
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    m_audio = nullptr;
    m_rate = 0;
    m_frameAccum = 0.0;
    m_lastPumpMs = 0;
}
