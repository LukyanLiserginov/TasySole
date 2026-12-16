#pragma once

#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// __music__ — трекерная музыка из кода (TDD §9.3, шаг 6a).
// Парсер без SDL и без I/O: текст секций -> SongLibrary. Рендер звука —
// в src/audio.{h,cpp} (тоже без SDL); SDL-вывод — src/audio_device.{h,cpp}.
//
// Формат секции __music__ (детали — TDD §9.3):
//   # комментарий (строка до '#')
//   name=dungeon bpm=120 loop=1      <- заголовок песни (name обязателен)
//   lead sq C4 . E4 . G4 . E4 . C5 . ~ ~ . . . .
//   drums nz k . s . k k s . k . s . k k s o
//
// Клетка = 1/16 ноты: '.' — пауза, '~' — продлить предыдущую ноту/аккорд
// на одну 16-ю, нота [A-G](#|s|b)?[0-8] (C4 = MIDI 60; в AngelScript
// '#' нет, поэтому в скрипте Fs5/Bb3, в __music__ обе записи допустимы),
// аккорд до 4 нот через '+' (C4+E4+G4), барабаны k/s/h/o — только в
// треках nz.
// ---------------------------------------------------------------------------

// Источник секции __music__: откуда пришёл текст (корневой .tsrc или
// .tsinc-фрагмент). firstLine — номер строки ПОСЛЕ заголовка __music__
// (первая строка содержимого) в файле; ParseSongs нумерует строки как
// firstLine + i, чтобы метки ошибок совпадали с реальными номерами строк.
struct MusicSource
{
    std::string file;   // файл-источник (для меток ошибок)
    int firstLine = 1;  // номер первой строки содержимого в файле
    std::string text;   // текст секции (строки через '\n', без номеров)
};

enum class Wave
{
    Square = 0,
    Triangle = 1,
    Saw = 2,
    Sine = 3,
    Noise = 4
};

// Одна дорожка песни: ряд 16-х (клеток). Короткие дорожки дополняются
// паузами до длины песни при рендере (без индивидуального зацикливания).
struct MusicTrack
{
    std::string name;
    Wave wave = Wave::Square;
    std::vector<std::string> cells; // 1..256 ячеек, по одному токену
};

struct Song
{
    std::string name;
    int bpm = 120;
    bool loop = true;
    std::vector<MusicTrack> tracks;
    std::string file; // где объявлена (для отладки/меток)
    int line = 0;     // строка заголовка в файле
    int steps = 0;    // длина песни = max длины дорожек (после дополнения)
};

struct SongLibrary
{
    std::vector<Song> songs;
    const Song* Find(const std::string& name) const;
};

// Ячейка -> MIDI-ноты (аккорд — несколько); пусто для '.'/'~'/барабанов.
// Неячейка (мусор) тоже даёт пустой список — парсер уже отфильтровал.
std::vector<int> CellNotes(const std::string& cell);

// Ячейка — барабан? Да -> drum = 'k'/'s'/'h'/'o'.
bool CellIsDrum(const std::string& cell, char& drum);

// Парсит все секции __music__ (корень первым, затем фрагменты в порядке
// __include__). defaultBpm — bpm из __meta__ (используется, если песня не
// задаёт свой). Ошибки — "file:line: ..."; warnings — не фатальны.
// Лимиты: <= 8 песен, <= 8 дорожек на песню, <= 256 шагов на дорожку.
bool ParseSongs(const std::vector<MusicSource>& sources, int defaultBpm,
                SongLibrary& out, std::vector<std::string>& warnings,
                std::string& error);
