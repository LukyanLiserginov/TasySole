#include "tsrc.h"

#include "entities.h"
#include "vfs.h"

// Только объявления stb: реализация в texture.cpp (линкуется во все цели).
#include "stb_image.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

namespace {

constexpr int kMaxMapDim = 256;

struct SourceLine
{
    int no = 0;
    std::string text;
};

struct Section
{
    std::string name;
    int headerLine = 0;
    std::vector<SourceLine> lines;
    std::string file;   // Phase 5c-4: метка файла для ошибок "file:line N:"
};

std::string Trim(const std::string& s)
{
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

std::string ToLower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ParseInt(const std::string& text, int& out)
{
    if (text.empty())
        return false;
    char* end = nullptr;
    const long value = std::strtol(text.c_str(), &end, 10);
    if (!end || *end != '\0')
        return false;
    if (value < -2147483647L || value > 2147483647L)
        return false;
    out = static_cast<int>(value);
    return true;
}

bool IsSectionHeader(const std::string& line, std::string& outName)
{
    const std::string t = Trim(line);
    if (t.size() < 5 || t[0] != '_' || t[1] != '_' ||
        t[t.size() - 1] != '_' || t[t.size() - 2] != '_')
        return false;
    const std::string name = t.substr(2, t.size() - 4);
    if (name.empty())
        return false;
    for (char c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_')
            return false;
    }
    outName = name;
    return true;
}

bool IsHexDigit(char c, int& value)
{
    if (c >= '0' && c <= '9') { value = c - '0'; return true; }
    if (c >= 'a' && c <= 'f') { value = c - 'a' + 10; return true; }
    if (c >= 'A' && c <= 'F') { value = c - 'A' + 10; return true; }
    return false;
}

bool IsDigits(const std::string& s)
{
    if (s.empty())
        return false;
    for (char c : s)
        if (c < '0' || c > '9')
            return false;
    return true;
}

// Строка легенды: ровно один символ слева, целое число 0..255 справа.
bool ParseLegend(const std::string& line, char& symbol, int& id)
{
    const size_t eq = line.find('=');
    if (eq == std::string::npos)
        return false;
    const std::string left = Trim(line.substr(0, eq));
    const std::string right = Trim(line.substr(eq + 1));
    if (left.size() != 1 || !IsDigits(right))
        return false;
    int value = 0;
    if (!ParseInt(right, value) || value < 0 || value > 255)
        return false;
    symbol = left[0];
    id = value;
    return true;
}

// Убрать общий отступ многострочной строки __textures__.
std::string Dedent(const std::vector<std::string>& lines)
{
    size_t indent = std::string::npos;
    for (const std::string& line : lines) {
        if (Trim(line).empty())
            continue;
        size_t n = 0;
        while (n < line.size() && (line[n] == ' ' || line[n] == '\t'))
            ++n;
        indent = (indent == std::string::npos) ? n : std::min(indent, n);
    }
    if (indent == std::string::npos)
        indent = 0;

    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        size_t cut = std::min(indent, line.size());
        out += line.substr(cut);
        if (i + 1 < lines.size())
            out.push_back('\n');
    }
    return out;
}

// Проверка существования файла (для зондирования atlas PNG). VFS: диск
// или .tsol (шаг 5c-7).
bool FileExists(const std::string& path)
{
    return vfs::FileExists(path);
}

// Phase 5c-4: ошибки с именем файла: "path:line N: ..." и "path: ...".
std::string LineError(const std::string& file, int lineNo, const std::string& msg)
{
    return file + ":line " + std::to_string(lineNo) + ": " + msg;
}

std::string FileError(const std::string& file, const std::string& msg)
{
    return file + ": " + msg;
}

// Каталог файла (с завершающим разделителем) или "./".
std::string FileDir(const std::string& path)
{
    const size_t slash = path.find_last_of("/\\");
    if (slash == std::string::npos)
        return "./";
    return path.substr(0, slash + 1);
}

// Чтение исходного файла (лимит 10 МБ). BOM снимается в ParseSections.
// Чтение идёт через VFS: каталог или .tsol (шаг 5c-7).
bool ReadSourceFile(const std::string& path, std::string& text, std::string& error)
{
    return vfs::ReadFile(path, text, error);
}

// Имя уровня: идентификатор 1..32 символа ([A-Za-z][A-Za-z0-9_]*).
bool IsValidLevelName(const std::string& name)
{
    if (name.empty() || name.size() > 32)
        return false;
    if (!std::isalpha(static_cast<unsigned char>(name[0])))
        return false;
    for (char c : name)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_')
            return false;
    return true;
}

// Декларация атласа с меткой места (Phase 5c-4): файл+строка для ошибок.
struct AtlasDeclInfo
{
    AtlasDecl decl;
    std::string file;
    int lineNo = 0;
};

// Сырая строка __sprites__ до разрешения (Phase 5c-4): разрешение
// name:tile и проверка дубликатов — после мержа всех файлов.
struct SpriteRaw
{
    std::string type;
    std::string value;
    std::string file;
    int lineNo = 0;
};

// Число тайлов PNG через stbi_info_from_memory (без полной загрузки).
// Чтение через VFS: каталог или PNG внутри .tsol (шаг 5c-7).
int ProbeAtlasTiles(const std::string& path, int tileSize, std::string& error)
{
    std::vector<uint8_t> bytes;
    std::string readError;
    if (!vfs::ReadFileBytes(path, bytes, readError)) {
        error = "cannot read PNG '" + path + "'";
        return -1;
    }
    int w = 0, h = 0, comp = 0;
    if (!stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()),
                               &w, &h, &comp)) {
        error = "cannot read PNG '" + path + "'";
        return -1;
    }
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        error = "atlas size must be 1..4096, got " +
                std::to_string(w) + "x" + std::to_string(h);
        return -1;
    }
    if (w % tileSize != 0 || h % tileSize != 0) {
        error = "atlas size " + std::to_string(w) + "x" + std::to_string(h) +
                " is not a multiple of tile " + std::to_string(tileSize);
        return -1;
    }
    return (w / tileSize) * (h / tileSize);
}

// Значение легенды: raw-ID "123" (0..255) или ссылка "name:tile" (1-based,
// TDD §5.6). Движок разрешает ссылку в глобальный ID TextureTable на
// этапе разбора.
bool ResolveLegendValue(const std::string& right,
                        const std::vector<AtlasDecl>& atlases,
                        const std::string& file, int lineNo,
                        int& outId, std::string& error)
{
    if (right.find(':') == std::string::npos) {
        int v = 0;
        if (!IsDigits(right) || !ParseInt(right, v) || v > 255) {
            error = LineError(file, lineNo,
                             "bad value '" + right +
                             "' (expected 0..255 or 'name:tile')");
            return false;
        }
        outId = v;
        return true;
    }
    const size_t colon = right.find(':');
    const std::string name = right.substr(0, colon);
    const std::string tileStr = right.substr(colon + 1);
    const AtlasDecl* decl = nullptr;
    for (const AtlasDecl& d : atlases) {
        if (d.name == name) {
            decl = &d;
            break;
        }
    }
    if (!decl) {
        error = LineError(file, lineNo,
                          "unknown atlas '" + name + "' (declare it in __atlases__)");
        return false;
    }
    int tile = 0;
    if (!IsDigits(tileStr) || !ParseInt(tileStr, tile) ||
        tile < 1 || tile > decl->tileCount) {
        error = LineError(file, lineNo,
                          "atlas '" + name + "' has " +
                          std::to_string(decl->tileCount) +
                          " tiles, got tile '" + tileStr + "'");
        return false;
    }
    outId = decl->startId + (tile - 1);
    return true;
}

bool ParseMeta(const Section& section, Meta& meta,
               std::vector<std::string>& warnings, std::string& error)
{
    for (const SourceLine& line : section.lines) {
        std::string raw = line.text;
        const size_t hash = raw.find('#');
        if (hash != std::string::npos)
            raw = raw.substr(0, hash);
        const std::string t = Trim(raw);
        if (t.empty())
            continue;

        const size_t colon = t.find(':');
        if (colon == std::string::npos) {
            error = LineError(section.file, line.no,
                    ": expected 'key: value' in __meta__");
            return false;
        }
        const std::string key = ToLower(Trim(t.substr(0, colon)));
        const std::string value = Trim(t.substr(colon + 1));

        if (key == "title") {
            meta.title = value;
        } else if (key == "author") {
            meta.author = value;
        } else if (key == "version") {
            meta.version = value;
        } else if (key == "api") {
            int api = 0;
            if (!ParseInt(value, api)) {
                error = LineError(section.file, line.no, ": bad api value '" + value + "'");
                return false;
            }
            if (api != 1) {
                error = LineError(section.file, line.no,
                        ": unsupported api " + std::to_string(api) + " (only 1)");
                return false;
            }
            meta.api = api;
        } else if (key == "atlas_tile") {
            int tile = 0;
            if (!ParseInt(value, tile)) {
                error = LineError(section.file, line.no,
                        ": bad atlas_tile '" + value + "'");
                return false;
            }
            if (tile != 8 && tile != 16 && tile != 32 && tile != 64) {
                error = LineError(section.file, line.no,
                        ": atlas_tile must be 8/16/32/64, got " + std::to_string(tile));
                return false;
            }
            meta.atlasTile = tile;
        } else if (key == "bpm") {
            int bpm = 0;
            if (!ParseInt(value, bpm) || bpm < 1 || bpm > 1000) {
                error = LineError(section.file, line.no,
                        ": bpm must be 1..1000, got '" + value + "'");
                return false;
            }
            meta.bpm = bpm;
        } else if (key == "budget") {
            // Песочница (5c-7b): бюджет инструкций на кадр.
            int budget = 0;
            if (!ParseInt(value, budget) || budget < 1 || budget > 1000000000) {
                error = LineError(section.file, line.no,
                        ": budget must be 1..1000000000, got '" + value + "'");
                return false;
            }
            meta.budget = budget;
        } else {
            warnings.push_back(LineError(section.file, line.no,
                               ": unknown __meta__ key '" + key + "' ignored"));
        }
    }
    return true;
}

// Имена типов сущностей валидируются IsValidEntityTypeName (entities.h,
// Phase 5c-3): 1..32 символа, [A-Za-z][A-Za-z0-9_]* — встроенные пресеты
// и произвольные custom-типы.

// Число с плавающей точкой: вся строка, без хвоста.
bool ParseFloat(const std::string& text, float& out)
{
    if (text.empty())
        return false;
    char* end = nullptr;
    const float value = std::strtof(text.c_str(), &end);
    if (!end || *end != '\0')
        return false;
    out = value;
    return true;
}

// __atlases__ (TDD §5.6): декларации
//   name = file.png [tile:N] [start:N]
//   name = ascii N [start:N]  + блок тайлов (N строк по N hex-символов,
//                               пустые строки между тайлами),
// комментарии '#' и пустые строки везде. Default-атласа нет: атласы
// грузятся только по декларациям (или LoadAtlas из кода); ID без текстуры
// рендерятся как однотонный Sweetie16 (id & 15).
//
// Phase 5c-4: разбор двухфазный. Эта фаза (ParseAtlasSection) — только
// синтаксис одной секции одного файла; dубликаты имён и назначение
// startId — в ResolveAtlasIds после мержа деклараций всех файлов
// (корень первым, затем фрагменты depth-first — ID корневого атласа
// стабильны).
bool ParseAtlasSection(const Section& section, const char* baseDir,
                       std::vector<AtlasDeclInfo>& out,
                       std::vector<std::string>& warnings, std::string& error)
{
    (void)warnings;
    const std::string dir = baseDir ? baseDir : "";
    std::vector<AtlasDeclInfo> decls;

    size_t i = 0;
    while (i < section.lines.size()) {
        const SourceLine& line = section.lines[i];
        std::string raw = line.text;
        const size_t hash = raw.find('#');
        if (hash != std::string::npos)
            raw = raw.substr(0, hash);
        const std::string t = Trim(raw);
        if (t.empty()) {
            ++i;
            continue;
        }

        const size_t eq = t.find('=');
        if (eq == std::string::npos) {
            error = LineError(section.file, line.no,
                    ": expected 'name = file.png [tile:N] [start:N]' or "
                    "'name = ascii N' in __atlases__");
            return false;
        }
        const std::string name = Trim(t.substr(0, eq));
        const std::string rest = Trim(t.substr(eq + 1));
        if (name.empty() || !std::isalpha(static_cast<unsigned char>(name[0]))) {
            error = LineError(section.file, line.no,
                    ": bad atlas name '" + name + "'");
            return false;
        }
        for (char c : name) {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') {
                error = LineError(section.file, line.no,
                        ": bad atlas name '" + name + "'");
                return false;
            }
        }

        // Токены справа от '='.
        std::vector<std::string> tokens;
        size_t pos = 0;
        while (pos < rest.size()) {
            while (pos < rest.size() &&
                   std::isspace(static_cast<unsigned char>(rest[pos])))
                ++pos;
            const size_t start = pos;
            while (pos < rest.size() &&
                   !std::isspace(static_cast<unsigned char>(rest[pos])))
                ++pos;
            if (pos > start)
                tokens.push_back(rest.substr(start, pos - start));
        }
        if (tokens.empty()) {
            error = LineError(section.file, line.no,
                    ": atlas '" + name + "' has no definition");
            return false;
        }

        AtlasDeclInfo info;
        info.decl.name = name;
        info.decl.baseDir = dir;
        info.file = section.file;
        info.lineNo = line.no;
        decls.push_back(std::move(info));
        AtlasDecl& d = decls.back().decl;

        auto parseStart = [&](const std::string& tok) -> bool {
            int v = 0;
            if (!IsDigits(tok.substr(6)) || !ParseInt(tok.substr(6), v) ||
                v < 1 || v > 255) {
                error = LineError(section.file, line.no,
                        ": bad start:N in atlas '" + name + "'");
                return false;
            }
            d.explicitStart = v;
            return true;
        };

        if (ToLower(tokens[0]) == "ascii") {
            d.isAscii = true;
            if (tokens.size() < 2) {
                error = LineError(section.file, line.no,
                        ": 'ascii' requires tile size (8, 16 or 32)");
                return false;
            }
            int n = 0;
            if (!IsDigits(tokens[1]) || !ParseInt(tokens[1], n) ||
                (n != 8 && n != 16 && n != 32)) {
                error = LineError(section.file, line.no,
                        ": ascii atlas tile size must be 8, 16 or 32, got '" +
                        tokens[1] + "'");
                return false;
            }
            d.tileSize = n;
            for (size_t k = 2; k < tokens.size(); ++k) {
                const std::string tok = tokens[k];
                if (tok.rfind("start:", 0) == 0) {
                    if (!parseStart(tok))
                        return false;
                } else {
                    error = LineError(section.file, line.no,
                            ": unknown option '" + tok + "' in atlas '" + name + "'");
                    return false;
                }
            }

            // Блок тайлов: до следующей декларации (строка с '='), конца
            // секции или некорректной строки.
            ++i;
            std::vector<std::string> current;
            while (i < section.lines.size()) {
                const SourceLine& tl = section.lines[i];
                std::string traw = tl.text;
                const size_t thash = traw.find('#');
                if (thash != std::string::npos)
                    traw = traw.substr(0, thash);
                const std::string tt = Trim(traw);
                if (tt.empty()) {
                    if (!current.empty()) {
                        std::string tileStr;
                        for (size_t r = 0; r < current.size(); ++r) {
                            tileStr += current[r];
                            if (r + 1 < current.size())
                                tileStr.push_back('\n');
                        }
                        d.tiles.push_back(std::move(tileStr));
                        current.clear();
                    }
                    ++i;
                    continue;
                }
                if (tt.find('=') != std::string::npos)
                    break; // следующая декларация
                if (static_cast<int>(tt.size()) != d.tileSize) {
                    error = LineError(section.file, tl.no,
                            ": bad tile row in atlas '" + name + "' "
                            "(expected " + std::to_string(d.tileSize) + " hex chars)");
                    return false;
                }
                bool hex = true;
                for (char c : tt) {
                    int hv = 0;
                    // T/t — прозрачный пиксель (SetFromAscii), остальное — 0-F.
                    if (c != 'T' && c != 't' && !IsHexDigit(c, hv)) {
                        hex = false;
                        break;
                    }
                }
                if (!hex) {
                    error = LineError(section.file, tl.no,
                            ": tile row in atlas '" + name +
                            "' must be hex chars 0-F or T");
                    return false;
                }
                current.push_back(tt);
                ++i;
            }
            if (!current.empty()) {
                std::string tileStr;
                for (size_t r = 0; r < current.size(); ++r) {
                    tileStr += current[r];
                    if (r + 1 < current.size())
                        tileStr.push_back('\n');
                }
                d.tiles.push_back(std::move(tileStr));
            }
            if (d.tiles.empty()) {
                error = LineError(section.file, line.no,
                        ": atlas '" + name + "' has no tiles");
                return false;
            }
        } else {
            d.file = tokens[0];
            if (d.file.size() < 4 ||
                ToLower(d.file).compare(d.file.size() - 4, 4, ".png") != 0) {
                error = LineError(section.file, line.no,
                        ": atlas file must be a .png path, got '" + d.file + "'");
                return false;
            }
            for (size_t k = 1; k < tokens.size(); ++k) {
                const std::string tok = tokens[k];
                if (tok.rfind("tile:", 0) == 0) {
                    int v = 0;
                    if (!IsDigits(tok.substr(5)) || !ParseInt(tok.substr(5), v) ||
                        (v != 8 && v != 16 && v != 32 && v != 64)) {
                        error = LineError(section.file, line.no,
                                ": tile:N must be 8/16/32/64 in atlas '" + name + "'");
                        return false;
                    }
                    d.tileSize = v;
                } else if (tok.rfind("start:", 0) == 0) {
                    if (!parseStart(tok))
                        return false;
                } else {
                    error = LineError(section.file, line.no,
                            ": unknown option '" + tok + "' in atlas '" + name + "'");
                    return false;
                }
            }
            ++i;
        }
    }

    for (auto& d : decls)
        out.push_back(std::move(d));
    return true;
}

// Глобальное разрешение атласов (Phase 5c-4): дубликаты имён во всём
// картридже — ошибка; startId/tileCount назначаются в порядке деклараций
// (корень первым, затем фрагменты depth-first), явный start:N или
// следующий свободный блок. Default-атласа нет — первый атлас получает
// ID 1..N, если не занят явно. PNG-путь разрешается от каталога файла
// декларации (AtlasDecl.baseDir).
bool ResolveAtlasIds(std::vector<AtlasDeclInfo>& decls, const Meta& meta,
                      std::vector<std::string>& warnings, std::string& error)
{
    (void)warnings;
    std::set<std::string> usedFiles;
    std::vector<bool> used(256, false);

    for (size_t i = 0; i < decls.size(); ++i) {
        AtlasDeclInfo& d = decls[i];
        const AtlasDecl& decl = d.decl;
        for (size_t j = 0; j < decls.size(); ++j) {
            if (j != i && decls[j].decl.name == decl.name) {
                error = LineError(d.file, d.lineNo,
                                 "duplicate atlas name '" + decl.name + "'");
                return false;
            }
        }
        int count = 0;
        if (decl.isAscii) {
            count = static_cast<int>(decl.tiles.size());
        } else {
            const std::string path = ResolveAtlasPath(decl.baseDir, decl.file);
            if (!FileExists(path)) {
                error = LineError(d.file, d.lineNo,
                                 "atlas '" + decl.name + "': file not found: " +
                                 path);
                return false;
            }
            if (usedFiles.count(path)) {
                error = LineError(d.file, d.lineNo,
                                 "atlas '" + decl.name +
                                 "': file already used by another atlas");
                return false;
            }
            usedFiles.insert(path);
            const int ts = decl.tileSize > 0 ? decl.tileSize : meta.atlasTile;
            std::string perr;
            count = ProbeAtlasTiles(path, ts, perr);
            if (count < 0) {
                error = LineError(d.file, d.lineNo,
                                 "atlas '" + decl.name + "': " + perr);
                return false;
            }
        }
        if (count <= 0 || count > 255) {
            error = LineError(d.file, d.lineNo,
                             "atlas '" + decl.name + "' has no tiles or too many");
            return false;
        }

        int start = decl.explicitStart;
        if (start < 1) {
            start = -1;
            for (int s = 1; s + count - 1 <= 255; ++s) {
                bool free = true;
                for (int id = s; id < s + count; ++id) {
                    if (used[static_cast<size_t>(id)]) {
                        free = false;
                        break;
                    }
                }
                if (free) {
                    start = s;
                    break;
                }
            }
            if (start < 0) {
                error = LineError(d.file, d.lineNo,
                                 "no room for atlas '" + decl.name + "' (" +
                                 std::to_string(count) + " tiles) in ids 1..255");
                return false;
            }
        } else if (start + count - 1 > 255) {
            error = LineError(d.file, d.lineNo,
                             "atlas '" + decl.name +
                             "' start:N puts tiles out of range 1..255");
            return false;
        }
        for (int id = start; id < start + count; ++id) {
            if (used[static_cast<size_t>(id)]) {
                error = LineError(d.file, d.lineNo,
                                 "atlas '" + decl.name + "': id " +
                                 std::to_string(id) +
                                 " already used (overlapping start range)");
                return false;
            }
        }
        for (int id = start; id < start + count; ++id)
            used[static_cast<size_t>(id)] = true;

        d.decl.startId = start;
        d.decl.tileCount = count;
    }
    return true;
}

// __map__ (TDD §5.2): легенда символ=ID или символ=name:tile (именованный
// атлас, TDD §5.6) или символ=имя-сущности (G=guard), затем ASCII-карта.
// Символы сущностей в карте — пол (0) + сущность в центре клетки; они
// мержатся с __entities__ (TDD §5.3).
bool ParseMap(const Section& section, WorldMap& map,
              const std::vector<AtlasDecl>& atlases,
              std::vector<Entity>& mapEntities,
              std::vector<std::string>& warnings, std::string& error)
{
    (void)warnings;
    std::map<char, int> wallLegend;
    std::map<char, std::string> entityLegend;
    std::vector<SourceLine> rows;

    for (const SourceLine& line : section.lines) {
        const std::string t = Trim(line.text);
        if (t.empty())
            continue;

        char symbol = 0;
        int id = 0;
        if (ParseLegend(t, symbol, id)) {
            // X=123 — raw-ID текстуры.
            if (!rows.empty()) {
                error = LineError(section.file, line.no,
                        ": legend must come before map rows");
                return false;
            }
            wallLegend[symbol] = id;
            continue;
        }

        const size_t eq = t.find('=');
        if (eq != std::string::npos) {
            const std::string left = Trim(t.substr(0, eq));
            const std::string right = Trim(t.substr(eq + 1));
            if (left.size() == 1 && right.find(':') != std::string::npos) {
                // X=name:tile — ссылка на именованный атлас (TDD §5.6).
                if (!rows.empty()) {
                    error = LineError(section.file, line.no,
                            ": legend must come before map rows");
                    return false;
                }
                if (!ResolveLegendValue(right, atlases, section.file, line.no, id, error))
                    return false;
                wallLegend[left[0]] = id;
                continue;
            }
            // Легенда сущности: G=guard (declarative presets: любое
            // валидное имя типа — встроенный или произвольный).
            const std::string lowerRight = ToLower(right);
            if (left.size() != 1 || !IsValidEntityTypeName(lowerRight)) {
                error = LineError(section.file, line.no,
                        ": bad legend '" + t +
                        "' (expected symbol=0..255, symbol=name:tile "
                        "or symbol=entity type name)");
                return false;
            }
            if (!rows.empty()) {
                error = LineError(section.file, line.no,
                        ": legend must come before map rows");
                return false;
            }
            entityLegend[left[0]] = lowerRight;
            continue;
        }

        rows.push_back(line);
    }

    if (rows.empty()) {
        error = "__map__ has no map rows";
        return false;
    }

    const int width = static_cast<int>(Trim(rows[0].text).size());
    const int height = static_cast<int>(rows.size());
    if (width <= 0 || width > kMaxMapDim || height > kMaxMapDim) {
        error = "map size " + std::to_string(width) + "x" + std::to_string(height) +
                " exceeds limit 256x256";
        return false;
    }

    WorldMap result;
    result.w = width;
    result.h = height;
    result.cells.assign(static_cast<size_t>(width) * height, 0);

    for (int y = 0; y < height; ++y) {
        const std::string row = Trim(rows[static_cast<size_t>(y)].text);
        if (static_cast<int>(row.size()) != width) {
            error = LineError(section.file, rows[static_cast<size_t>(y)].no,
                    ": map row has " + std::to_string(row.size()) +
                    " cells, expected " + std::to_string(width));
            return false;
        }
        for (int x = 0; x < width; ++x) {
            const char c = row[static_cast<size_t>(x)];
            int id = 0;
            auto wallIt = wallLegend.find(c);
            auto entityIt = entityLegend.find(c);
            if (wallIt != wallLegend.end()) {
                id = wallIt->second;
            } else if (entityIt != entityLegend.end()) {
                // Сущность стоит на полу: клетка — 0.
                Entity e;
                e.type = entityIt->second;
                e.x = static_cast<float>(x) + 0.5f;
                e.y = static_cast<float>(y) + 0.5f;
                mapEntities.push_back(std::move(e));
            } else if (!IsHexDigit(c, id)) {
                if (c == '.')
                    id = 0;
                else {
                    error = LineError(section.file, rows[static_cast<size_t>(y)].no,
                            ", col " + std::to_string(x + 1) +
                            ": unknown map char '" + std::string(1, c) +
                            "' (not in legend, not 0-9A-F, not '.')");
                    return false;
                }
            }
            result.cells[static_cast<size_t>(y) * width + x] =
                static_cast<uint8_t>(id);
        }
    }

    map = std::move(result);
    return true;
}

bool ParseTextures(const Section& section, std::vector<CodeTexture>& textures,
                   std::vector<std::string>& warnings, std::string& error)
{
    (void)warnings;
    size_t i = 0;
    while (i < section.lines.size()) {
        const SourceLine& line = section.lines[i];
        const std::string t = Trim(line.text);
        if (t.empty()) {
            ++i;
            continue;
        }

        const size_t eq = t.find('=');
        if (eq == std::string::npos) {
            error = LineError(section.file, line.no,
                    ": expected 'id = \"...\"' in __textures__");
            return false;
        }
        int id = 0;
        if (!ParseInt(Trim(t.substr(0, eq)), id) || id < 1 || id > 255) {
            error = LineError(section.file, line.no,
                    ": texture id must be 1..255");
            return false;
        }
        std::string rest = Trim(t.substr(eq + 1));
        if (rest.empty() || rest[0] != '"') {
            error = LineError(section.file, line.no,
                    ": expected opening quote in __textures__");
            return false;
        }
        rest.erase(0, 1);

        std::vector<std::string> content;
        bool closed = false;
        const size_t q = rest.find('"');
        if (q != std::string::npos) {
            const std::string after = Trim(rest.substr(q + 1));
            if (!after.empty()) {
                error = LineError(section.file, line.no,
                        ": trailing text after closing quote");
                return false;
            }
            content.push_back(rest.substr(0, q));
            closed = true;
        } else {
            if (!rest.empty())
                content.push_back(rest);
            ++i;
            while (i < section.lines.size()) {
                const SourceLine& raw = section.lines[i];
                const size_t q2 = raw.text.find('"');
                if (q2 != std::string::npos) {
                    const std::string after = Trim(raw.text.substr(q2 + 1));
                    if (!after.empty()) {
                        error = LineError(section.file, raw.no,
                                ": trailing text after closing quote");
                        return false;
                    }
                    content.push_back(raw.text.substr(0, q2));
                    closed = true;
                    break;
                }
                content.push_back(raw.text);
                ++i;
            }
        }
        if (!closed) {
            error = LineError(section.file, line.no,
                    ": unterminated string in __textures__");
            return false;
        }

        textures.push_back(CodeTexture{id, Dedent(content)});
        ++i;
    }
    return true;
}

// __entities__ (declarative presets, TDD §5.3): по одной декларации типа на
// строку:
//   type = kind [collide:on|off] [minimap:<0..15>]
//   kind: billboard | wall
// Не создаёт сущности — только объявляет, как выглядит тип (вид, коллизия,
// цвет точки на мини-карте). Экземпляры — в легенде __map__ и через
// SpawnEntity. Неверные строки — warning (не ошибка).
bool ParseEntities(const Section& section, std::vector<EntityDecl>& decls,
                   std::vector<std::string>& warnings, std::string& error)
{
    for (const SourceLine& line : section.lines) {
        std::string raw = line.text;
        const size_t hash = raw.find('#');
        if (hash != std::string::npos)
            raw = raw.substr(0, hash);
        const std::string t = Trim(raw);
        if (t.empty())
            continue;

        // Разбор на токены по пробельным символам.
        std::vector<std::string> tokens;
        size_t pos = 0;
        while (pos < t.size()) {
            while (pos < t.size() &&
                   std::isspace(static_cast<unsigned char>(t[pos])))
                ++pos;
            const size_t start = pos;
            while (pos < t.size() &&
                   !std::isspace(static_cast<unsigned char>(t[pos])))
                ++pos;
            if (pos > start)
                tokens.push_back(t.substr(start, pos - start));
        }
        if (tokens.empty())
            continue;

        // type = kind [collide:on|off] [minimap:<0..15>]
        //         [face:static-x|static-y|two]
        if (tokens.size() < 3 || tokens[1] != "=") {
            warnings.push_back(LineError(section.file, line.no,
                              ": bad __entities__ decl '" + t +
                              "' (expected 'type = kind [collide:on|off] "
                              "[minimap:0..15] [face:static-x|static-y|two]') "
                              "ignored"));
            continue;
        }
        const std::string type = ToLower(tokens[0]);
        if (!IsValidEntityTypeName(type)) {
            warnings.push_back(LineError(section.file, line.no,
                              ": invalid entity type name '" + type +
                              "' in __entities__ ignored"));
            continue;
        }
        const std::string kindStr = ToLower(tokens[2]);
        EntityDecl d;
        d.type = type;
        if (kindStr == "wall")
            d.kind = kEntityWall;
        else if (kindStr == "billboard")
            d.kind = kEntityBillboard;
        else {
            warnings.push_back(LineError(section.file, line.no,
                              ": unknown kind '" + kindStr +
                              "' in __entities__ decl '" + t + "' ignored "
                              "(expected billboard or wall)"));
            continue;
        }
        // collide: по умолчанию wall -> on, billboard -> off.
        d.collide = (d.kind == kEntityWall);
        d.minimapColor = 12; // белый (Sweetie16[12] = 0xFFF4F4F4)
        bool ok = true;
        for (size_t i = 3; i < tokens.size(); ++i) {
            const std::string tok = ToLower(tokens[i]);
            if (tok == "collide:on") {
                d.collide = true;
            } else if (tok == "collide:off") {
                d.collide = false;
            } else if (tok.rfind("minimap:", 0) == 0) {
                int v = 0;
                if (!ParseInt(tok.substr(8), v) || v < 0 || v > 15) {
                    warnings.push_back(LineError(section.file, line.no,
                                      ": bad minimap value '" + tok +
                                      "' in __entities__ decl '" + t +
                                      "' ignored (expected 0..15)"));
                    ok = false;
                    break;
                }
                d.minimapColor = static_cast<uint8_t>(v);
            } else if (tok.rfind("face:", 0) == 0) {
                const std::string v = tok.substr(5);
                if (v == "static-x")
                    d.face = kFaceStaticX;
                else if (v == "static-y")
                    d.face = kFaceStaticY;
                else if (v == "two")
                    d.face = kFaceTwo;
                else {
                    warnings.push_back(LineError(section.file, line.no,
                                      ": bad face value '" + tok +
                                      "' in __entities__ decl '" + t +
                                      "' ignored (expected static-x, "
                                      "static-y or two)"));
                    ok = false;
                    break;
                }
            } else {
                warnings.push_back(LineError(section.file, line.no,
                                  ": unknown option '" + tok +
                                  "' in __entities__ decl '" + t +
                                  "' ignored"));
                ok = false;
                break;
            }
        }
        if (!ok)
            continue; // вся декларация отклонена (битый параметр)
        // Дубликат типа в одном файле: последняя декларация побеждает.
        for (size_t i = 0; i < decls.size(); ++i)
            if (decls[i].type == d.type) {
                decls[i] = std::move(d);
                break;
            }
        decls.push_back(std::move(d));
    }
    return true;
}

// __sprites__ (TDD §5.7): по одной строке на тип сущности
//   type = raw ID (0..255)
//   type = name:tile  (именованный атлас из __atlases__)
// Маппинг по типу (guard, dog, ...), не по экземпляру. Phase 5c-4:
// синтаксис одной секции разбирает ParseSpriteSection (сырые значения);
// разрешение name:tile и дубликаты типов — в ResolveSpriteDecls ПОСЛЕ
// мержа всех файлов и назначения ID атласов.
bool ParseSpriteSection(const Section& section, std::vector<SpriteRaw>& out,
                        std::string& error)
{
    for (const SourceLine& line : section.lines) {
        std::string raw = line.text;
        const size_t hash = raw.find('#');
        if (hash != std::string::npos)
            raw = raw.substr(0, hash);
        const std::string t = Trim(raw);
        if (t.empty())
            continue;

        const size_t eq = t.find('=');
        if (eq == std::string::npos) {
            error = LineError(section.file, line.no,
                    ": expected 'type = ID' or 'type = name:tile' in __sprites__");
            return false;
        }
        const std::string type = ToLower(Trim(t.substr(0, eq)));
        const std::string value = Trim(t.substr(eq + 1));
        // Phase 5c-3: валидное имя типа — встроенный пресет или custom.
        if (!IsValidEntityTypeName(type)) {
            error = LineError(section.file, line.no,
                    ": invalid entity type name '" + type +
                    "' in __sprites__");
            return false;
        }
        SpriteRaw r;
        r.type = type;
        r.value = value;
        r.file = section.file;
        r.lineNo = line.no;
        out.push_back(std::move(r));
    }
    return true;
}

// Глобальное разрешение __sprites__ (Phase 5c-4): дубликаты типов во всём
// картридже — ошибка; name:tile разрешается по общему списку атласов.
bool ResolveSpriteDecls(const std::vector<SpriteRaw>& raws,
                        const std::vector<AtlasDecl>& atlases,
                        std::vector<SpriteDecl>& out, std::string& error)
{
    for (const SpriteRaw& r : raws) {
        for (const SpriteRaw& o : raws) {
            if (&o != &r && o.type == r.type) {
                error = LineError(r.file, r.lineNo,
                                 "duplicate sprite type '" + r.type +
                                 "' in __sprites__");
                return false;
            }
        }
        int id = 0;
        if (!ResolveLegendValue(r.value, atlases, r.file, r.lineNo, id, error)) {
            error = LineError(r.file, r.lineNo,
                    ": bad __sprites__ value '" + r.value +
                    "' (expected 0..255 or 'name:tile')");
            return false;
        }
        SpriteDecl d;
        d.type = r.type;
        d.textureId = id;
        out.push_back(std::move(d));
    }
    return true;
}

// __floors__/__ceilings__ (TDD §5.4): те же размеры, что __map__.
// Два вида (единообразно с __map__):
//   1) Легенда символ -> ID + сетка тех же размеров:
//        s = 10
//        w = 11
//        0sssssswwwwwwww0
//      Символы сетки: сначала легенда, затем hex 0-F как есть, '.' — 0.
//   2) FULL=<ID> — одна строка, все клетки один и тот же тайл.
// Пустая секция — палитровые default'ы на рендере (palette[0] / palette[8]).
bool ParsePlaneGrid(const Section& section, const WorldMap& map, bool hasMap,
                    const std::vector<AtlasDecl>& atlases,
                    std::vector<uint8_t>& grid, bool& hasGrid,
                    std::vector<std::string>& warnings, std::string& error)
{
    (void)warnings;
    std::vector<SourceLine> rows;
    int fullId = -1;
    int fullLineNo = 0;
    for (const SourceLine& line : section.lines) {
        std::string raw = line.text;
        const size_t hash = raw.find('#');
        if (hash != std::string::npos)
            raw = raw.substr(0, hash);
        const std::string t = Trim(raw);
        if (t.empty())
            continue;

        // Вид FULL: одна строка FULL=<ID> или FULL=<name:tile> (TDD §5.6).
        const size_t eq = t.find('=');
        if (eq != std::string::npos &&
            ToLower(Trim(t.substr(0, eq))) == "full") {
            const std::string val = Trim(t.substr(eq + 1));
            int id = 0;
            if (!ResolveLegendValue(val, atlases, section.file, line.no, id, error)) {
                error = LineError(section.file, line.no,
                        ": bad __" + section.name + "__ FULL value '" + val +
                        "' (expected 0..255 or 'name:tile')");
                return false;
            }
            fullId = id;
            fullLineNo = line.no;
            continue;
        }
        rows.push_back(SourceLine{line.no, t});
    }

    if (rows.empty()) {
        if (fullId < 0) {
            hasGrid = false; // секция без строк — палитровые default'ы
            return true;
        }
        // Вид FULL: все клетки одного ID.
        if (!hasMap) {
            error = LineError(section.file, fullLineNo,
                    ": __" + section.name + "__ requires __map__ "
                    "(no map to size against)");
            return false;
        }
        grid.assign(static_cast<size_t>(map.w) * map.h,
                    static_cast<uint8_t>(fullId));
        hasGrid = true;
        return true;
    }

    if (fullId >= 0) {
        error = LineError(section.file, rows[0].no,
                ": __" + section.name +
                "__: FULL cannot be combined with legend/grid rows");
        return false;
    }

    if (!hasMap) {
        error = LineError(section.file, rows[0].no,
                ": __" + section.name + "__ requires __map__ "
                "(no map to size against)");
        return false;
    }

    // Легенда символ -> ID или name:tile (TDD §5.6), до строк сетки.
    std::map<char, int> legend;
    std::vector<SourceLine> gridRows;
    for (const SourceLine& line : rows) {
        char symbol = 0;
        int id = 0;
        if (ParseLegend(line.text, symbol, id)) {
            if (!gridRows.empty()) {
                error = LineError(section.file, line.no,
                        ": legend must come before grid rows");
                return false;
            }
            legend[symbol] = id;
            continue;
        }
        const size_t eq = line.text.find('=');
        if (eq != std::string::npos) {
            const std::string left = Trim(line.text.substr(0, eq));
            const std::string right = Trim(line.text.substr(eq + 1));
            if (left.size() == 1 && right.find(':') != std::string::npos) {
                if (!gridRows.empty()) {
                    error = LineError(section.file, line.no,
                            ": legend must come before grid rows");
                    return false;
                }
                if (!ResolveLegendValue(right, atlases, section.file, line.no, id, error))
                    return false;
                legend[left[0]] = id;
                continue;
            }
        }
        gridRows.push_back(line);
    }

    if (gridRows.empty()) {
        error = "__" + section.name + "__ has no grid rows";
        return false;
    }

    const int width = static_cast<int>(gridRows[0].text.size());
    const int height = static_cast<int>(gridRows.size());
    if (width != map.w || height != map.h) {
        error = LineError(section.file, gridRows[0].no,
                ": __" + section.name + "__ is " +
                std::to_string(width) + "x" + std::to_string(height) +
                " but __map__ is " + std::to_string(map.w) + "x" +
                std::to_string(map.h));
        return false;
    }

    grid.assign(static_cast<size_t>(map.w) * map.h, 0);
    for (int y = 0; y < height; ++y) {
        const std::string row = gridRows[static_cast<size_t>(y)].text;
        for (int x = 0; x < width; ++x) {
            const char c = row[static_cast<size_t>(x)];
            int id = 0;
            auto it = legend.find(c);
            if (it != legend.end()) {
                id = it->second;
            } else if (!IsHexDigit(c, id)) {
                if (c == '.')
                    id = 0;
                else {
                    error = LineError(section.file, gridRows[static_cast<size_t>(y)].no,
                            ", col " + std::to_string(x + 1) +
                            ": bad __" + section.name + "__ char '" +
                            std::string(1, c) +
                            "' (expected legend symbol or 0-9A-F or '.')");
                    return false;
                }
            }
            grid[static_cast<size_t>(y) * map.w + x] = static_cast<uint8_t>(id);
        }
    }
    hasGrid = true;
    return true;
}

bool ParseSections(const std::string& text, const std::string& file,
                   std::vector<Section>& sections, std::string& error)
{
    // Снять UTF-8 BOM, если он есть (файл мог быть сохранён редактором).
    size_t start = 0;
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF)
        start = 3;

    int lineNo = 0;
    Section* current = nullptr;
    size_t pos = start;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        std::string line = (nl == std::string::npos)
                         ? text.substr(pos)
                         : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        ++lineNo;

        std::string name;
        if (IsSectionHeader(line, name)) {
            for (const Section& s : sections) {
                if (s.name == name) {
                    error = LineError(file, lineNo,
                                     "duplicate section __" + name + "__");
                    return false;
                }
            }
            Section s;
            s.name = name;
            s.headerLine = lineNo;
            s.file = file;
            sections.push_back(std::move(s));
            current = &sections.back();
        } else if (current) {
            current->lines.push_back(SourceLine{lineNo, line});
        } else if (!Trim(line).empty()) {
            // До первой секции разрешены только комментарии '#'.
            if (Trim(line)[0] != '#') {
                error = LineError(file, lineNo, "text outside any __section__");
                return false;
            }
        }

        if (nl == std::string::npos)
            break;
        pos = nl + 1;
    }
    return true;
}

const Section* FindSection(const std::vector<Section>& sections, const std::string& name)
{
    for (const Section& s : sections)
        if (s.name == name)
            return &s;
    return nullptr;
}

// __spawn__ (Phase 5c-4): строки "x: N" / "y: N" / "angle: N".
// Неизвестный ключ — warning; нечисловое значение — ошибка.
bool ParseSpawnSection(const Section& section, Level& out,
                       std::vector<std::string>& warnings, std::string& error)
{
    for (const SourceLine& line : section.lines) {
        std::string raw = line.text;
        const size_t hash = raw.find('#');
        if (hash != std::string::npos)
            raw = raw.substr(0, hash);
        const std::string t = Trim(raw);
        if (t.empty())
            continue;
        const size_t colon = t.find(':');
        if (colon == std::string::npos) {
            error = LineError(section.file, line.no,
                    ": expected 'x: N' / 'y: N' / 'angle: N' in __spawn__");
            return false;
        }
        const std::string key = ToLower(Trim(t.substr(0, colon)));
        const std::string value = Trim(t.substr(colon + 1));
        float v = 0.0f;
        if (!ParseFloat(value, v)) {
            error = LineError(section.file, line.no,
                    ": bad number '" + value + "' in __spawn__");
            return false;
        }
        if (key == "x") {
            out.spawnX = v;
            out.hasSpawn = true;
        } else if (key == "y") {
            out.spawnY = v;
            out.hasSpawn = true;
        } else if (key == "angle") {
            out.spawnAngle = v;
            out.hasSpawn = true;
        } else {
            warnings.push_back(LineError(section.file, line.no,
                                         "unknown __spawn__ key '" + key +
                                         "' ignored"));
        }
    }
    return true;
}

// __levels__ (Phase 5c-4, только в корне):
//   start = имя
//   имя = путь.tslvl
// Имена — идентификаторы 1..32. Дубликат имени — ошибка; 'start' обязателен
// и должен ссылаться на объявленное имя; лимит 64 уровней.
bool ParseLevelsSection(const Section& section, std::vector<LevelDecl>& out,
                        std::string& startLevel,
                        std::vector<std::string>& warnings, std::string& error)
{
    (void)warnings;
    bool hasStart = false;
    for (const SourceLine& line : section.lines) {
        std::string raw = line.text;
        const size_t hash = raw.find('#');
        if (hash != std::string::npos)
            raw = raw.substr(0, hash);
        const std::string t = Trim(raw);
        if (t.empty())
            continue;
        const size_t eq = t.find('=');
        if (eq == std::string::npos) {
            error = LineError(section.file, line.no,
                    ": expected 'name = file.tslvl' or 'start = name' in __levels__");
            return false;
        }
        const std::string left = Trim(t.substr(0, eq));
        const std::string right = Trim(t.substr(eq + 1));
        if (left == "start") {
            if (hasStart) {
                error = LineError(section.file, line.no,
                        ": duplicate 'start' in __levels__");
                return false;
            }
            if (!IsValidLevelName(right)) {
                error = LineError(section.file, line.no,
                        ": bad level name '" + right + "' in 'start = ...'");
                return false;
            }
            startLevel = right;
            hasStart = true;
            continue;
        }
        if (!IsValidLevelName(left)) {
            error = LineError(section.file, line.no,
                    ": bad level name '" + left + "'");
            return false;
        }
        if (right.empty()) {
            error = LineError(section.file, line.no,
                    ": level '" + left + "' has no file path");
            return false;
        }
        for (const LevelDecl& d : out) {
            if (d.name == left) {
                error = LineError(section.file, line.no,
                        ": duplicate level name '" + left + "'");
                return false;
            }
        }
        if (out.size() >= 64) {
            error = LineError(section.file, line.no,
                    ": too many levels in __levels__ (limit 64)");
            return false;
        }
        out.push_back(LevelDecl{left, right});
    }
    if (out.empty()) {
        error = FileError(section.file, "__levels__ is empty");
        return false;
    }
    if (!hasStart) {
        error = FileError(section.file, "__levels__: 'start' is required");
        return false;
    }
    for (const LevelDecl& d : out) {
        if (d.name == startLevel)
            return true;
    }
    error = FileError(section.file,
                      "__levels__: start '" + startLevel +
                      "' does not reference a declared level");
    return false;
}

// Phase 5c-4: контекст разбора корня + включённых фрагментов.
struct CartridgeBuild
{
    std::string baseDir;
    std::vector<std::string> stack;      // стек рекурсии __include__ (resolved-пути)
    std::set<std::string> seen;          // все прочитанные фрагменты
    size_t fileCount = 0;                // сколько фрагментов прочитано
    int depth = 0;                       // текущая глубина вложенности
    bool hasMeta = false;
    Meta meta;
    Section rootCodeSection;             // __code__ корня (корень всегда первым)
    bool hasRootCode = false;
    std::vector<CodePart> codeParts;     // фрагменты depth-first по порядку
    std::vector<AtlasDeclInfo> atlasDecls;
    std::vector<CodeTexture> textures;
    std::vector<SpriteRaw> spriteRaws;
    std::vector<LevelDecl> levels;
    std::string startLevel;
    std::vector<MusicSource> music;   // __music__ (корень первым, затем фрагменты)
    std::vector<std::string> sourceFiles; // resolved-пути фрагментов (без корня/уровней)
    std::vector<std::string> warnings;
    // Секции мира корня: разбираются ПОСЛЕ назначения ID атласов.
    std::vector<Section> rootWorldSections;
};

// Рекурсивный разбор одного файла (корень или .tsinc-фрагмент) с учётом
// роли: whitelist секций зависит от isRoot (Phase 5c-4).
bool ParseSourceFile(const std::string& text, const std::string& file,
                     const std::string& fileDir, bool isRoot,
                     CartridgeBuild& build, std::string& error)
{
    std::vector<Section> sections;
    if (!ParseSections(text, file, sections, error))
        return false;

    for (const Section& section : sections) {
        const std::string& name = section.name;

        if (name == "include") {
            for (const SourceLine& line : section.lines) {
                std::string raw = line.text;
                const size_t hash = raw.find('#');
                if (hash != std::string::npos)
                    raw = raw.substr(0, hash);
                const std::string t = Trim(raw);
                if (t.empty())
                    continue;

                // Абсолютный путь: "/...", "\..." или "X:..." (диск).
                std::string resolved;
                if (!t.empty() && (t[0] == '/' || t[0] == '\\'))
                    resolved = t;
                else if (t.size() >= 2 && t[1] == ':')
                    resolved = t;
                else
                    resolved = fileDir + t;

                const bool inStack =
                    std::find(build.stack.begin(), build.stack.end(), resolved)
                    != build.stack.end();
                if (inStack) {
                    error = LineError(file, line.no, "include cycle: " + resolved);
                    return false;
                }
                if (build.seen.count(resolved)) {
                    build.warnings.push_back(LineError(file, line.no,
                                                      "repeated include skipped: " +
                                                      resolved));
                    continue;
                }
                if (build.depth + 1 > 8) {
                    error = LineError(file, line.no,
                                     "include depth exceeded (limit 8): " +
                                     resolved);
                    return false;
                }
                if (build.fileCount + 1 > 64) {
                    error = LineError(file, line.no,
                                     "too many included files (limit 64): " +
                                     resolved);
                    return false;
                }
                std::string fragText;
                if (!ReadSourceFile(resolved, fragText, error)) {
                    error = LineError(file, line.no, error);
                    return false;
                }
                build.fileCount++;
                build.depth++;
                build.stack.push_back(resolved);
                build.seen.insert(resolved);
                build.sourceFiles.push_back(resolved);
                const bool ok = ParseSourceFile(fragText, resolved,
                                               FileDir(resolved), false,
                                               build, error);
                build.depth--;
                build.stack.pop_back();
                if (!ok)
                    return false;
            }
            continue;
        }

        if (name == "meta") {
            if (!isRoot) {
                error = LineError(file, section.headerLine,
                                 "__meta__ is allowed only in the root .tsrc");
                return false;
            }
            if (build.hasMeta) {
                error = LineError(file, section.headerLine,
                                 "duplicate __meta__");
                return false;
            }
            if (!ParseMeta(section, build.meta, build.warnings, error))
                return false;
            build.hasMeta = true;
        } else if (name == "code") {
            if (isRoot) {
                // Корень всегда первым в конкатенации кода.
                build.rootCodeSection = section;
                build.hasRootCode = true;
            } else {
                CodePart part;
                part.file = file;
                for (size_t i = 0; i < section.lines.size(); ++i) {
                    part.text += section.lines[i].text;
                    if (i + 1 < section.lines.size())
                        part.text.push_back('\n');
                }
                build.codeParts.push_back(std::move(part));
            }
        } else if (name == "atlases") {
            if (!ParseAtlasSection(section, fileDir.c_str(), build.atlasDecls,
                                  build.warnings, error))
                return false;
        } else if (name == "textures") {
            std::vector<CodeTexture> fragTextures;
            if (!ParseTextures(section, fragTextures, build.warnings, error))
                return false;
            build.textures.insert(build.textures.end(),
                                 fragTextures.begin(), fragTextures.end());
        } else if (name == "sprites") {
            if (!ParseSpriteSection(section, build.spriteRaws, error))
                return false;
        } else if (name == "music") {
            // __music__ (шаг 6a): разрешена в корне .tsrc и в .tsinc-фрагментах
            // (как __atlases__/__sprites__), но не в .tslvl. Порядок
            // сохраняется: корень первым, затем фрагменты depth-first.
            // Тексты собираются здесь; разбор в SongLibrary делает
            // engine (ParseSongs) — парсер .tsrc не знает нот/волн.
            MusicSource src;
            src.file = file;
            src.firstLine = section.headerLine + 1;
            for (size_t i = 0; i < section.lines.size(); ++i) {
                src.text += section.lines[i].text;
                if (i + 1 < section.lines.size())
                    src.text.push_back('\n');
            }
            build.music.push_back(std::move(src));
        } else if (name == "levels") {
            if (!isRoot) {
                error = LineError(file, section.headerLine,
                                 "__levels__ is allowed only in the root .tsrc");
                return false;
            }
            if (!build.levels.empty()) {
                error = LineError(file, section.headerLine,
                                 "duplicate __levels__");
                return false;
            }
            if (!ParseLevelsSection(section, build.levels, build.startLevel,
                                   build.warnings, error))
                return false;
        } else if (name == "map" || name == "entities" ||
                   name == "floors" || name == "ceilings") {
            if (!isRoot) {
                error = LineError(file, section.headerLine,
                                 "__" + name +
                                 "__ is allowed only in the root .tsrc or a "
                                 ".tslvl level file");
                return false;
            }
            // Разбор откладываем: нужен разрешённый список атласов.
            build.rootWorldSections.push_back(section);
        } else if (name == "spawn") {
            error = LineError(file, section.headerLine,
                             "__spawn__ is allowed only in a .tslvl level file");
            return false;
        } else {
            build.warnings.push_back(LineError(file, section.headerLine,
                                              "unknown section __" + name +
                                              "__ skipped"));
        }
    }
    return true;
}

} // namespace


// Declarative presets: эффективные декларации = inherited + own (own
// побеждает по типу).
std::vector<EntityDecl> MergeDecls(
        const std::vector<EntityDecl>& inherited,
        const std::vector<EntityDecl>& own)
{
    std::vector<EntityDecl> merged;
    for (const EntityDecl& d : inherited)
        merged.push_back(d);
    for (const EntityDecl& d : own) {
        bool found = false;
        for (EntityDecl& m : merged) {
            if (m.type == d.type) { m = d; found = true; break; }
        }
        if (!found)
            merged.push_back(d);
    }
    return merged;
}

// Разрешает kind/solid/face/minimapColor каждой сущности по эффективным
// декларациям. Недекларированный тип -> billboard/collide:off/billboard-face/
// белый + warning.
static void ResolveEntitiesDecls(std::vector<Entity>& entities,
                                 const std::vector<EntityDecl>& effective,
                                 std::vector<std::string>& warnings,
                                 const char* file)
{
    for (Entity& e : entities) {
        const EntityDecl* d = nullptr;
        for (const EntityDecl& cand : effective)
            if (cand.type == e.type) { d = &cand; break; }
        if (d) {
            e.kind = d->kind;
            e.solid = d->collide;
            e.face = d->face;
            e.minimapColor = d->minimapColor;
        } else {
            e.kind = kEntityBillboard;
            e.solid = false;
            e.face = kFaceBillboard;
            e.minimapColor = 12;
            warnings.push_back(std::string(file ? file : "") +
                              ": entity type '" + e.type +
                              "' has no declaration "
                              "(default billboard/collide:off/white)");
        }
    }
}

bool ParseLevel(const std::string& text, Level& out, std::string& error,
                const char* baseDir,
                const std::vector<AtlasDecl>& inheritedAtlases,
                const std::vector<EntityDecl>& inheritedDecls,
                const char* fileName)
{
    error.clear();
    out = Level{};
    const std::string label = fileName ? fileName : "level.tslvl";
    (void)baseDir; // в уровне нет файлов: легенды разрешаются по inheritedAtlases

    std::vector<Section> sections;
    if (!ParseSections(text, label, sections, error))
        return false;

    for (const Section& s : sections) {
        if (s.name == "spawn" || s.name == "map" || s.name == "entities" ||
            s.name == "floors" || s.name == "ceilings")
            continue;
        if (s.name == "code" || s.name == "atlases" || s.name == "textures" ||
            s.name == "sprites" || s.name == "include" || s.name == "meta" ||
            s.name == "levels" || s.name == "music") {
            error = LineError(label, s.headerLine,
                              "__" + s.name +
                              "__ is not allowed in a level file — declare it "
                              "in the root .tsrc or a .tsinc fragment");
            return false;
        }
        out.warnings.push_back(LineError(label, s.headerLine,
                                         "unknown section __" + s.name +
                                         "__ skipped"));
    }

    const Section* mapSection = FindSection(sections, "map");
    if (!mapSection) {
        error = FileError(label, "__map__ is required in a level file");
        return false;
    }
    if (!ParseMap(*mapSection, out.map, inheritedAtlases, out.entities,
                   out.warnings, error))
        return false;

    if (const Section* entitiesSection = FindSection(sections, "entities")) {
        if (!ParseEntities(*entitiesSection, out.decls, out.warnings, error))
            return false;
    }
    if (out.entities.size() > static_cast<size_t>(EntityStore::kMaxEntities)) {
        error = FileError(label, "too many entities: " +
                            std::to_string(out.entities.size()) +
                            " (limit " + std::to_string(EntityStore::kMaxEntities) +
                            ")");
        return false;
    }
    // Declarative presets: разрешаем kind/solid/minimap по эффективным
    // декларациям (inherited + own).
    ResolveEntitiesDecls(out.entities, MergeDecls(inheritedDecls, out.decls),
                         out.warnings, label.c_str());

    if (const Section* floorsSection = FindSection(sections, "floors")) {
        if (!ParsePlaneGrid(*floorsSection, out.map, true, inheritedAtlases,
                            out.floors, out.hasFloors, out.warnings, error))
            return false;
    }
    if (const Section* ceilingsSection = FindSection(sections, "ceilings")) {
        if (!ParsePlaneGrid(*ceilingsSection, out.map, true, inheritedAtlases,
                            out.ceilings, out.hasCeilings, out.warnings, error))
            return false;
    }

    if (const Section* spawnSection = FindSection(sections, "spawn")) {
        if (!ParseSpawnSection(*spawnSection, out, out.warnings, error))
            return false;
    }
    return true;
}

bool LoadLevelFile(const char* path, Level& out, std::string& error,
                   const std::vector<AtlasDecl>& inheritedAtlases,
                    const std::vector<EntityDecl>& inheritedDecls)
{
    error.clear();
    if (!path) {
        error = "null path";
        return false;
    }
    std::string text;
    if (!ReadSourceFile(path, text, error))
        return false;
    const std::string dir = FileDir(path);
    return ParseLevel(text, out, error, dir.c_str(), inheritedAtlases,
                      inheritedDecls, path);
}

bool ParseCartridge(const std::string& text, Cartridge& out, std::string& error,
                    const char* baseDir)
{
    error.clear();
    CartridgeBuild build;
    build.baseDir = baseDir ? baseDir : "";

    const std::string rootFile = "main.tsrc";
    if (!ParseSourceFile(text, rootFile, build.baseDir, true, build, error))
        return false;

    if (!build.hasMeta) {
        error = FileError(rootFile, "missing mandatory section __meta__");
        return false;
    }
    if (!build.hasRootCode && build.codeParts.empty()) {
        error = FileError(rootFile, "missing mandatory section __code__");
        return false;
    }

    Cartridge cart;
    cart.meta = build.meta;
    cart.warnings = build.warnings;
    cart.sourceFiles = build.sourceFiles;
    cart.levels = build.levels;
    cart.startLevel = build.startLevel;
    cart.music = build.music; // __music__: корень первым, затем фрагменты

    // Код: корень первым, затем фрагменты depth-first (уже в порядке).
    if (build.hasRootCode) {
        CodePart part;
        part.file = rootFile;
        for (size_t i = 0; i < build.rootCodeSection.lines.size(); ++i) {
            part.text += build.rootCodeSection.lines[i].text;
            if (i + 1 < build.rootCodeSection.lines.size())
                part.text.push_back('\n');
        }
        build.codeParts.insert(build.codeParts.begin(), std::move(part));
    }
    for (size_t i = 0; i < build.codeParts.size(); ++i) {
        cart.code += build.codeParts[i].text;
        if (i + 1 < build.codeParts.size())
            cart.code.push_back('\n');
    }
    cart.codeParts = build.codeParts;

    // Глобальное назначение ID атласов (корень первым — ID стабильны).
    if (!ResolveAtlasIds(build.atlasDecls, cart.meta, cart.warnings, error))
        return false;
    for (const AtlasDeclInfo& d : build.atlasDecls)
        cart.atlases.push_back(d.decl);

    // Дубликаты ID в __textures__ всех файлов.
    for (size_t i = 0; i < build.textures.size(); ++i) {
        for (size_t j = i + 1; j < build.textures.size(); ++j) {
            if (build.textures[i].id == build.textures[j].id) {
                error = FileError(rootFile,
                                 "duplicate __textures__ id " +
                                 std::to_string(build.textures[i].id));
                return false;
            }
        }
    }
    cart.textures = build.textures;

    // Разрешение спрайтов по общему списку атласов.
    if (!ResolveSpriteDecls(build.spriteRaws, cart.atlases, cart.sprites, error))
        return false;

    // Мировые секции корня — после назначения ID атласов.
    const Section* mapSection = nullptr;
    const Section* entitiesSection = nullptr;
    const Section* floorsSection = nullptr;
    const Section* ceilingsSection = nullptr;
    for (const Section& s : build.rootWorldSections) {
        if (s.name == "map")
            mapSection = &s;
        else if (s.name == "entities")
            entitiesSection = &s;
        else if (s.name == "floors")
            floorsSection = &s;
        else if (s.name == "ceilings")
            ceilingsSection = &s;
    }

    if (mapSection) {
        if (!ParseMap(*mapSection, cart.map, cart.atlases, cart.entities,
                       cart.warnings, error))
            return false;
    } else {
        cart.map = MakeDemoMap();
        cart.mapFromDemo = true;
        cart.warnings.push_back("no __map__: using built-in demo map 8x8");
    }

    if (entitiesSection) {
        if (!ParseEntities(*entitiesSection, cart.decls, cart.warnings, error))
            return false;
    }
    if (cart.entities.size() > static_cast<size_t>(EntityStore::kMaxEntities)) {
        error = FileError(rootFile, "too many entities: " +
                           std::to_string(cart.entities.size()) +
                           " (limit " + std::to_string(EntityStore::kMaxEntities) +
                           ")");
        return false;
    }
    // Declarative presets: разрешаем kind/solid/minimap по декларациям корня.
    ResolveEntitiesDecls(cart.entities, cart.decls, cart.warnings,
                         rootFile.c_str());

    if (floorsSection) {
        if (!ParsePlaneGrid(*floorsSection, cart.map, !cart.mapFromDemo,
                            cart.atlases, cart.floors, cart.hasFloors,
                            cart.warnings, error))
            return false;
    }
    if (ceilingsSection) {
        if (!ParsePlaneGrid(*ceilingsSection, cart.map, !cart.mapFromDemo,
                            cart.atlases, cart.ceilings, cart.hasCeilings,
                            cart.warnings, error))
            return false;
    }

    out = std::move(cart);
    return true;
}

bool LoadCartridge(const char* path, Cartridge& out, std::string& error)
{
    error.clear();
    if (!path) {
        error = "null path";
        return false;
    }
    // Чтение через VFS: каталог или .tsol (шаг 5c-7). baseDir ниже остаётся
    // логическим префиксом путей картриджа ("levels/..."), для архива он
    // нормализуется в VFS.
    std::string text;
    if (!vfs::ReadFile(path, text, error)) {
        if (error.empty())
            error = std::string("cannot read ") + path;
        return false;
    }
    // baseDir — каталог картриджа (пути atlas PNG).
    const std::string pathStr(path);
    const size_t slash = pathStr.find_last_of("/\\");
    // С завершающим разделителем (ResolveAtlasPath конкатенирует baseDir + file).
    // Без каталоговой части путь относительный — картридж лежит в CWD.
    const std::string baseDir =
        (slash == std::string::npos) ? "./" : pathStr.substr(0, slash + 1);
    return ParseCartridge(text, out, error, baseDir.c_str());
}

std::string ResolveAtlasPath(const std::string& baseDir, const std::string& file)
{
    if (!file.empty() && (file[0] == '/' || file[0] == '\\'))
        return file;
    if (file.size() >= 2 && file[1] == ':')
        return file; // "C:\..." или "C:/..."
    if (baseDir.empty())
        return file;
    return baseDir + file;
}


