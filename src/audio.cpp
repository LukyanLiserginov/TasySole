// Шаг 6a: процедурный звук БЕЗ SDL и без I/O (TDD §9).
// PCM 22050 Гц, 16-bit, моно; микшер: 8 SFX-каналов + 1 музыкальный трек.
// Шум — фиксированный xorshift32 с seed, сбрасываемым на каждый рендер
// (одинаковые вызовы дают одинаковый PCM — детерминизм тестов).
// Render вызывается только из главного потока — блокировок нет.

#include "audio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{

constexpr double kPi = 3.14159265358979323846;

// Детерминированный шум (xorshift32): seed задаётся на каждый рендер.
struct XorShift
{
    uint32_t s;
    explicit XorShift(uint32_t seed) : s(seed != 0 ? seed : 1u) {}
    uint32_t Next()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    // [-1, +1)
    double Value()
    {
        return (static_cast<double>(Next()) / 4294967296.0) * 2.0 - 1.0;
    }
};

float ClampF(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

double ClampD(double v, double lo, double hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

int16_t Saturate(float v)
{
    const float c = ClampF(v, -1.0f, 1.0f);
    return static_cast<int16_t>(c * 32767.0f);
}

// Громкость волн (коэффициент пика): sq, tri, saw, sin — в порядке
// enum AudioWave (WAVE_SQUARE..WAVE_SINE).
const double WAVE_GAIN[4] = { 0.5, 1.73, 0.45, 0.71 };

// Форма волны по фазе в долях периода: базовый пик ±1, умноженный на
// WAVE_GAIN[wave]. Noise (drums) не нормируется: его громкость задаётся
// отдельно (amp + exp-затухание).
double WaveSample(int wave, double phase)
{
    const double x = phase - std::floor(phase);
    switch (wave)
    {
    case WAVE_SQUARE:
        return (x < 0.5 ? 1.0 : -1.0) * WAVE_GAIN[WAVE_SQUARE];
    case WAVE_TRIANGLE:
        return (4.0 * std::abs(x - 0.5) - 1.0) * WAVE_GAIN[WAVE_TRIANGLE];
    case WAVE_SAW:
        return (2.0 * x - 1.0) * WAVE_GAIN[WAVE_SAW];
    case WAVE_SINE:
        return std::sin(2.0 * kPi * x) * WAVE_GAIN[WAVE_SINE];
    default:
        return 0.0;
    }
}

// Частота MIDI-ноты: C4 = 60 = 261.63 Гц.
double MidiFreq(int midi)
{
    return 440.0 * std::pow(2.0, (midi - 69) / 12.0);
}

} // namespace

void AudioSystem::Reset()
{
    m_instruments.clear();
    m_samples.clear();
    m_bankBytes = 0;
    m_channels.assign(kMaxChannels, Channel{});
    m_totalRendered = 0.0;
    m_songs = SongLibrary{};
    m_musicName.clear();
    m_musicPcm = nullptr;
    m_musicLoop = false;
    m_musicPlaying = false;
    m_musicPos = 0.0;
    m_tempoOverride = 0;
    m_cacheName.clear();
    m_cacheBpm = 0;
    m_cachePcm.clear();
    m_master = 0.8f;
    m_musicVol = 0.55f;
    m_sfxVol = 0.9f;
    m_lastError.clear();
}

void AudioSystem::SetSongs(SongLibrary library)
{
    m_songs = std::move(library);
    StopMusic();
    m_cacheName.clear();
    m_cacheBpm = 0;
    m_cachePcm.clear();
}

bool AudioSystem::PlayMusic(const std::string& name)
{
    const Song* song = m_songs.Find(name);
    if (!song)
    {
        m_lastError = "unknown song '" + name + "'";
        return false;
    }
    const int bpm = m_tempoOverride != 0 ? m_tempoOverride : song->bpm;
    // Повтор того же имени — рестарт с начала.
    if (m_musicName == name && m_musicPlaying)
    {
        m_musicPos = 0.0;
        return true;
    }
    // Ленивый рендер + кэш (ключ: имя+темп).
    if (m_cacheName != name || m_cacheBpm != bpm)
    {
        std::vector<int16_t> pcm;
        if (!RenderSong(*song, bpm, pcm))
            return false; // LastError заполнен
        m_cacheName = name;
        m_cacheBpm = bpm;
        m_cachePcm = std::move(pcm);
    }
    m_musicName = name;
    m_musicLoop = song->loop;
    m_musicPcm = &m_cachePcm;
    m_musicPos = 0.0;
    m_musicPlaying = true;
    m_lastError.clear();
    return true;
}

void AudioSystem::StopMusic()
{
    m_musicPlaying = false;
    m_musicPcm = nullptr;
    m_musicName.clear();
    m_musicPos = 0.0;
}

void AudioSystem::SetMusicTempo(float bpm)
{
    m_tempoOverride = static_cast<int>(ClampD(bpm, 30.0, 300.0));
    // Пере-рендер текущей песни при новом темпе.
    if (m_musicPlaying && !m_musicName.empty())
    {
        const Song* song = m_songs.Find(m_musicName);
        if (song)
        {
            std::vector<int16_t> pcm;
            if (RenderSong(*song, m_tempoOverride, pcm))
            {
                m_cacheName = m_musicName;
                m_cacheBpm = m_tempoOverride;
                m_cachePcm = std::move(pcm);
                m_musicPcm = &m_cachePcm;
            }
            else
            {
                StopMusic();
            }
        }
        else
        {
            StopMusic();
        }
    }
}

void AudioSystem::SetMasterVolume(float v)
{
    m_master = ClampF(v, 0.0f, 1.0f);
}

float AudioSystem::MasterVolume() const
{
    return m_master;
}

void AudioSystem::SetMusicVolume(float v)
{
    m_musicVol = ClampF(v, 0.0f, 1.0f);
}

float AudioSystem::MusicVolume() const
{
    return m_musicVol;
}

void AudioSystem::SetSfxVolume(float v)
{
    m_sfxVol = ClampF(v, 0.0f, 1.0f);
}

float AudioSystem::SfxVolume() const
{
    return m_sfxVol;
}

bool AudioSystem::IsMusicPlaying() const
{
    return m_musicPlaying;
}

size_t AudioSystem::MusicBufferSamples() const
{
    return m_musicPcm ? m_musicPcm->size() : 0;
}

const char* AudioSystem::LastError() const
{
    return m_lastError.c_str();
}

int AudioSystem::Instrument(int wave, float a, float d, float s, float r)
{
    if (wave < WAVE_SQUARE || wave > WAVE_NOISE)
        return 0;
    if (static_cast<int>(m_instruments.size()) >= kMaxInstruments)
        return 0;
    InstrumentDef ins;
    ins.wave = wave;
    ins.a = ClampF(a, 0.0f, 2.0f);
    ins.d = ClampF(d, 0.0f, 2.0f);
    ins.s = ClampF(s, 0.0f, 1.0f);
    ins.r = ClampF(r, 0.0f, 2.0f);
    m_instruments.push_back(ins);
    return static_cast<int>(m_instruments.size());
}

int AudioSystem::Note(int instrument, int midiNote, float seconds)
{
    if (instrument < 1 || instrument > static_cast<int>(m_instruments.size()))
        return 0;
    if (midiNote < 12 || midiNote > 119)
        return 0;
    const InstrumentDef& ins = m_instruments[static_cast<size_t>(instrument - 1)];
    const double dur = std::max(ClampD(seconds, 0.01, 2.0),
                               ins.a + ins.d + ins.r + 0.01);
    const int n = static_cast<int>(std::ceil(dur * kInternalRate));
    if (n <= 0)
        return 0;
    if (m_bankBytes + static_cast<size_t>(n) * 2 > kMaxBankBytes)
    {
        m_lastError = "sample bank limit exceeded";
        return 0;
    }
    if (static_cast<int>(m_samples.size()) >= kMaxSamples)
    {
        m_lastError = "sample limit exceeded";
        return 0;
    }
    const double freq = MidiFreq(midiNote);
    std::vector<int16_t> pcm(static_cast<size_t>(n), 0);
    XorShift rng(0x9E3779B9u); // seed фиксируется на каждый рендер
    for (int i = 0; i < n; ++i)
    {
        const double t = static_cast<double>(i) / kInternalRate;
        // Релиз стартует в dur - r и заканчивается ровно в конце сэмпла
        // (как в RenderTone): dur >= a+d+r+0.01 гарантирует, что
        // sustain-участок [a+d, dur-r] непуст и хвост сходится к 0.
        const double tRel = dur - ins.r;
        double env;
        if (ins.a > 0.0 && t < ins.a)
            env = t / ins.a;
        else if (ins.d > 0.0 && t < ins.a + ins.d)
            env = 1.0 - (1.0 - ins.s) * (t - ins.a) / ins.d;
        else if (ins.r > 0.0 && t < tRel)
            env = ins.s;
        else if (ins.r > 0.0)
            env = ins.s * (tRel - t) / ins.r;
        else
            env = ins.s; // без release: уровень sustain на всю длину
        const double v = (ins.wave == WAVE_NOISE)
                            ? rng.Value()
                            : WaveSample(ins.wave, freq * t);
        // Ноты рендерятся в банк с амплитудой 0.1 (громкость задаёт микшер:
        // sfxVol * master).
        pcm[static_cast<size_t>(i)] =
            Saturate(static_cast<float>(v * env * 0.1f));
    }
    m_samples.push_back(std::move(pcm));
    m_bankBytes += static_cast<size_t>(n) * 2;
    return static_cast<int>(m_samples.size());
}

int AudioSystem::Hit(int wave, float freqStart, float freqEnd, float seconds)
{
    if (wave < WAVE_SQUARE || wave > WAVE_NOISE)
        return 0;
    if (freqStart < 20.0f || freqStart > 12000.0f ||
        freqEnd < 20.0f || freqEnd > 12000.0f)
        return 0;
    const double dur = ClampD(seconds, 0.01, 2.0);
    const int n = static_cast<int>(std::ceil(dur * kInternalRate));
    if (n <= 0)
        return 0;
    if (m_bankBytes + static_cast<size_t>(n) * 2 > kMaxBankBytes)
    {
        m_lastError = "sample bank limit exceeded";
        return 0;
    }
    if (static_cast<int>(m_samples.size()) >= kMaxSamples)
    {
        m_lastError = "sample limit exceeded";
        return 0;
    }
    const double f0 = freqStart;
    const double f1 = freqEnd;
    std::vector<int16_t> pcm(static_cast<size_t>(n), 0);
    XorShift rng(0x9E3779B9u); // seed фиксируется на каждый рендер
    double phase = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double t = static_cast<double>(i) / kInternalRate;
        // Экспоненциальный свип f0 -> f1 + спад амплитуды.
        const double f = f0 * std::pow(f1 / f0, t / dur);
        const double env = std::exp(-3.0 * t / dur);
        double v;
        if (wave == WAVE_NOISE)
        {
            v = rng.Value();
        }
        else
        {
            phase += f / kInternalRate;
            v = WaveSample(wave, phase);
        }
        pcm[static_cast<size_t>(i)] =
            Saturate(static_cast<float>(v * env * 0.8));
    }
    m_samples.push_back(std::move(pcm));
    m_bankBytes += static_cast<size_t>(n) * 2;
    return static_cast<int>(m_samples.size());
}

void AudioSystem::PlaySound(int sampleId)
{
    if (sampleId < 1 || sampleId > static_cast<int>(m_samples.size()))
        return;
    const std::vector<int16_t>& smp = m_samples[static_cast<size_t>(sampleId - 1)];
    if (smp.empty())
        return;
    int idx = -1;
    for (int i = 0; i < kMaxChannels; ++i)
    {
        if (!m_channels[static_cast<size_t>(i)].active)
        {
            idx = i;
            break;
        }
    }
    if (idx < 0)
    {
        // Все заняты — вытесняем самый старый (минимальное время старта).
        idx = 0;
        for (int i = 1; i < kMaxChannels; ++i)
        {
            if (m_channels[static_cast<size_t>(i)].start <
                m_channels[static_cast<size_t>(idx)].start)
                idx = i;
        }
    }
    Channel& ch = m_channels[static_cast<size_t>(idx)];
    ch.sampleId = sampleId;
    ch.pos = 0.0;
    ch.start = m_totalRendered;
    ch.active = true;
}

int AudioSystem::SampleLength(int sampleId) const
{
    if (sampleId < 1 || sampleId > static_cast<int>(m_samples.size()))
        return 0;
    return static_cast<int>(m_samples[static_cast<size_t>(sampleId - 1)].size());
}

void AudioSystem::RenderTone(std::vector<float>& buf, int start, int wave,
                            double freq, double dur, float amp)
{
    const int n = static_cast<int>(std::ceil(dur * kInternalRate));
    const int total = static_cast<int>(buf.size());
    XorShift rng(0x9E3779B9u); // seed фиксируется на каждый рендер
    for (int i = 0; i < n; ++i)
    {
        const int at = start + i;
        if (at < 0 || at >= total)
            continue;
        const double t = static_cast<double>(i) / kInternalRate;
        // ADSR: attack 8 мс, decay 50 мс, sustain 0.60, release 80 мс.
        const double A = 0.008, D = 0.050, S = 0.60, R = 0.080;
        double env;
        if (t < A)
            env = t / A;
        else if (t < A + D)
            env = 1.0 - (1.0 - S) * (t - A) / D;
        else if (t < dur - R)
            env = S;
        else if (dur > 1e-6)
            env = S * (dur - t) / R;
        else
            env = S;
        const double v = (wave == WAVE_NOISE)
                            ? rng.Value()
                            : WaveSample(wave, freq * t);
        buf[static_cast<size_t>(at)] += static_cast<float>(v * env * amp);
    }
}

void AudioSystem::RenderDrum(std::vector<float>& buf, int start, char drum)
{
    const int total = static_cast<int>(buf.size());
    auto add = [&](int n, double t, double v)
    {
        const int at = start + n;
        if (at >= 0 && at < total)
            buf[static_cast<size_t>(at)] += static_cast<float>(v * t);
    };
    switch (drum)
    {
    case 'k': // kick: синус 120 -> 45 Гц, 0.12 с
    {
        XorShift rng(0x9E3779B9u);
        const double dur = 0.12;
        const int n = static_cast<int>(std::ceil(dur * kInternalRate));
        double phase = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double>(i) / kInternalRate;
            const double f = 120.0 * std::pow(45.0 / 120.0, t / dur);
            phase += f / kInternalRate;
            add(i, std::sin(2.0 * kPi * phase), std::exp(-4.0 * t / dur) * 0.9);
        }
        break;
    }
    case 's': // snare: шум 0.10 с
    case 'h': // closed hat: шум 0.03 с
    case 'o': // open hat: шум 0.20 с
    {
        const double dur = drum == 's' ? 0.10 : (drum == 'h' ? 0.03 : 0.20);
        const float amp = drum == 's' ? 0.6f : (drum == 'h' ? 0.4f : 0.4f);
        XorShift rng(0x9E3779B9u);
        const int n = static_cast<int>(std::ceil(dur * kInternalRate));
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double>(i) / kInternalRate;
            add(i, rng.Value(), std::exp(-6.0 * t / dur) * amp);
        }
        break;
    }
    default:
        break;
    }
}

bool AudioSystem::RenderSong(const Song& song, int bpm, std::vector<int16_t>& out)
{
    bpm = static_cast<int>(ClampD(bpm, 30.0, 300.0));
    if (song.steps <= 0 || song.tracks.empty())
    {
        m_lastError = "song '" + song.name + "' has no tracks";
        return false;
    }
    const double stepDur = 60.0 / bpm / 4.0; // длительность 16-й ноты
    const int len = static_cast<int>(std::ceil(
        static_cast<double>(song.steps) * stepDur * kInternalRate));
    if (len <= 0 || static_cast<size_t>(len) * 2 > kMaxMusicBytes)
    {
        m_lastError = "song '" + song.name +
                      "' exceeds the music memory limit (8 MB PCM)";
        return false;
    }
    std::vector<float> buf(static_cast<size_t>(len), 0.0f);
    for (const MusicTrack& track : song.tracks)
    {
        const int wave = static_cast<int>(track.wave);
        for (size_t i = 0; i < track.cells.size(); ++i)
        {
            const std::string& cell = track.cells[i];
            if (cell.empty() || cell == ".")
                continue;
            if (cell == "~")
                continue; // продолжение предыдущей ноты (учтено ниже)
            const int start = static_cast<int>(
                std::floor(static_cast<double>(i) * stepDur * kInternalRate));
            char drum = 0;
            if (CellIsDrum(cell, drum))
            {
                RenderDrum(buf, start, drum);
                continue;
            }
            std::vector<int> notes = CellNotes(cell);
            if (notes.empty())
                continue;
            // Нота/аккорд звучит ~0.95 шага; каждый '~' удлиняет на шаг.
            size_t ext = 0;
            for (size_t j = i + 1; j < track.cells.size(); ++j)
            {
                if (track.cells[j] == "~")
                    ++ext;
                else
                    break;
            }
            const double dur = (0.95 + static_cast<double>(ext)) * stepDur;
            // Нормализуем аккорд: пик ~как у одиночной ноты.
            const float ampPerNote =
                0.20f / std::sqrt(static_cast<float>(notes.size()));
            for (int midi : notes)
                RenderTone(buf, start, wave, MidiFreq(midi), dur, ampPerNote);
        }
    }
    // Однополюсный low-pass (~3 кГц на 22 кГц): глушит алиасинг sq/saw.
    float lp = 0.0f;
    const float alpha = 0.46f;
    for (auto& v : buf)
    {
        lp = alpha * v + (1.0f - alpha) * lp;
        v = lp;
    }
    out.clear();
    out.reserve(static_cast<size_t>(len));
    for (float v : buf)
        out.push_back(Saturate(v));
    return true;
}

void AudioSystem::Render(int frames, int outRate, std::vector<int16_t>& out)
{
    out.assign(static_cast<size_t>(frames), 0);
    if (frames <= 0 || outRate <= 0)
        return;
    const double step = static_cast<double>(kInternalRate) / outRate;
    const bool musicOn = m_musicPlaying && m_musicPcm != nullptr &&
                        !m_musicPcm->empty();
    const size_t musicLen = musicOn ? m_musicPcm->size() : 0;
    double musicPos = m_musicPos;
    std::vector<double> chPos(m_channels.size(), 0.0);
    for (size_t i = 0; i < m_channels.size(); ++i)
        chPos[i] = m_channels[i].pos;

    for (int j = 0; j < frames; ++j)
    {
        float sum = 0.0f;
        // Музыка.
        if (musicOn)
        {
            double p = musicPos + static_cast<double>(j) * step;
            if (p >= static_cast<double>(musicLen))
            {
                if (m_musicLoop)
                    p = std::fmod(p, static_cast<double>(musicLen));
                else
                    m_musicPlaying = false; // конец песни без loop
            }
            if (m_musicPlaying)
            {
                const int i0 = static_cast<int>(p);
                const double frac = p - static_cast<double>(i0);
                const int16_t s0 = (*m_musicPcm)[static_cast<size_t>(i0)];
                const int16_t s1 =
                    (static_cast<size_t>(i0) + 1 < musicLen)
                        ? (*m_musicPcm)[static_cast<size_t>(i0) + 1]
                        : s0;
                // PCM -> [-1, +1] и громкость музыки.
                sum += static_cast<float>(
                    (static_cast<double>(s0) +
                     (static_cast<double>(s1) - static_cast<double>(s0)) * frac) /
                    32767.0 * m_musicVol);
            }
        }
        // SFX-каналы.
        for (size_t i = 0; i < m_channels.size(); ++i)
        {
            Channel& ch = m_channels[i];
            if (!ch.active)
                continue;
            const std::vector<int16_t>& smp =
                m_samples[static_cast<size_t>(ch.sampleId - 1)];
            double p = chPos[i] + static_cast<double>(j) * step;
            if (p >= static_cast<double>(smp.size()))
            {
                ch.active = false;
                continue;
            }
            const int i0 = static_cast<int>(p);
            const double frac = p - static_cast<double>(i0);
            const int16_t s0 = smp[static_cast<size_t>(i0)];
            const int16_t s1 =
                (static_cast<size_t>(i0) + 1 < smp.size())
                    ? smp[static_cast<size_t>(i0) + 1]
                    : s0;
            // PCM -> [-1, +1] и громкость SFX.
            sum += static_cast<float>(
                (static_cast<double>(s0) +
                 (static_cast<double>(s1) - static_cast<double>(s0)) * frac) /
                32767.0 * m_sfxVol);
        }
        sum *= m_master;
        out[static_cast<size_t>(j)] = Saturate(sum);
    }

    m_musicPos = musicPos + static_cast<double>(frames) * step;
    for (size_t i = 0; i < m_channels.size(); ++i)
        m_channels[i].pos = chPos[i] + static_cast<double>(frames) * step;
    m_totalRendered += static_cast<double>(frames) * step;
}
