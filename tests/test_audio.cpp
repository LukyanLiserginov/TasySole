// Шаг 6a: headless-тесты парсера __music__ и микшера (без SDL, без I/O).
// Стиль как в tests/test_script_types.cpp: Check(bool, what), g_failures.

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "audio.h"
#include "music.h"

static int g_failures = 0;

static void Check(bool ok, const char* what)
{
    std::printf("  %s %s\n", ok ? "PASS" : "FAIL", what);
    std::fflush(stdout);
    if (!ok)
        ++g_failures;
}

static MusicSource Src(const std::string& text,
                       const char* file = "test.tsrc", int firstLine = 1)
{
    MusicSource s;
    s.file = file;
    s.firstLine = firstLine;
    s.text = text;
    return s;
}

static bool AnyNonZero(const std::vector<int16_t>& v)
{
    for (int16_t s : v)
        if (s != 0)
            return true;
    return false;
}

static int PeakAbs(const std::vector<int16_t>& v)
{
    int p = 0;
    for (int16_t s : v)
    {
        const int a = s < 0 ? -static_cast<int>(s) : static_cast<int>(s);
        if (a > p)
            p = a;
    }
    return p;
}

// ---------------------------------------------------------------------------
// Парсер __music__
// ---------------------------------------------------------------------------
static void TestParser()
{
    std::printf("[parser]\n");
    std::fflush(stdout);

    // 1. Валидная песня: 2 трека, bpm/loop, длина = максимум треков.
    std::vector<MusicSource> srcs = {
        Src("name=dungeon bpm=120 loop=1\n"
            "lead sq C4 E4 G4 . A4 . Bb3 .\n"
            "pad tri C4+G4 ~ ~ ~ . . . .")
    };
    SongLibrary lib;
    std::vector<std::string> warnings;
    std::string error;
    Check(ParseSongs(srcs, 120, lib, warnings, error),
          "valid song parsed");
    Check(error.empty(), "no error");
    const Song* s = lib.Find("dungeon");
    Check(s != nullptr, "Find(dungeon)");
    if (s)
    {
        Check(s->bpm == 120, "bpm=120");
        Check(s->loop, "loop=true");
        Check(s->tracks.size() == 2, "2 tracks");
        Check(s->steps == 8, "steps=8 (max track length)");
        if (s->tracks.size() == 2)
        {
            Check(s->tracks[0].wave == Wave::Square &&
                      s->tracks[1].wave == Wave::Triangle,
                  "waves sq/tri");
            // '~' и '.' сохраняются как клетки.
            const std::vector<std::string>& cells = s->tracks[1].cells;
            Check(cells.size() == 8 && cells[2] == "~" && cells[3] == "~" &&
                      cells[4] == ".",
                  "'~' and '.' preserved as cells");
        }
    }

    // 2. Значения нот (MIDI).
    std::vector<int> n;
    n = CellNotes("C4");
    Check(n.size() == 1 && n[0] == 60, "note C4 -> 60");
    n = CellNotes("A4");
    Check(n.size() == 1 && n[0] == 69, "note A4 -> 69");
    n = CellNotes("Fs5");
    Check(n.size() == 1 && n[0] == 78, "note Fs5 -> 78");
    n = CellNotes("Gb5");
    Check(n.size() == 1 && n[0] == 78, "note Gb5 -> 78");
    n = CellNotes("Bb3");
    Check(n.size() == 1 && n[0] == 58, "note Bb3 -> 58");
    n = CellNotes("As3");
    Check(n.size() == 1 && n[0] == 58, "note As3 -> 58");

    // 3. Аккорд.
    n = CellNotes("C4+E4+G4");
    Check(n.size() == 3 && n[0] == 60 && n[1] == 64 && n[2] == 67,
          "chord C4+E4+G4 -> 3 notes");

    // 4. Барабаны: в nz — ок, в sq — ошибка.
    std::vector<MusicSource> ok = { Src("name=drums\ndrum nz k s h o") };
    SongLibrary lib2;
    Check(ParseSongs(ok, 120, lib2, warnings, error), "drums in nz ok");
    Check(error.empty(), "drums nz: no error");
    std::vector<MusicSource> bad = { Src("name=bad\nsq k s") };
    Check(!ParseSongs(bad, 120, lib2, warnings, error),
          "drums in sq -> error");
    Check(error.find("nz") != std::string::npos,
          "drum error mentions nz");

    // 5. Ошибки парсера.
    struct Case
    {
        const char* what;
        std::string text;
        const char* needle;
    };
    std::string dots;
    for (int i = 0; i < 257; ++i)
        dots += (i == 0 ? "." : " .");
    const Case cases[] = {
        {"bad note H4", "name=x\nlead sq H4", "H4"},
        {"bpm out of range", "name=x bpm=999\nlead sq C4", "bpm"},
        {"too many cells", "name=x\nlead sq " + dots, "cells"},
        {"too many tracks",
         "name=x\n"
         "t1 sq C4\nt2 sq C4\nt3 sq C4\nt4 sq C4\nt5 sq C4\n"
         "t6 sq C4\nt7 sq C4\nt8 sq C4\nt9 sq C4",
         "tracks"},
        {"duplicate song", "name=same\nlead sq C4\nname=same\nlead sq D4",
         "same"},
        {"track before header", "lead sq C4\nname=x", "header"},
        {"unknown wave", "name=x\nlead tri2 C4", "tri2"},
    };
    for (const Case& c : cases)
    {
        SongLibrary l;
        std::vector<std::string> w;
        std::string e;
        const bool parsed = ParseSongs({Src(c.text)}, 120, l, w, e);
        Check(!parsed && e.find(c.needle) != std::string::npos, c.what);
    }

    // 6. bpm по умолчанию из defaultBpm, loop по умолчанию true.
    std::vector<MusicSource> def = { Src("name=def\nlead sq C4") };
    SongLibrary lib3;
    Check(ParseSongs(def, 90, lib3, warnings, error), "default song parsed");
    const Song* sd = lib3.Find("def");
    Check(sd != nullptr && sd->bpm == 90, "default bpm from defaultBpm");
    Check(sd != nullptr && sd->loop, "loop default true");

    // 7. Несколько MusicSource сливаются, порядок сохраняется.
    std::vector<MusicSource> multi = {
        Src("name=first\nlead sq C4", "a.tsrc"),
        Src("name=second\nlead sq D4", "b.tsrc"),
    };
    SongLibrary lib4;
    Check(ParseSongs(multi, 120, lib4, warnings, error),
          "two sources merged");
    Check(lib4.songs.size() == 2 && lib4.songs[0].name == "first" &&
              lib4.songs[1].name == "second",
          "order preserved");

    // 8. Несколько песен в ОДНОМ источнике: steps у каждой (регрессия —
    // раньше steps получала только последняя песня источника, остальные
    // оставались 0 и RenderSong отказывался их играть).
    std::vector<MusicSource> multiOne = {
        Src("name=alpha bpm=90 loop=1\npad tri C4+G4 ~ ~\n"
            "lead sq E4 . G4 .\n"
            "name=beta bpm=120 loop=0\nj sq C5 . E5 .")
    };
    SongLibrary lib5;
    Check(ParseSongs(multiOne, 120, lib5, warnings, error),
          "multi-song single source parsed");
    const Song* sa = lib5.Find("alpha");
    const Song* sb = lib5.Find("beta");
    Check(sa != nullptr && sa->steps == 4, "first song in source gets steps");
    Check(sb != nullptr && sb->steps == 4, "last song in source gets steps");
    AudioSystem am;
    am.SetSongs(lib5);
    Check(am.PlayMusic("alpha"), "PlayMusic(first song in source)");
    Check(am.IsMusicPlaying(), "first song actually plays");
    am.StopMusic();
    Check(am.PlayMusic("beta"), "PlayMusic(last song in source)");
}

// ---------------------------------------------------------------------------
// Микшер: инструменты, сэмплы, каналы
// ---------------------------------------------------------------------------
static void TestMixer()
{
    std::printf("[mixer]\n");
    std::fflush(stdout);

    // 1. Instrument: 1..32, лимит, плохая волна.
    {
        AudioSystem a;
        int id = 0;
        for (int i = 0; i < 32; ++i)
        {
            id = a.Instrument(WAVE_SQUARE, 0.01f, 0.05f, 0.5f, 0.05f);
            if (id != i + 1)
                break;
        }
        Check(id == 32, "32 instruments -> ids 1..32");
        Check(a.Instrument(WAVE_SQUARE, 0.0f, 0.0f, 0.0f, 0.0f) == 0,
              "instrument limit -> 0");
        Check(a.Instrument(99, 0.0f, 0.0f, 0.0f, 0.0f) == 0,
              "bad wave -> 0");
    }

    // 2. Note: длина ~seconds (±2 сэмпла), clamp, ошибки.
    {
        AudioSystem a;
        const int ins = a.Instrument(WAVE_SINE, 0.01f, 0.05f, 0.5f, 0.05f);
        const int id = a.Note(ins, 60, 0.5f);
        Check(id == 1, "Note returns id");
        const int len = a.SampleLength(id);
        Check(len > 0, "Note non-empty");
        const int expect = static_cast<int>(0.5 * 22050);
        Check(std::abs(len - expect) <= 2,
              "Note length ~0.5s (+-2 samples)");
        const int id2 = a.Note(ins, 60, 10.0f);
        const int len2 = a.SampleLength(id2);
        const int expect2 = static_cast<int>(2.0 * 22050);
        Check(std::abs(len2 - expect2) <= 2,
              "Note seconds clamped to 2.0s");
        Check(a.Note(0, 60, 0.1f) == 0, "Note bad instrument -> 0");
        Check(a.Note(ins, 5, 0.1f) == 0, "Note midi out of range -> 0");
    }

    // 3. Hit: не пустой, детерминированный (одинаковые параметры ->
    // одинаковый PCM), плохие частоты -> 0.
    {
        AudioSystem a, b;
        const int id1 = a.Hit(WAVE_NOISE, 1200.0f, 200.0f, 0.12f);
        Check(id1 == 1, "Hit returns id");
        Check(a.SampleLength(id1) > 0, "Hit non-empty");
        const int id2 = b.Hit(WAVE_NOISE, 1200.0f, 200.0f, 0.12f);
        a.PlaySound(id1);
        b.PlaySound(id2);
        const int n = a.SampleLength(id1);
        std::vector<int16_t> out1, out2;
        a.Render(n, 22050, out1);
        b.Render(n, 22050, out2);
        Check(out1.size() == out2.size() && out1 == out2,
              "Hit deterministic (same params -> same PCM)");
        Check(a.Hit(WAVE_SINE, 5.0f, 100.0f, 0.1f) == 0,
              "Hit freq out of range -> 0");
    }

    // 4. Render: ровно `frames` сэмплов при любом outRate.
    {
        AudioSystem a;
        std::vector<int16_t> out;
        a.Render(1000, 48000, out);
        Check(out.size() == 1000, "Render(1000, 48000) -> exactly 1000");
        a.Render(1000, 22050, out);
        Check(out.size() == 1000, "Render(1000, 22050) -> exactly 1000");
    }

    // 5. PlaySound без музыки -> не тишина; master 0 -> все нули.
    {
        AudioSystem a;
        const int ins = a.Instrument(WAVE_SINE, 0.01f, 0.05f, 0.5f, 0.05f);
        const int id = a.Note(ins, 60, 0.1f);
        a.PlaySound(id);
        std::vector<int16_t> out;
        a.Render(2205, 22050, out);
        Check(AnyNonZero(out), "PlaySound without music -> nonzero");
        a.SetMasterVolume(0.0f);
        a.Render(2205, 22050, out);
        Check(!AnyNonZero(out), "master volume 0 -> all zeros");
        Check(a.MasterVolume() == 0.0f, "MasterVolume() reflects setter");
    }

    // 6. 9-й одновременный звук вытесняет самый старый: пик остаётся в
    // диапазоне 8 каналов (без насыщения), а не в диапазоне 9.
    {
        AudioSystem a;
        const int ins = a.Instrument(WAVE_SINE, 0.0f, 0.0f, 1.0f, 0.0f);
        // 0.2 s = 4410 сэмплов: после Render(2205) старые каналы ещё живы.
        const int id = a.Note(ins, 60, 0.2f);
        for (int i = 0; i < 8; ++i)
            a.PlaySound(id);
        std::vector<int16_t> out;
        a.Render(2205, 22050, out);
        const int peak8 = PeakAbs(out);
        // 8 x sin(gain 0.71) x amp 0.1 x sfxVol 0.9 x master 0.8 ~= 0.409.
        Check(peak8 >= static_cast<int>(0.38 * 32767) &&
                  peak8 <= static_cast<int>(0.44 * 32767),
              "8ch peak ~0.409*32767");
        a.PlaySound(id); // 9-й: вытесняется самый старый
        a.Render(2205, 22050, out);
        const int peak9 = PeakAbs(out);
        // Всё равно 8 каналов: пик в диапазоне 8 каналов, насыщения нет.
        Check(peak9 >= static_cast<int>(0.35 * 32767) &&
                  peak9 <= static_cast<int>(0.44 * 32767),
              "9th sound evicts oldest (still 8ch, no saturation)");
    }

    // 7. Лимит банка: длинные ноты до 1 МБ, дальше отказ.
    {
        AudioSystem a;
        const int ins = a.Instrument(WAVE_SINE, 0.0f, 0.0f, 1.0f, 0.0f);
        int ok = 0;
        for (int i = 0; i < 12; ++i)
        {
            const int id = a.Note(ins, 60, 2.0f);
            if (id == 0)
                break;
            ++ok;
        }
        Check(ok < 12, "bank limit refuses further samples");
        Check(a.BankBytes() <= AudioSystem::kMaxBankBytes,
              "bank stays within limit");
    }
}

// ---------------------------------------------------------------------------
// Музыка: PlayMusic / StopMusic / tempo / loop
// ---------------------------------------------------------------------------
static void TestMusic()
{
    std::printf("[music]\n");
    std::fflush(stdout);

    std::vector<MusicSource> srcs = {
        Src("name=dungeon bpm=120 loop=1\nlead sq C4 E4 G4 . A4 . Bb3 .")
    };
    SongLibrary lib;
    std::vector<std::string> warnings;
    std::string error;
    Check(ParseSongs(srcs, 120, lib, warnings, error), "parse for mixer");

    // 1. PlayMusic/StopMusic/неизвестное имя.
    {
        AudioSystem a;
        a.SetSongs(lib);
        Check(!a.IsMusicPlaying(), "not playing initially");
        Check(!a.PlayMusic("nope"), "unknown name -> false");
        Check(a.PlayMusic("dungeon"), "PlayMusic(dungeon)");
        Check(a.IsMusicPlaying(), "IsMusicPlaying");
        Check(a.MusicBufferSamples() > 0, "buffer non-empty");
        std::vector<int16_t> out;
        a.Render(22050, 22050, out);
        Check(AnyNonZero(out), "render not silent");
        a.StopMusic();
        a.Render(22050, 22050, out);
        Check(!AnyNonZero(out), "StopMusic -> silence");
    }

    // 2. Повтор того же имени — рестарт с начала.
    {
        AudioSystem a, b;
        a.SetSongs(lib);
        b.SetSongs(lib);
        a.PlayMusic("dungeon");
        std::vector<int16_t> outA, outB;
        a.Render(100, 22050, outA);
        a.Render(1000, 22050, outA); // продвигаем позицию
        a.PlayMusic("dungeon");      // рестарт с начала
        a.Render(100, 22050, outA);
        b.PlayMusic("dungeon");
        b.Render(100, 22050, outB);
        Check(outA == outB, "PlayMusic same name restarts from beginning");
    }

    // 3. SetMusicTempo: длина меняется (60 -> 2x от 120), clamp 30..300.
    {
        AudioSystem a;
        a.SetSongs(lib);
        a.PlayMusic("dungeon");
        const size_t len120 = a.MusicBufferSamples();
        a.SetMusicTempo(60.0f);
        Check(a.MusicBufferSamples() == len120 * 2,
              "tempo 60 -> length 2x tempo 120");
        a.SetMusicTempo(300.0f);
        const size_t len300 = a.MusicBufferSamples();
        a.SetMusicTempo(5000.0f);
        Check(a.MusicBufferSamples() == len300, "tempo 5000 clamped to 300");
        a.SetMusicTempo(30.0f);
        const size_t len30 = a.MusicBufferSamples();
        a.SetMusicTempo(1.0f);
        Check(a.MusicBufferSamples() == len30, "tempo 1 clamped to 30");
    }

    // 4. loop=1 зацикливается после длины; loop=0 уходит в тишину.
    {
        // Обе песни в одном вызове: ParseSongs очищает библиотеку.
        std::vector<MusicSource> srcBoth = {
            Src("name=looped bpm=120 loop=1\nlead sq C4"),
            Src("name=oneshot bpm=120 loop=0\nlead sq C4"),
        };
        SongLibrary lib2;
        Check(ParseSongs(srcBoth, 120, lib2, warnings, error) &&
                 lib2.Find("looped") != nullptr &&
                 lib2.Find("oneshot") != nullptr,
              "parse looped + oneshot");
        AudioSystem a;
        a.SetSongs(lib2);
        a.PlayMusic("looped");
        const size_t len = a.MusicBufferSamples();
        std::vector<int16_t> out;
        a.Render(static_cast<int>(len) + 2205, 22050, out);
        Check(AnyNonZero(out), "loop=1 wraps after song length");
        a.StopMusic();
        a.PlayMusic("oneshot");
        a.Render(static_cast<int>(len), 22050, out); // дослушали песню
        a.Render(2205, 22050, out);                  // секунда после конца
        Check(!AnyNonZero(out), "loop=0 goes silent after end");
        Check(!a.IsMusicPlaying(), "loop=0 stops IsMusicPlaying");
    }
}

int main()
{
    TestParser();
    TestMixer();
    TestMusic();
    std::printf("%s (%d failure%s)\n", g_failures == 0 ? "OK" : "FAIL",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
