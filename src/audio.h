#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "music.h"

// ---------------------------------------------------------------------------
// Шаг 6a: процедурный звук БЕЗ SDL и без I/O (TDD §9): синтез, банк
// сэмплов, микшер, музыка. Внутренний формат — PCM 22050 Гц, 16-bit,
// моно. SDL-вывод — отдельный слой src/audio_device.{h,cpp} (queue mode).
//
// Render вызывается только из главного потока (SDL queue mode) —
// блокировки не нужны. Ошибки не фатальны: скрипт получает 0/false и игра
// работает без звука.
//
// Лимиты: 8 SFX-каналов, 1 музыкальный трек, 8 под-треков, <= 256 шагов,
// <= 8 песен, <= 32 инструмента, <= 64 сэмплов, банк <= 1 МБ PCM, все
// песни <= 8 МБ PCM. Шум — фиксированный xorshift (детерминизм тестов).
// ---------------------------------------------------------------------------

enum AudioWave
{
    WAVE_SQUARE = 0,
    WAVE_TRIANGLE = 1,
    WAVE_SAW = 2,
    WAVE_SINE = 3,
    WAVE_NOISE = 4
};

class AudioSystem
{
public:
    static constexpr int kInternalRate = 22050;
    static constexpr int kMaxInstruments = 32;
    static constexpr int kMaxSamples = 64;
    static constexpr int kMaxChannels = 8;
    static constexpr size_t kMaxBankBytes = 1 * 1024 * 1024;  // банк <= 1 МБ
    static constexpr size_t kMaxMusicBytes = 8 * 1024 * 1024; // все песни <= 8 МБ

    AudioSystem() { Reset(); }

    // Полный сброс (инструменты, сэмплы, каналы, музыка).
    void Reset();

    // Библиотека песен из __music__ (ставится до PlayMusic).
    void SetSongs(SongLibrary library);
    // Запуск песни по имени; false — неизвестная песня (текущая не
    // меняется). Повтор того же имени — рестарт с начала. Рендер ленивый
    // (при первом запуске) и кэшируется; loop зацикливает.
    bool PlayMusic(const std::string& name);
    void StopMusic();
    // Темп 30..300 (clamp): пере-рендерит текущую песню; override действует
    // для всех последующих песен, пока не сброшен Reset().
    void SetMusicTempo(float bpm);
    void SetMasterVolume(float v); // 0..1
    float MasterVolume() const;
    // Громкости по каналам (0..1): музыка и SFX отдельно от master.
    void SetMusicVolume(float v);
    float MusicVolume() const;
    void SetSfxVolume(float v);
    float SfxVolume() const;
    bool IsMusicPlaying() const;
    size_t MusicBufferSamples() const; // внутренняя PCM-длина текущей песни
    const char* LastError() const;     // последняя причина отказа ("" — нет)

    // SFX: инструменты и сэмплы (рендер в банк один раз).
    // wave — WAVE_*; a/d/r — 0..2 с, s — 0..1 (clamp'ятся).
    int Instrument(int wave, float a, float d, float s, float r); // 1..32
    // midiNote 12..119, seconds clamp 0.01..2.0; длина = max(seconds,
    // a+d+r+0.01). 0 — ошибка/лимит.
    int Note(int instrument, int midiNote, float seconds);        // 1..64
    // f0/f1 20..12000 Гц: экспоненциальный свип + спад; детерминированный
    // шум (seed сбрасывается на каждый рендер).
    int Hit(int wave, float freqStart, float freqEnd, float seconds); // 1..64
    // 8 каналов: свободный, иначе вытесняется самый старый; неизвестный
    // id игнорируется.
    void PlaySound(int sampleId);

    // Диагностика (тесты): длина сэмпла во внутренних сэмплах (0 — нет),
    // занято байт в банке.
    int SampleLength(int sampleId) const;
    size_t BankBytes() const { return m_bankBytes; }

    // Рендер ровно `frames` сэмплов при outRate Гц: линейная интерполяция
    // с дробным курсором из внутреннего 22050 Гц.
    void Render(int frames, int outRate, std::vector<int16_t>& out);

private:
    struct InstrumentDef
    {
        int wave = WAVE_NOISE;
        float a = 0.0f, d = 0.0f, s = 0.0f, r = 0.0f;
    };

    struct Channel
    {
        int sampleId = -1;
        double pos = 0.0;    // дробная позиция внутри сэмпла (внутр. сэмплы)
        double start = 0.0;  // глобальное время старта (внутр. сэмплы)
        bool active = false;
    };

    // Синтез песни в PCM 22050 (bpm — эффективный темп). false + LastError
    // при превышении лимита памяти.
    bool RenderSong(const Song& song, int bpm, std::vector<int16_t>& out);
    void RenderTone(std::vector<float>& buf, int start, int wave,
                    double freq, double dur, float amp);
    void RenderDrum(std::vector<float>& buf, int start, char drum);

    std::vector<InstrumentDef> m_instruments;      // индекс = id - 1
    std::vector<std::vector<int16_t>> m_samples;    // индекс = id - 1
    size_t m_bankBytes = 0;
    std::vector<Channel> m_channels;               // kMaxChannels
    double m_totalRendered = 0.0;                  // внутр. сэмплы, выданы

    SongLibrary m_songs;
    std::string m_musicName;
    const std::vector<int16_t>* m_musicPcm = nullptr; // указывает на кэш
    bool m_musicLoop = false;
    bool m_musicPlaying = false;
    double m_musicPos = 0.0;          // дробная позиция в m_musicPcm
    int m_tempoOverride = 0;          // 0 = bpm песни из заголовка

    std::string m_cacheName;
    int m_cacheBpm = 0;
    std::vector<int16_t> m_cachePcm;  // кэш одной песни (имя+темп)

    float m_master = 0.8f;
    float m_musicVol = 0.55f;
    float m_sfxVol = 0.9f;
    std::string m_lastError;
};
