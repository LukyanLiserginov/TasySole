#include "music.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

namespace {

const int kMaxSongs = 8;
const int kMaxTracksPerSong = 8;
const int kMaxCells = 256;
const int kMinBpm = 30;
const int kMaxBpm = 300;

std::string Trim(const std::string& s)
{
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b])))
        ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1])))
        --e;
    return s.substr(b, e - b);
}

// Разбивает строку по пробелам/табам (клетки трека). Пустые токены
// пропускаются.
std::vector<std::string> Tokens(const std::string& s)
{
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t'))
            ++i;
        size_t j = i;
        while (j < s.size() && s[j] != ' ' && s[j] != '\t')
            ++j;
        if (j > i)
            out.push_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}

// 'C4', 'Fs5', 'Bb3', 'G#5' -> MIDI; false — не нота.
// Буква C..G = 0..5, B = 6; октава 0..8; суффикс #/s/b = +1 полутон.
bool NoteToMidi(const std::string& t, int& midi)
{
    if (t.empty() || t.size() < 2 || t.size() > 3)
        return false;
    unsigned char c0 = static_cast<unsigned char>(t[0]);
    // Хроматический индекс буквы: C=0, D=2, E=4, F=5, G=7, B=11.
    int letter;
    switch (c0)
    {
    case 'C': letter = 0; break;
    case 'D': letter = 2; break;
    case 'E': letter = 4; break;
    case 'F': letter = 5; break;
    case 'G': letter = 7; break;
    case 'A': letter = 9; break;
    case 'B': letter = 11; break;
    default: return false;
    }
    size_t k = 1;
    int semitone = 0;
    if (k < t.size() && (t[k] == '#' || t[k] == 's')) {
        semitone = 1; // диез
        ++k;
    } else if (k < t.size() && t[k] == 'b') {
        semitone = -1; // бемоль
        ++k;
    }
    if (k >= t.size())
        return false;
    unsigned char d = static_cast<unsigned char>(t[k]);
    if (d < '0' || d > '8')
        return false;
    int octave = d - '0';
    midi = (octave + 1) * 12 + letter + semitone; // C4 = 60
    return true;
}

bool WaveName(const std::string& t, Wave& w)
{
    if (t == "sq")
        w = Wave::Square;
    else if (t == "tri")
        w = Wave::Triangle;
    else if (t == "saw")
        w = Wave::Saw;
    else if (t == "sin")
        w = Wave::Sine;
    else if (t == "nz")
        w = Wave::Noise;
    else
        return false;
    return true;
}

// Клетка: '.' / '~' / нота / аккорд (до 4 нот через '+') / барабан.
// Барабаны допустимы только в nz-треках — проверяет вызывающий.
bool ValidCell(const std::string& cell, bool isNoise)
{
    if (cell == "." || cell == "~")
        return true;
    if (cell.size() == 1) {
        unsigned char c = static_cast<unsigned char>(cell[0]);
        if (c == 'k' || c == 's' || c == 'h' || c == 'o')
            return isNoise; // барабаны только в nz
        return false;
    }
    // Нота или аккорд: разбить по '+' и проверить каждую часть.
    size_t i = 0;
    int parts = 0;
    while (i < cell.size()) {
        size_t j = i;
        while (j < cell.size() && cell[j] != '+')
            ++j;
        std::string part = cell.substr(i, j - i);
        int midi;
        if (!NoteToMidi(part, midi))
            return false;
        ++parts;
        if (parts > 4)
            return false;
        i = (j < cell.size()) ? j + 1 : j;
    }
    return parts > 0;
}

std::string LineError(const std::string& file, int line, const std::string& msg)
{
    return file + ":" + std::to_string(line) + ": " + msg;
}

} // namespace

std::vector<int> CellNotes(const std::string& cell)
{
    std::vector<int> out;
    if (cell == "." || cell == "~" || cell.empty())
        return out;
    if (cell.size() == 1)
        return out; // барабан
    size_t i = 0;
    while (i < cell.size()) {
        size_t j = i;
        while (j < cell.size() && cell[j] != '+')
            ++j;
        int midi;
        if (NoteToMidi(cell.substr(i, j - i), midi))
            out.push_back(midi);
        i = (j < cell.size()) ? j + 1 : j;
    }
    return out;
}

bool CellIsDrum(const std::string& cell, char& drum)
{
    if (cell.size() != 1)
        return false;
    char c = cell[0];
    if (c == 'k' || c == 's' || c == 'h' || c == 'o') {
        drum = c;
        return true;
    }
    return false;
}

const Song* SongLibrary::Find(const std::string& name) const
{
    for (const Song& s : songs)
        if (s.name == name)
            return &s;
    return nullptr;
}

bool ParseSongs(const std::vector<MusicSource>& sources, int defaultBpm,
                SongLibrary& out, std::vector<std::string>& warnings,
                std::string& error)
{
    out = SongLibrary();
    error.clear();

    for (const MusicSource& src : sources) {
        std::vector<std::string> lines;
        size_t i = 0;
        while (i < src.text.size()) {
            size_t nl = src.text.find('\n', i);
            std::string line = (nl == std::string::npos)
                                 ? src.text.substr(i)
                                 : src.text.substr(i, nl - i);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            lines.push_back(line);
            if (nl == std::string::npos)
                break;
            i = nl + 1;
        }

        Song* current = nullptr;
        for (size_t li = 0; li < lines.size(); ++li) {
            const int lineNo = src.firstLine + static_cast<int>(li);
            // Комментарий: всё после '#'.
            std::string raw = lines[li];
            const size_t hash = raw.find('#');
            if (hash != std::string::npos)
                raw = raw.substr(0, hash);
            const std::string t = Trim(raw);
            if (t.empty())
                continue;

            // Заголовок песни: содержит "name=".
            const size_t nameEq = t.find("name=");
            if (nameEq != std::string::npos) {
                if (out.songs.size() >= static_cast<size_t>(kMaxSongs)) {
                    error = LineError(src.file, lineNo,
                                     "too many songs in __music__ (limit " +
                                     std::to_string(kMaxSongs) + ")");
                    return false;
                }
                Song song;
                song.name.clear();
                song.bpm = defaultBpm;
                song.loop = true;
                song.file = src.file;
                song.line = lineNo;
                bool haveName = false;
                for (const std::string& tok : Tokens(t)) {
                    const size_t eq = tok.find('=');
                    if (eq == std::string::npos) {
                        warnings.push_back(LineError(src.file, lineNo,
                                                    "unknown token '" + tok +
                                                    "' in __music__ header"));
                        continue;
                    }
                    const std::string key = tok.substr(0, eq);
                    const std::string val = tok.substr(eq + 1);
                    if (key == "name") {
                        if (val.empty()) {
                            error = LineError(src.file, lineNo,
                                             "empty name in __music__ header");
                            return false;
                        }
                        song.name = val;
                        haveName = true;
                    } else if (key == "bpm") {
                        int bpm = 0;
                        if (val.empty() ||
                            std::sscanf(val.c_str(), "%d", &bpm) != 1 ||
                            bpm < kMinBpm || bpm > kMaxBpm) {
                            error = LineError(src.file, lineNo,
                                             "bad bpm '" + val +
                                             "' in __music__ (30..300)");
                            return false;
                        }
                        song.bpm = bpm;
                    } else if (key == "loop") {
                        if (val == "1" || val == "on" || val == "true")
                            song.loop = true;
                        else if (val == "0" || val == "off" || val == "false")
                            song.loop = false;
                        else {
                            error = LineError(src.file, lineNo,
                                             "bad loop value '" + val +
                                             "' in __music__ (0|1|on|off|true|false)");
                            return false;
                        }
                    } else {
                        warnings.push_back(LineError(src.file, lineNo,
                                                    "unknown key '" + key +
                                                    "' in __music__ header"));
                    }
                }
                if (!haveName) {
                    error = LineError(src.file, lineNo,
                                     "missing name= in __music__ header");
                    return false;
                }
                if (out.Find(song.name)) {
                    error = LineError(src.file, lineNo,
                                     "duplicate song name '" + song.name +
                                     "' in __music__");
                    return false;
                }
                out.songs.push_back(std::move(song));
                current = &out.songs.back();
                continue;
            }

            // Строка дорожки: <имя> <волна> <клетки...>.
            if (!current) {
                error = LineError(src.file, lineNo,
                                 "track before song header in __music__");
                return false;
            }
            std::vector<std::string> toks = Tokens(t);
            if (toks.size() < 3) {
                error = LineError(src.file, lineNo,
                                 "expected '<name> <wave> <cells...>' in "
                                 "__music__");
                return false;
            }
            if (current->tracks.size() >= static_cast<size_t>(kMaxTracksPerSong)) {
                error = LineError(src.file, lineNo,
                                 "too many tracks in song '" + current->name +
                                 "' (limit " +
                                 std::to_string(kMaxTracksPerSong) + ")");
                return false;
            }
            MusicTrack track;
            track.name = toks[0];
            for (const MusicTrack& tr : current->tracks) {
                if (tr.name == track.name) {
                    error = LineError(src.file, lineNo,
                                     "duplicate track name '" + track.name +
                                     "' in song '" + current->name + "'");
                    return false;
                }
            }
            if (!WaveName(toks[1], track.wave)) {
                error = LineError(src.file, lineNo,
                                 "unknown wave '" + toks[1] +
                                 "' in __music__ (sq/tri/saw/sin/nz)");
                return false;
            }
            const bool isNoise = (track.wave == Wave::Noise);
            for (size_t ci = 2; ci < toks.size(); ++ci) {
                if (track.cells.size() >= static_cast<size_t>(kMaxCells)) {
                    error = LineError(src.file, lineNo,
                                     "too many cells in track '" + track.name +
                                     "' (limit " +
                                     std::to_string(kMaxCells) + ")");
                    return false;
                }
                const std::string& cell = toks[ci];
                if (!ValidCell(cell, isNoise)) {
                    if (cell.size() == 1) {
                        error = LineError(src.file, lineNo,
                                         "drum '" + cell +
                                         "' is only allowed in nz tracks "
                                         "(track '" + track.name + "')");
                    } else {
                        error = LineError(src.file, lineNo,
                                         "bad note '" + cell +
                                         "' in __music__ (track '" +
                                         track.name + "')");
                    }
                    return false;
                }
                // '~' первым — продлевать нечего.
                if (cell == "~" && track.cells.empty()) {
                    error = LineError(src.file, lineNo,
                                     "bad '~' in track '" + track.name +
                                     "': nothing to extend");
                    return false;
                }
                track.cells.push_back(cell);
            }
            current->tracks.push_back(std::move(track));
        }

    }

    // Длина песни = max длины дорожек (короткие дополняются паузами).
    // Считаем для ВСЕХ песен: в одном источнике может быть несколько
    // песен, и раньше steps получала только последняя (остальные
    // оставались 0 -> RenderSong отказывался их играть).
    for (Song& s : out.songs) {
        int steps = 0;
        for (const MusicTrack& tr : s.tracks)
            steps = std::max(steps, static_cast<int>(tr.cells.size()));
        s.steps = steps;
        if (s.tracks.empty() || s.steps == 0)
            warnings.push_back(LineError(s.file, s.line,
                                         "song '" + s.name +
                                         "' has no playable cells"));
    }

    if (out.songs.empty())
        warnings.push_back("__music__: no songs parsed");
    return true;
}
