// Headless-тест парсера .tsrc (Phase 4a).
//
// Сборка через CMake: цель test_tsrc (src/tsrc.cpp).
// Запуск: ctest -C Release  (или напрямую test_tsrc.exe)
//
// Проверяем: обязательные __meta__/__code__, значения meta и defaults,
// легенду и числовые ID > 15, '.' = 0, ошибки с номером строки, лимит
// 256x256, отсутствие __map__ (демо-карта + warning), BOM/CRLF,
// неизвестные секции/ключи, __textures__ (multiline + dedent),
// __entities__ (declarative presets: type = kind [collide:on|off]
// [minimap:0..15], без позиций; inline-легенда G=guard),
// __floors__/__ceilings__ (размер = __map__, легенда символ -> ID, FULL,
// default'ы без сетки) и
// __atlases__ (Phase 4d): PNG/ASCII-декларации, авто/явные startId,
// ссылки name:tile в легендах, конфликты ID.

#include "music.h"
#include "tsrc.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool ok, const char* what)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failures;
}

bool Contains(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

bool Parse(const std::string& text, Cartridge& out, std::string& error)
{
    out = Cartridge{};
    error.clear();
    return ParseCartridge(text, out, error);
}

const char* kCode = "void update(float dt) {}\n";

// Минимальный валидный картридж с подставляемыми meta/map/code.
std::string MakeCartridge(const std::string& metaExtra = "",
                          const std::string& map = "",
                          const std::string& code = kCode,
                          const std::string& extraSection = "")
{
    std::string text = "__meta__\ntitle: Demo\napi: 1\n";
    text += metaExtra;
    text += "__code__\n";
    text += code;
    text += map;
    text += extraSection;
    return text;
}

// Блок тайлов для ascii-атласа: N строк по N hex-символов.
std::string HexBlock(int n, const char* hexRow)
{
    std::string s;
    for (int i = 0; i < n; ++i) {
        s += hexRow;
        s += "\n";
    }
    return s;
}

bool ParseOk(const std::string& text, Cartridge& out, const char* what)
{
    std::string error;
    const bool ok = Parse(text, out, error);
    if (!ok) {
        std::printf("      parse error: %s\n", error.c_str());
        Check(false, what);
    } else {
        Check(true, what);
    }
    return ok;
}

bool ParseFails(const std::string& text, const char* needle, const char* what)
{
    Cartridge out;
    std::string error;
    const bool ok = Parse(text, out, error);
    if (ok) {
        std::printf("      unexpectedly parsed\n");
        Check(false, what);
        return false;
    }
    if (!Contains(error, needle)) {
        std::printf("      error was: %s\n", error.c_str());
        Check(false, what);
        return false;
    }
    Check(true, what);
    return true;
}

// --- Минимальный PNG-энкодер (RGBA8, фиксированный Huffman-блок) ---
// Синтетические атласы для тестов __atlases__: все пиксели одного цвета.

uint32_t Crc32(const uint8_t* d, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= d[i];
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (-(c & 1u)));
    }
    return c ^ 0xFFFFFFFFu;
}

uint32_t Adler32(const uint8_t* d, size_t n)
{
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; ++i) {
        a = (a + d[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

void PutBE32(std::vector<uint8_t>& v, uint32_t x)
{
    v.push_back(uint8_t(x >> 24)); v.push_back(uint8_t(x >> 16));
    v.push_back(uint8_t(x >> 8));  v.push_back(uint8_t(x));
}

// Чанк PNG: длина (BE), тип, данные, CRC32(тип+данные).
void PushChunk(std::vector<uint8_t>& v, const char type[4],
               const uint8_t* data, size_t n)
{
    PutBE32(v, uint32_t(n));
    for (int i = 0; i < 4; ++i)
        v.push_back(uint8_t(type[i]));
    std::vector<uint8_t> crcin;
    crcin.insert(crcin.end(), v.end() - 4, v.end()); // тип
    crcin.insert(crcin.end(), data, data + n);
    v.insert(v.end(), data, data + n);
    PutBE32(v, Crc32(crcin.data(), crcin.size()));
}

std::vector<uint8_t> MakeTestPng(int w, int h,
                                 uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
    for (size_t i = 0; i < size_t(w) * h; ++i) {
        rgba[i * 4 + 0] = r;
        rgba[i * 4 + 1] = g;
        rgba[i * 4 + 2] = b;
        rgba[i * 4 + 3] = a;
    }

    // Сканлайны с байтом фильтра 0.
    std::vector<uint8_t> raw;
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        const uint8_t* row = rgba.data() + size_t(y) * w * 4;
        raw.insert(raw.end(), row, row + w * 4);
    }

    std::vector<uint8_t> out;
    const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    out.insert(out.end(), sig, sig + 8);

    std::vector<uint8_t> ihdr;
    PutBE32(ihdr, uint32_t(w));
    PutBE32(ihdr, uint32_t(h));
    ihdr.push_back(8); // глубина 8 бит
    ihdr.push_back(6); // color type: RGBA
    ihdr.push_back(0); // сжатие
    ihdr.push_back(0); // фильтр
    ihdr.push_back(0); // interlace
    PushChunk(out, "IHDR", ihdr.data(), ihdr.size());

    // IDAT: zlib-обёртка + один фиксированный Huffman-блок (BFINAL=1, BTYPE=01).
    // Коды фиксированной таблицы RFC 1951: литералы 0..143 -> 8 бит
    // (0x30+лит), 144..255 -> 9 бит (0x190+(лит-144)), EOB (256) -> 7 бит.
    struct BitWriter {
        std::vector<uint8_t> bytes;
        int acc = 0;      // накопленные биты
        int cnt = 0;      // сколько бит в acc
        void PutBits(uint32_t bits, int n)
        {
            acc |= int(bits) << cnt;
            cnt += n;
            while (cnt >= 8) {
                bytes.push_back(uint8_t(acc & 0xFF));
                acc >>= 8;
                cnt -= 8;
            }
        }
        void Flush()
        {
            if (cnt > 0) {
                bytes.push_back(uint8_t(acc & 0xFF));
                acc = 0;
                cnt = 0;
            }
        }
    };
    BitWriter bw;
    bw.PutBits(1, 1);  // BFINAL
    bw.PutBits(0b01, 2); // BTYPE: fixed Huffman
    for (uint8_t byte : raw) {
        if (byte <= 143)
            bw.PutBits(0x30 + byte, 8);
        else
            bw.PutBits(0x190 + (byte - 144), 9);
    }
    bw.PutBits(0x00, 7); // EOB (код 256)
    bw.Flush();

    std::vector<uint8_t> idat;
    idat.push_back(0x78); // zlib header: CMF
    idat.push_back(0x01); // CF: no compression, FCHECK ok
    idat.insert(idat.end(), bw.bytes.begin(), bw.bytes.end());
    PutBE32(idat, Adler32(raw.data(), raw.size()));
    PushChunk(out, "IDAT", idat.data(), idat.size());
    PushChunk(out, "IEND", nullptr, 0);
    return out;
}

bool WriteFile(const std::string& path, const std::vector<uint8_t>& data)
{
    std::ofstream out(path, std::ios::binary);
    if (!out)
        return false;
    out.write(reinterpret_cast<const char*>(data.data()), data.size());
    return out.good();
}

bool WriteText(const std::string& path, const std::string& text)
{
    std::ofstream out(path, std::ios::binary);
    if (!out)
        return false;
    out.write(text.data(), text.size());
    return out.good();
}

// ASCII-тайл 16x16: brick-паттерн или шахматка.
std::string MakeTile16(bool checker)
{
    std::string s;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x)
            s.push_back(checker ? ((x + y) % 2 ? 'f' : '0')
                                : (((x >> 2) ^ (y >> 2)) & 1) ? 'f' : '0');
        s.push_back('\n');
    }
    return s;
}

// Как ParseFails, но с baseDir (для __atlases__-тестов с файлами на диске).
bool ParseFailsDir(const std::string& text, const char* dir,
                    const char* needle, const char* what)
{
    Cartridge out;
    std::string error;
    const bool ok = ParseCartridge(text, out, error, dir);
    if (ok) {
        std::printf("      unexpectedly parsed\n");
        Check(false, what);
        return false;
    }
    if (!Contains(error, needle)) {
        std::printf("      error was: %s\n", error.c_str());
        Check(false, what);
        return false;
    }
    Check(true, what);
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    // --- 1. Полный валидный картридж: meta с inline-комментарием,
    // легенда с ID > 15, '.' = 0.
    {
        const std::string text = MakeCartridge(
            "author: Me\nversion: 1.2\natlas_tile: 32\nbpm: 90\n",
            "__map__\n#=1\nG=20\n####\n#G.#\n####\n");
        Cartridge c;
        if (ParseOk(text, c, "valid cartridge parses")) {
            Check(c.meta.title == "Demo", "meta: title");
            Check(c.meta.author == "Me", "meta: author");
            Check(c.meta.version == "1.2", "meta: version");
            Check(c.meta.api == 1, "meta: api=1");
            Check(c.meta.atlasTile == 32, "meta: atlas_tile=32");
            Check(c.meta.bpm == 90, "meta: bpm=90");
            Check(Contains(c.code, "void update(float dt)"), "code: update extracted");
            Check(!c.mapFromDemo, "map: comes from __map__, not demo");
            Check(c.map.w == 4 && c.map.h == 3, "map: 4x3 parsed");
            Check(c.map.At(0, 0) == 1, "map: '#' legend -> id 1");
            Check(c.map.At(1, 1) == 20, "map: 'G' legend -> id 20 (>15)");
            Check(c.map.At(2, 1) == 0, "map: '.' -> 0");
            Check(c.warnings.empty(), "valid cartridge: no warnings");
        }
    }

    // --- 2. Defaults: atlas_tile=64, bpm=120, api=1; без __map__ —
    // демо-карта 8x8 и warning.
    {
        const std::string text = MakeCartridge();
        Cartridge c;
        if (ParseOk(text, c, "minimal meta+code parses")) {
            Check(c.meta.atlasTile == 64, "defaults: atlas_tile=64");
            Check(c.meta.bpm == 120, "defaults: bpm=120");
            Check(c.meta.api == 1, "defaults: api=1");
            Check(c.mapFromDemo, "no __map__: demo map used");
            Check(c.map.w == 8 && c.map.h == 8, "no __map__: demo map is 8x8");
            Check(c.map.At(3, 4) == 5 && c.map.At(5, 2) == 5,
                  "no __map__: demo columns present");
            Check(!c.warnings.empty(), "no __map__: warning recorded");
        }
    }

    // --- 3. Обязательные секции.
    ParseFails("__code__\nvoid update(float dt) {}\n",
               "missing mandatory section __meta__",
               "missing __meta__ is an error");
    ParseFails("__meta__\ntitle: X\n",
               "missing mandatory section __code__",
               "missing __code__ is an error");
    ParseFails("",
               "missing mandatory section __meta__",
               "empty file is an error");
    ParseFails("just text\n",
               "text outside any __section__",
               "text outside sections is an error");

    // --- 4. Битая ширина карты: ошибка содержит номер строки.
    {
        Cartridge c;
        std::string error;
        const std::string text = MakeCartridge(
            "", "__map__\n#=1\n####\n###\n####\n");
        Check(!Parse(text, c, error), "ragged map row fails");
        if (!Contains(error, "line ") || !Contains(error, "expected 4"))
            std::printf("      error was: %s\n", error.c_str());
        Check(Contains(error, "line ") && Contains(error, "expected 4"),
              "ragged map row: error has line number and expected width");
    }

    // --- 5. Лимит 256x256.
    {
        std::string row(257, '1');
        const std::string text = MakeCartridge("", "__map__\n" + row + "\n");
        ParseFails(text, "256", "map wider than 256 is an error");
    }

    // --- 6. Символ вне легенды и вне 0-9A-F.
    {
        Cartridge c;
        std::string error;
        const std::string text = MakeCartridge(
            "", "__map__\n#=1\n####\n#X.#\n####\n");
        Check(!Parse(text, c, error), "unknown map char fails");
        if (!Contains(error, "line ") || !Contains(error, "unknown map char 'X'"))
            std::printf("      error was: %s\n", error.c_str());
        Check(Contains(error, "line ") && Contains(error, "unknown map char 'X'"),
              "unknown map char: error has line number");
    }

    // --- 7. Легенда только до строк карты.
    ParseFails(MakeCartridge("", "__map__\n####\n#=1\n"),
               "legend must come before map rows",
               "legend after map rows is an error");

    // --- 8. Легенда: числовой ID или имя типа сущности (TDD §5.2,
    //     Phase 5c-3: валидное имя — пресет или custom).
    ParseFails(MakeCartridge("", "__map__\nG=1abc\n####\n"),
               "bad legend",
               "invalid entity type name in legend is an error");
    ParseFails(MakeCartridge("", "__map__\nG=a b\n####\n"),
               "bad legend",
               "entity type name with space is an error");
    ParseFails(MakeCartridge("", "__map__\nAB=1\n####\n"),
               "bad legend",
               "legend symbol must be one character");
    {
        // Custom-тип в легенде принимается; недекларированный тип ->
        // дефолт billboard/off/white + warning "has no declaration".
        const std::string text = MakeCartridge(
            "", "__map__\n#=1\nG=dragon\n####\n#G.#\n####\n");
        Cartridge c;
        std::string error;
        const bool ok = Parse(text, c, error);
        Check(ok, "entity legend G=dragon parses");
        if (ok) {
            Check(c.entities.size() == 1, "entity legend: one custom entity");
            if (c.entities.size() == 1) {
                Check(c.entities[0].type == "dragon",
                      "entity legend: custom type kept");
                Check(c.entities[0].kind == kEntityBillboard &&
                      !c.entities[0].solid &&
                      c.entities[0].minimapColor == 12,
                      "entity legend: undeclared -> billboard/off/white");
            }
            bool warned = false;
            for (const std::string& w : c.warnings)
                if (Contains(w, "has no declaration"))
                    warned = true;
            Check(warned, "entity legend: undeclared type warned");
        }
    }
    {
        const std::string text = MakeCartridge(
            "", "__map__\n#=1\nG=guard\n####\n#G.#\n####\n");
        Cartridge c;
        if (ParseOk(text, c, "entity legend G=guard parses")) {
            Check(c.map.At(1, 1) == 0, "entity legend: cell under entity is floor");
            Check(c.entities.size() == 1, "entity legend: one entity from map");
            if (c.entities.size() == 1) {
                Check(c.entities[0].type == "guard", "entity legend: type guard");
                Check(c.entities[0].x == 1.5f && c.entities[0].y == 1.5f,
                      "entity legend: position at cell center");
            }
        }
    }

    // --- 9. BOM + CRLF.
    {
        const std::string text =
            "\xEF\xBB\xBF__meta__\r\n"
            "title: BOM\r\n"
            "api: 1\r\n"
            "__code__\r\n"
            "void update(float dt) {}\r\n";
        Cartridge c;
        if (ParseOk(text, c, "UTF-8 BOM + CRLF parses")) {
            Check(c.meta.title == "BOM", "BOM/CRLF: meta value clean");
            Check(Contains(c.code, "void update(float dt)"),
                  "BOM/CRLF: code clean");
        }
    }

    // --- 10. Неизвестный meta-ключ и неизвестная секция — warning, не ошибка.
    {
        const std::string text = MakeCartridge(
            "unknown_key: 1\n", "",
            kCode, "__bogus__\nG=guard\n_=1\n");
        Cartridge c;
        if (ParseOk(text, c, "unknown key/section do not fail the parse")) {
            bool metaWarning = false;
            bool sectionWarning = false;
            for (const std::string& w : c.warnings) {
                if (Contains(w, "unknown __meta__ key 'unknown_key'"))
                    metaWarning = true;
                if (Contains(w, "unknown section __bogus__ skipped"))
                    sectionWarning = true;
            }
            Check(metaWarning, "unknown meta key -> warning");
            Check(sectionWarning, "unknown section -> warning + skip");
        }
    }

    // --- 11. Валидация meta.
    ParseFails(MakeCartridge("atlas_tile: 33\n"),
               "atlas_tile must be 8/16/32/64",
               "bad atlas_tile is an error");
    ParseFails(MakeCartridge("bpm: 0\n"),
               "bpm must be",
               "bad bpm is an error");
    ParseFails(MakeCartridge("api: 2\n"),
               "unsupported api",
               "unsupported api is an error");
    ParseFails(MakeCartridge("api: nope\n"),
               "bad api value",
               "non-numeric api is an error");

    // --- 12. Дубликат секции.
    ParseFails("__meta__\ntitle: A\n__meta__\ntitle: B\n__code__\n",
               "duplicate section __meta__",
               "duplicate section is an error");

    // --- 13. __textures__: id = "..." с многострочным содержимым и dedent.
    {
        std::string rows;
        for (int y = 0; y < 16; ++y) {
            rows += "    0123456789ABCDEF";
            if (y == 15)
                rows += "\"";
            rows += "\n";
        }
        const std::string text =
            "__meta__\ntitle: T\napi: 1\n"
            "__code__\nvoid update(float dt) {}\n"
            "__textures__\n1 = \"\n" + rows;

        Cartridge c;
        if (ParseOk(text, c, "__textures__ multiline parses")) {
            Check(c.textures.size() == 1, "__textures__: one texture");
            if (c.textures.size() == 1) {
                Check(c.textures[0].id == 1, "__textures__: id 1");
                const std::string& ascii = c.textures[0].ascii;
                int lines = 0;
                size_t start = 0;
                bool widthOk = true;
                while (start <= ascii.size()) {
                    size_t nl = ascii.find('\n', start);
                    std::string line = (nl == std::string::npos)
                        ? ascii.substr(start) : ascii.substr(start, nl - start);
                    if (!line.empty()) {
                        ++lines;
                        if (line.size() != 16)
                            widthOk = false;
                    }
                    if (nl == std::string::npos)
                        break;
                    start = nl + 1;
                }
                Check(lines == 16, "__textures__: 16 non-empty rows");
                Check(widthOk, "__textures__: common indentation removed");
                Check(Contains(ascii, "0123456789ABCDEF"),
                      "__textures__: content preserved");
            }
        }
    }

    ParseFails("__meta__\ntitle: T\n__code__\nvoid update(float dt) {}\n"
               "__textures__\n1 = \"0123456789ABCDEF\n",
               "unterminated string",
               "unterminated __textures__ string is an error");

    // --- 13b. __entities__ (TDD §5.3): declarative presets
    //     "type = kind [collide:on|off] [minimap:0..15]", комментарии.
    //     Не создаёт сущности — только декларации типов (позиции — в легенде
    //     __map__ и через SpawnEntity).
    {
        const std::string text = MakeCartridge(
            "", "", kCode,
            "__entities__\n"
            "# guard near spawn\n"
            "guard = billboard collide:off minimap:2\n"
            "door = wall collide:on minimap:4\n"
            "barrel = billboard collide:on minimap:14\n");
        Cartridge c;
        if (ParseOk(text, c, "__entities__ parses")) {
            Check(c.decls.size() == 3, "__entities__: 3 decls");
            Check(c.entities.empty(),
                  "__entities__: no instances created");
            bool hasGuard = false, hasDoor = false, hasBarrel = false;
            for (const EntityDecl& d : c.decls) {
                if (d.type == "guard") {
                    hasGuard = true;
                    Check(d.kind == kEntityBillboard && !d.collide &&
                          d.minimapColor == 2,
                          "__entities__: guard billboard/off/2");
                }
                if (d.type == "door") {
                    hasDoor = true;
                    Check(d.kind == kEntityWall && d.collide &&
                          d.minimapColor == 4,
                          "__entities__: door wall/on/4");
                }
                if (d.type == "barrel") {
                    hasBarrel = true;
                    Check(d.kind == kEntityBillboard && d.collide &&
                          d.minimapColor == 14,
                          "__entities__: barrel billboard/on/14");
                }
            }
            Check(hasGuard && hasDoor && hasBarrel,
                  "__entities__: all decls present");
        }
    }

    // --- 13d. __entities__: face:<static-x|static-y|two> — ориентация
    //     биллборд-спрайта (TDD §5.7); по умолчанию billboard; битое
    //     значение — warning + отклонение декларации.
    {
        const std::string text = MakeCartridge(
            "", "", kCode,
            "__entities__\n"
            "sign = billboard face:static-x\n"
            "post = billboard face:static-y\n"
            "cross = billboard face:two\n"
            "plain = billboard\n");
        Cartridge c;
        if (ParseOk(text, c, "__entities__ with face parses")) {
            Check(c.decls.size() == 4, "face: 4 decls");
            for (const EntityDecl& d : c.decls) {
                if (d.type == "sign")
                    Check(d.face == kFaceStaticX, "face: static-x parsed");
                if (d.type == "post")
                    Check(d.face == kFaceStaticY, "face: static-y parsed");
                if (d.type == "cross")
                    Check(d.face == kFaceTwo, "face: two parsed");
                if (d.type == "plain")
                    Check(d.face == kFaceBillboard, "face: default billboard");
            }
        }

        const std::string bad = MakeCartridge(
            "", "", kCode,
            "__entities__\n"
            "bad = billboard face:diagonal\n");
        Cartridge c2;
        std::string error;
        if (Parse(bad, c2, error)) {
            Check(c2.decls.empty(), "face: bad value rejects the decl");
            bool warned = false;
            for (const std::string& w : c2.warnings)
                if (Contains(w, "bad face value"))
                    warned = true;
            Check(warned, "face: bad value warning");
        } else {
            std::printf("      parse error: %s\n", error.c_str());
            Check(false, "face: bad value does not fail the parse");
        }
    }

    // --- 13c. __entities__: битые строки деклараций — warning, не ошибка.
    //     'guard billboard' (без '='), '1abc = wall' (недопустимое имя),
    //     'door = spaceship' (неизвестный kind),
    //     'key = billboard minimap:99' (minimap > 15).
    {
        const std::string text = MakeCartridge(
            "", "", kCode,
            "__entities__\n"
            "guard billboard\n"
            "1abc = wall\n"
            "door = spaceship\n"
            "key = billboard minimap:99\n");
        Cartridge c;
        std::string error;
        if (Parse(text, c, error)) {
            // Все четыре строки битые -> деклараций нет.
            Check(c.decls.empty(),
                  "bad __entities__ decls: none stored");
            int badDecl = 0, invalidName = 0, unknownKind = 0,
                badMinimap = 0;
            for (const std::string& w : c.warnings) {
                if (Contains(w, "bad __entities__ decl"))
                    ++badDecl;
                if (Contains(w, "invalid entity type name"))
                    ++invalidName;
                if (Contains(w, "unknown kind"))
                    ++unknownKind;
                if (Contains(w, "bad minimap value"))
                    ++badMinimap;
            }
            Check(badDecl == 1, "bad __entities__ decls: 'guard billboard'");
            Check(invalidName == 1, "bad __entities__ decls: invalid name");
            Check(unknownKind == 1, "bad __entities__ decls: unknown kind");
            Check(badMinimap == 1, "bad __entities__ decls: bad minimap");
        } else {
            std::printf("      parse error: %s\n", error.c_str());
            Check(false, "bad __entities__ decls do not fail the parse");
        }
    }

    // --- 13e. __floors__/__ceilings__ (TDD §5.4): сетки размеров __map__,
    // hex-символы как есть.
    {
        const std::string text = MakeCartridge(
            "", "__map__\n#=1\n####\n#..#\n####\n",
            kCode,
            "__floors__\n1111\n1001\n1111\n"
            "__ceilings__\n# ceiling\n2222\n2002\n2222\n");
        Cartridge c;
        if (ParseOk(text, c, "__floors__/__ceilings__ parse")) {
            Check(c.hasFloors && c.hasCeilings, "plane grids: has* flags set");
            Check(c.floors.size() == 12 && c.ceilings.size() == 12,
                  "plane grids: size == map w*h");
            Check(c.floors[1 * 4 + 1] == 0 && c.floors[1 * 4 + 2] == 0,
                  "plane grids: floor row 1 is 00");
            Check(c.ceilings[1 * 4 + 1] == 0 && c.ceilings[2 * 4 + 2] == 2,
                  "plane grids: ceiling values");
        }
    }

    // --- 13h. Легенда символ -> ID (как в __map__) + '.' — 0, и вид FULL.
    {
        const std::string text = MakeCartridge(
            "", "__map__\n#=1\n####\n#..#\n####\n",
            kCode,
            "__floors__\ns = 10\nw = 11\n.0ss\nww1w\n0000\n"
            "__ceilings__\nFULL=45\n");
        Cartridge c;
        if (ParseOk(text, c, "plane legend + FULL parse")) {
            Check(c.hasFloors && c.hasCeilings, "legend/FULL: has* flags set");
            Check(c.floors.size() == 12, "legend: floor grid size == map w*h");
            Check(c.floors[0 * 4 + 0] == 0 && c.floors[0 * 4 + 1] == 0,
                  "legend: '.' and '0' are 0");
            Check(c.floors[0 * 4 + 2] == 10 && c.floors[0 * 4 + 3] == 10,
                  "legend: 's' -> 10");
            Check(c.floors[1 * 4 + 0] == 11 && c.floors[1 * 4 + 2] == 1,
                  "legend: 'w' -> 11, '1' as-is");
            Check(c.ceilings.size() == 12, "FULL: ceiling grid size == map w*h");
            bool all45 = true;
            for (uint8_t v : c.ceilings)
                if (v != 45) { all45 = false; break; }
            Check(all45, "FULL=45: all cells are 45");
        }
    }

    // --- 13i. FULL + строки сетки / легенда после сетки / FULL вне
    // диапазона — ошибки.
    ParseFails(MakeCartridge(
                 "", "__map__\n#=1\n####\n#..#\n####\n", kCode,
                 "__ceilings__\nFULL=45\n1111\n"),
               "cannot be combined",
               "FULL + grid rows is an error");
    ParseFails(MakeCartridge(
                 "", "__map__\n#=1\n####\n#..#\n####\n", kCode,
                 "__floors__\n1111\n1001\ns = 10\n1111\n"),
               "legend must come before grid rows",
               "legend after grid rows is an error");
    ParseFails(MakeCartridge(
                 "", "__map__\n#=1\n####\n#..#\n####\n", kCode,
                 "__floors__\nFULL=256\n"),
               "bad __floors__ FULL value",
               "FULL value out of range is an error");

    // --- 13f. __floors__/__ceilings__: размер не совпадает / нет __map__ /
    // символ вне 0-F — ошибка.
    ParseFails(MakeCartridge(
                 "", "__map__\n#=1\n####\n#..#\n####\n", kCode,
                 "__floors__\n111\n"),
               "but __map__ is 4x3",
               "floors grid size mismatch is an error");
    ParseFails(MakeCartridge(
                 "", "", kCode, "__floors__\n1111\n"),
               "requires __map__",
               "__floors__ without __map__ is an error");
    ParseFails(MakeCartridge(
                 "", "__map__\n#=1\n####\n#..#\n####\n", kCode,
                 "__ceilings__\n1111\n10X1\n1111\n"),
               "bad __ceilings__ char 'X'",
               "non-hex char in __ceilings__ is an error");

    // --- 13g. Пустые __floors__/__ceilings__ — палитровые default'ы.
    {
        const std::string text = MakeCartridge(
            "", "__map__\n#=1\n####\n#..#\n####\n",
            kCode, "__floors__\n__ceilings__\n");
        Cartridge c;
        if (ParseOk(text, c, "empty plane sections parse")) {
            Check(!c.hasFloors && !c.hasCeilings,
                  "empty plane sections: has* false");
            Check(c.floors.empty() && c.ceilings.empty(),
                  "empty plane sections: grids empty");
        }
    }

    // --- 14. LoadCartridge: отсутствующий файл.
    {
        Cartridge c;
        std::string error;
        Check(!LoadCartridge("definitely_missing_cartridge.tsrc", c, error),
              "LoadCartridge: missing file fails");
        Check(Contains(error, "cannot read"), "LoadCartridge: clear error");
    }

    // --- 16. Spawn helper (map.h): (1,1) занята -> первая свободная клетка.
    {
        WorldMap map;
        map.w = 3;
        map.h = 2;
        map.cells = {
            1, 1, 1,
            1, 0, 1,
        };
        int x = -1;
        int y = -1;
        Check(FindFreeCell(map, x, y) && x == 1 && y == 1,
              "map.h: FindFreeCell finds first open cell");
    }

    // --- 18. __atlases__ (TDD §5.6): PNG/ASCII-декларации, startId,
    // ссылки name:tile в легендах, конфликты.
    // Default-атласа нет: атласы грузятся только по декларациям.
    {
        namespace fs = std::filesystem;
        const std::string dir = "tsrc_atlas_tmp";
        fs::remove_all(dir);
        fs::create_directories(dir);
        // CWD -> временный каталог: голое имя файла разрешается
        // относительно CWD (= dir), baseDir = "./".
        const fs::path prevCwd = fs::current_path();
        fs::current_path(dir);

        // Пути относительно CWD (уже == dir): без префикса каталога.
        const std::string aPath = "atlas_a.png"; // 256x256, tile 64 -> 16 тайлов
        const std::string bPath = "atlas_b.png"; // 64x32, tile 16 -> 8 тайлов
        const std::string dPath = "atlas.png";   // 128x64, tile 64 -> 2 тайла
        Check(WriteFile(aPath, MakeTestPng(256, 256, 200, 100, 50, 255)),
              "atlases: tmp atlas_a.png written");
        Check(WriteFile(bPath, MakeTestPng(64, 32, 50, 200, 100, 255)),
              "atlases: tmp atlas_b.png written");

        // baseDir "./" — пути разрешаются относительно CWD (= dir),
        // как в LoadCartridge (baseDir с завершающим разделителем).
        const std::string base = "./";
        auto ParseDir = [&](const std::string& text, Cartridge& out,
                            std::string& error) {
            out = Cartridge{};
            error.clear();
            const bool ok = ParseCartridge(text, out, error, base.c_str());
            if (!ok)
                std::printf("      parse error: %s\n", error.c_str());
            return ok;
        };

        // 18a. PNG-атлас: tileSize из meta, авто startId = 1.
        {
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("atlas_tile: 64\n", "", kCode,
                              "__atlases__\nwalls = atlas_a.png\n"),
                c, error);
            Check(ok, "atlases: PNG decl parses");
            if (ok) {
                Check(c.atlases.size() == 1, "atlases: one declaration");
                if (!c.atlases.empty()) {
                    const AtlasDecl& d = c.atlases[0];
                    Check(d.name == "walls" && !d.isAscii,
                          "atlases: name/isAscii");
                    Check(d.tileSize == 0, "atlases: tileSize unset -> from meta");
                    Check(d.startId == 1 && d.tileCount == 16,
                          "atlases: auto startId=1, 16 tiles");
                }
            }
        }

        // 18b. Явные tile:N и start:N; второй атлас — авто startId.
        {
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("atlas_tile: 64\n", "", kCode,
                              "__atlases__\n"
                              "walls = atlas_a.png\n"
                              "small = atlas_b.png tile:16 start:20\n"),
                c, error);
            Check(ok, "atlases: tile:N + start:N parse");
            if (ok) {
                Check(c.atlases.size() == 2, "atlases: two declarations");
                if (c.atlases.size() == 2) {
                    Check(c.atlases[0].startId == 1 &&
                          c.atlases[0].tileCount == 16,
                          "atlases: walls 1..16");
                    Check(c.atlases[1].name == "small" &&
                          c.atlases[1].tileSize == 16 &&
                          c.atlases[1].startId == 20 &&
                          c.atlases[1].tileCount == 8,
                          "atlases: small start:20, tile 16 -> 8 tiles");
                }
            }
        }

        // 18c. ASCII-атлас: 2 тайла 16x16, авто startId после PNG-атласа.
        {
            const std::string t1 = MakeTile16(false);
            const std::string t2 = MakeTile16(true);
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("atlas_tile: 64\n", "", kCode,
                              "__atlases__\n"
                              "walls = atlas_a.png\n"
                              "brick = ascii 16\n" + t1 + "\n" + t2 + "\n"),
                c, error);
            Check(ok, "atlases: ASCII decl parses");
            if (ok) {
                Check(c.atlases.size() == 2, "atlases: two declarations");
                if (c.atlases.size() == 2) {
                    const AtlasDecl& d = c.atlases[1];
                    Check(d.name == "brick" && d.isAscii && d.tileSize == 16,
                          "atlases: brick is ascii 16");
                    Check(d.tiles.size() == 2, "atlases: brick has 2 tiles");
                    Check(d.startId == 17 && d.tileCount == 2,
                          "atlases: brick auto startId=17");
                    if (d.tiles.size() == 2) {
                        // Парсер хранит N строк, склеенных '\n', без
                        // завершающего перевода строки.
                        const std::string t1e = t1.substr(0, t1.size() - 1);
                        const std::string t2e = t2.substr(0, t2.size() - 1);
                        Check(d.tiles[0] == t1e && d.tiles[1] == t2e,
                              "atlases: tile rows preserved");
                    }
                }
            }
        }

        // 18c2. ASCII-атлас 8x8 (Phase 5c-5a: спрайты меню/взрывов).
        {
            const std::string t8 = "88TTTTTT\n9988TTTT\n999988TT\n99999988\n"
                                  "88999999\n999999TT\n9999TTTT\n99TTTTTT\n";
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("atlas_tile: 64\n", "", kCode,
                              "__atlases__\narrow = ascii 8\n" + t8),
                c, error);
            Check(ok, "atlases: ASCII 8x8 decl parses");
            if (ok) {
                Check(c.atlases.size() == 1, "atlases: one declaration");
                if (c.atlases.size() == 1) {
                    const AtlasDecl& d = c.atlases[0];
                    Check(d.name == "arrow" && d.isAscii && d.tileSize == 8,
                          "atlases: arrow is ascii 8");
                    Check(d.tiles.size() == 1, "atlases: arrow has 1 tile");
                    Check(d.startId == 1 && d.tileCount == 1,
                          "atlases: arrow startId=1");
                    if (d.tiles.size() == 1)
                        Check(d.tiles[0] == t8.substr(0, t8.size() - 1),
                              "atlases: 8x8 tile rows preserved");
                }
            }
            // Размер 7 — по-прежнему ошибка.
            ParseFails(MakeCartridge("atlas_tile: 64\n", "", kCode,
                                     "__atlases__\nbad = ascii 7\n" + t8),
                       "tile size must be 8, 16 or 32",
                       "atlases: ascii 7 rejected");
        }

        // 18d. Ссылки name:tile в __map__/__floors__/__ceilings__ +
        // сырые ID рядом.
        {
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("atlas_tile: 64\n",
                              "__map__\n@=walls:1\nC=5\n"
                              "@@C@\n@..@\n@..@\n@@@@\n",
                              kCode,
                              "__atlases__\nwalls = atlas_a.png\n"
                              "__floors__\ns = walls:1\n"
                              "0000\n0s00\n0000\n0000\n"
                              "__ceilings__\nFULL=walls:8\n"),
                c, error);
            Check(ok, "atlases: legend refs parse");
            if (ok) {
                Check(c.map.cells[0] == 1 && c.map.cells[2] == 5,
                      "atlases: map @=walls:1 -> 1, C=5 raw -> 5");
                Check(c.hasFloors && c.floors.size() == 16 && c.floors[5] == 1,
                      "atlases: floors s=walls:1 -> 1");
                Check(c.hasCeilings && c.ceilings.size() == 16 &&
                      c.ceilings[0] == 8,
                      "atlases: ceilings FULL=walls:8 -> 8");
            }
        }

        // 18e. Конфликты -> ошибки загрузки.
        {
            // Дублирование имени.
            ParseFailsDir(
                MakeCartridge("atlas_tile: 64\n", "", kCode,
                              "__atlases__\n"
                              "walls = atlas_a.png\n"
                              "walls = atlas_b.png\n"),
                base.c_str(), "duplicate", "atlases: duplicate name rejected");
            // PNG-файл не найден.
            ParseFailsDir(
                MakeCartridge("atlas_tile: 64\n", "", kCode,
                              "__atlases__\nnope = missing.png\n"),
                base.c_str(), "not found", "atlases: missing PNG rejected");
            // Пересечение явных start-диапазонов.
            ParseFailsDir(
                MakeCartridge("atlas_tile: 64\n", "", kCode,
                              "__atlases__\n"
                              "a1 = atlas_a.png start:1\n"
                              "a2 = atlas_b.png tile:16 start:3\n"),
                base.c_str(), "already used",
                "atlases: overlapping explicit starts rejected");
            // Явный start:1 больше не конфликтует ни с чем (default-атласа
            // нет): обычный атлас получает ID 1..N.
            {
                Cartridge c;
                std::string error;
                const bool ok = ParseDir(
                    MakeCartridge("atlas_tile: 64\n", "", kCode,
                                  "__atlases__\nw = atlas_a.png start:1\n"),
                    c, error);
                Check(ok && c.atlases.size() == 1 &&
                      c.atlases[0].startId == 1 &&
                      c.atlases[0].tileCount == 16,
                      "atlases: explicit start:1 ok (no default atlas)");
            }
            // Неизвестный атлас в легенде.
            ParseFailsDir(
                MakeCartridge("atlas_tile: 64\n",
                              "__map__\n@=nope:1\n@@@@\n@..@\n@..@\n@@@@\n",
                              kCode,
                              "__atlases__\nwalls = atlas_a.png\n"),
                base.c_str(), "unknown atlas",
                "atlases: unknown atlas ref rejected");
            // Тайл вне диапазона атласа.
            ParseFailsDir(
                MakeCartridge("atlas_tile: 64\n",
                              "__map__\n@=walls:17\n@@@@\n@..@\n@..@\n@@@@\n",
                              kCode,
                              "__atlases__\nwalls = atlas_a.png\n"),
                base.c_str(), "has 16 tiles",
                "atlases: tile out of range rejected");
            // Диапазон не влезает в 1..255.
            ParseFailsDir(
                MakeCartridge("atlas_tile: 64\n", "", kCode,
                              "__atlases__\nbig = atlas_a.png start:250\n"),
                base.c_str(), "out of range",
                "atlases: start range beyond 255 rejected");
        }

        // 18f. 'name = atlas.png' — обычная декларация (default-атласа нет):
        // файл грузится только по декларации, авто startId = 1.
        {
            Check(WriteFile(dPath, MakeTestPng(128, 64, 100, 50, 200, 255)),
                  "atlases: tmp atlas.png written");
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("atlas_tile: 64\n", "", kCode,
                              "__atlases__\nwalls = atlas.png\n"),
                c, error);
            Check(ok, "atlases: atlas.png decl parses");
            if (ok) {
                Check(c.atlases.size() == 1,
                      "atlases: one declaration");
                if (!c.atlases.empty()) {
                    const AtlasDecl& d = c.atlases[0];
                    Check(d.name == "walls" && d.startId == 1 &&
                          d.tileCount == 2,
                          "atlases: atlas.png -> startId=1, 2 tiles");
                }
            }
        }

        fs::current_path(prevCwd);
        fs::remove_all(dir);
    }

    // --- 18i. __include__ (Phase 5c-4): фрагменты .tsinc — конкатенация
    // кода, сбор атласов, sourceFiles, цикл/повтор/глубина, ошибки.
    {
        namespace fs = std::filesystem;
        const std::string dir = "tsrc_include_tmp";
        fs::remove_all(dir);
        fs::create_directories(dir + "/frag");
        const fs::path prevCwd = fs::current_path();
        fs::current_path(dir);

        // Файлы-фрагменты.
        const bool filesOk =
            WriteText("frag/a.tsinc",
                      "__code__\nint FromA() { return 1; }\n"
                      "__atlases__\nbrick = ascii 16\n" +
                      HexBlock(16, "0123456789ABCDEF")) &&
            WriteText("frag/b.tsinc",
                      "__code__\nint FromB() { return 2; }\n") &&
            // Пути разрешаются от каталога включающего файла (frag/).
            WriteText("frag/loop1.tsinc",
                      "__include__\nloop2.tsinc\n"
                      "__code__\nint L1() { return 1; }\n") &&
            WriteText("frag/loop2.tsinc",
                      "__include__\nloop1.tsinc\n") &&
            WriteText("frag/atlasb.tsinc",
                      "__atlases__\nother = atlas_a.png start:1\n");
        Check(filesOk, "include: fragment files written");

        // baseDir "./" — пути разрешаются относительно CWD (= dir).
        const std::string base = "./";
        auto ParseDir = [&](const std::string& text, Cartridge& out,
                            std::string& error) {
            out = Cartridge{};
            error.clear();
            const bool ok = ParseCartridge(text, out, error, base.c_str());
            if (!ok)
                std::printf("      parse error: %s\n", error.c_str());
            return ok;
        };

        // a. Корень + include: код конкатенируется (корень первым),
        // sourceFiles заполняется, атласы фрагмента собираются.
        {
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("", "", kCode,
                              "__include__\nfrag/a.tsinc\nfrag/b.tsinc\n"),
                c, error);
            Check(ok, "include: root + 2 fragments parses");
            if (ok) {
                Check(c.sourceFiles.size() == 2, "include: sourceFiles = 2");
                Check(c.codeParts.size() == 3, "include: 3 code parts");
                if (c.codeParts.size() == 3) {
                    Check(c.codeParts[0].file == "main.tsrc" &&
                          Contains(c.codeParts[0].text,
                                  "void update(float dt)"),
                          "include: root code part first");
                    Check(Contains(c.codeParts[1].file, "frag/a.tsinc") &&
                          Contains(c.codeParts[1].text, "FromA"),
                          "include: part a after root");
                    Check(Contains(c.codeParts[2].file, "frag/b.tsinc") &&
                          Contains(c.codeParts[2].text, "FromB"),
                          "include: part b last");
                }
                Check(Contains(c.code, "FromA") && Contains(c.code, "FromB"),
                      "include: concatenated code has fragment funcs");
                Check(c.atlases.size() == 1 && c.atlases[0].name == "brick",
                      "include: atlas from fragment collected");
            }
        }

        // b. Нет файла include -> ошибка; старый картридж не меняется.
        {
            Cartridge c;
            std::string error;
            Check(ParseDir(MakeCartridge("", "", kCode,
                                        "__include__\nfrag/b.tsinc\n"),
                          c, error),
                  "include: good base parses");
            const std::string codeBefore = c.code;
            const size_t partsBefore = c.codeParts.size();
            // Без очистки c: ParseCartridge при ошибке не меняет out.
            error.clear();
            const bool ok = ParseCartridge(
                MakeCartridge("", "", kCode,
                              "__include__\nfrag/missing.tsinc\n"),
                c, error, base.c_str());
            if (!ok)
                std::printf("      parse error: %s\n", error.c_str());
            Check(!ok && Contains(error, "cannot read"),
                  "include: missing file fails");
            Check(c.code == codeBefore &&
                      c.codeParts.size() == partsBefore,
                  "include: failed parse leaves output unchanged");
        }

        // c. Цикл include -> ошибка.
        {
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("", "", kCode,
                              "__include__\nfrag/loop1.tsinc\n"),
                c, error);
            Check(!ok && Contains(error, "include cycle"),
                  "include: cycle fails");
        }

        // d. Повторный include вне стека -> warning + skip.
        {
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("", "", kCode,
                              "__include__\nfrag/b.tsinc\nfrag/b.tsinc\n"),
                c, error);
            Check(ok, "include: repeat parses");
            if (ok) {
                Check(c.sourceFiles.size() == 1, "include: repeat skipped");
                Check(c.codeParts.size() == 2, "include: no duplicate part");
                // Есть и демо-мап warning (нет __map__) — ищем по содержимому.
                bool hasRepeat = false;
                for (const std::string& w : c.warnings)
                    if (Contains(w, "repeated include skipped"))
                        hasRepeat = true;
                Check(hasRepeat, "include: repeat warning");
            }
        }

        // e. Глубина include > 8 -> ошибка.
        {
            bool allWritten = true;
            for (int i = 1; i <= 9; ++i) {
                std::string t;
                if (i < 9)
                    // Пути от каталога файла (frag/): без префикса frag/.
                    t = "__include__\nd" + std::to_string(i + 1) +
                        ".tsinc\n";
                allWritten = allWritten &&
                    WriteText("frag/d" + std::to_string(i) + ".tsinc", t);
            }
            Check(allWritten, "include: depth chain written");
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("", "", kCode,
                              "__include__\nfrag/d1.tsinc\n"),
                c, error);
            Check(!ok && Contains(error, "include depth exceeded"),
                  "include: depth limit fails");
        }

        // f. Дубликат имени атласа (корень + фрагмент) -> ошибка.
        {
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("", "", kCode,
                              "__atlases__\nbrick = ascii 16\n" +
                              HexBlock(16, "0123456789ABCDEF") +
                              "__include__\nfrag/a.tsinc\n"),
                c, error);
            Check(!ok && Contains(error, "duplicate atlas name"),
                  "include: duplicate atlas name fails");
        }

        // g. Пересечение start-диапазонов (корень + фрагмент) -> ошибка.
        {
            // PNG нужен и в dir (корень, baseDir "./"), и в frag/
            // (фрагмент, baseDir "./frag/").
            const std::vector<uint8_t> png =
                MakeTestPng(256, 256, 200, 100, 50, 255);
            Check(WriteFile("atlas_a.png", png) &&
                  WriteFile("frag/atlas_a.png", png),
                  "include: tmp atlas_a.png written (dir + frag)");
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("atlas_tile: 64\n", "", kCode,
                              "__atlases__\nwalls = atlas_a.png start:1\n"
                              "__include__\nfrag/atlasb.tsinc\n"),
                c, error);
            Check(!ok && Contains(error, "overlapping start range"),
                  "include: start overlap fails");
        }

        // h. __music__ в .tsinc-фрагменте (шаг 6a): текст секции
        //    собирается в c.music (корень первым, затем фрагменты);
        //    разбор песен делает engine (ParseSongs), не парсер .tsrc.
        {
            const bool written = WriteText("frag/m.tsinc",
                                          "__music__\nname=frag bpm=100 loop=1\n"
                                          "lead sq C4 . E4 . G4 . A4 .\n");
            Check(written, "include: music fragment written");
            Cartridge c;
            std::string error;
            const bool ok = ParseDir(
                MakeCartridge("", "", kCode,
                              "__include__\nfrag/m.tsinc\n"),
                c, error);
            Check(ok, "include: music fragment parses");
            if (ok) {
                Check(c.music.size() == 1 &&
                          Contains(c.music[0].text, "name=frag"),
                      "include: fragment __music__ collected");
                SongLibrary lib;
                std::vector<std::string> mwarn;
                std::string merr;
                Check(ParseSongs(c.music, 90, lib, mwarn, merr) &&
                         merr.empty() && lib.songs.size() == 1 &&
                         lib.songs[0].name == "frag" &&
                         lib.songs[0].bpm == 100 && lib.songs[0].loop &&
                         lib.songs[0].tracks.size() == 1,
                      "include: fragment song parsed (bpm=100, loop)");
            }
        }

        fs::current_path(prevCwd);
        fs::remove_all(dir);
    }

    // --- 19. __sprites__ (TDD §5.7): маппинг текстуры по типу сущности.
    {
        // 19a. Raw ID.
        {
            Cartridge c;
            std::string error;
            const bool ok = Parse(
                MakeCartridge("", "", kCode, "__sprites__\nguard = 7\n"),
                c, error);
            Check(ok, "sprites: raw ID parses");
            if (ok) {
                Check(c.sprites.size() == 1 &&
                      c.sprites[0].type == "guard" &&
                      c.sprites[0].textureId == 7,
                      "sprites: guard = 7");
            }
        }

        // 19b. Ссылка name:tile на ascii-атлас (auto startId = 1).
        {
            const std::string atlases =
                "__atlases__\nbrick = ascii 16\n" +
                HexBlock(16, "0123456789ABCDEF") + "\n" +
                HexBlock(16, "FEDCBA9876543210");
            Cartridge c;
            std::string error;
            const bool ok = Parse(
                MakeCartridge("", "", kCode,
                              atlases + "__sprites__\nguard = brick:2\n"),
                c, error);
            Check(ok, "sprites: name:tile parses");
            if (ok) {
                Check(c.atlases.size() == 1 &&
                      c.atlases[0].name == "brick" &&
                      c.atlases[0].startId == 1 &&
                      c.atlases[0].tileCount == 2,
                      "sprites: brick atlas (startId=1, 2 tiles)");
                Check(c.sprites.size() == 1 &&
                      c.sprites[0].type == "guard" &&
                      c.sprites[0].textureId == 2,
                      "sprites: guard = brick:2 -> ID 2");
            }
        }

        // 19c. Тип сущности: валидное имя — пресет или custom
        //     (Phase 5c-3); недопустимый синтаксис — ошибка.
        {
            Cartridge c;
            std::string error;
            const bool ok = Parse(MakeCartridge("", "", kCode,
                                               "__sprites__\ndragon = 7\n"),
                                  c, error);
            Check(ok, "sprites: custom type accepted");
            if (ok) {
                Check(c.sprites.size() == 1 &&
                      c.sprites[0].type == "dragon" &&
                      c.sprites[0].textureId == 7,
                      "sprites: dragon = 7 stored");
            }
            ParseFails(MakeCartridge("", "", kCode,
                                     "__sprites__\n1abc = 7\n"),
                        "invalid entity type name",
                        "sprites: invalid type name rejected");
            ParseFails(MakeCartridge("", "", kCode,
                                     "__sprites__\na b = 7\n"),
                        "invalid entity type name",
                        "sprites: type name with space rejected");
        }

        // 19d. Дубликат типа.
        {
            ParseFails(MakeCartridge("", "", kCode,
                                     "__sprites__\nguard = 7\nguard = 8\n"),
                       "duplicate",
                       "sprites: duplicate type rejected");
        }

        // 19e. Плохие значения.
        {
            ParseFails(MakeCartridge("", "", kCode,
                                     "__sprites__\nguard = 300\n"),
                       "bad __sprites__ value '300'",
                       "sprites: raw ID > 255 rejected");
            ParseFails(MakeCartridge("", "", kCode,
                                     "__sprites__\nguard = nope:1\n"),
                       "bad __sprites__ value 'nope:1'",
                       "sprites: unknown atlas rejected");
        }

        // 19f. Легенда D=door в __map__: сущность на полу, клетка = 0.
        {
            Cartridge c;
            std::string error;
            const bool ok = Parse(
                MakeCartridge("",
                              "__map__\nD=door\n1111\n1.D1\n1..1\n1111\n",
                              kCode),
                c, error);
            Check(ok, "map legend: D=door parses");
            if (ok) {
                // D в строке "1.D1" стоит при x=2 -> сущность (2.5, 1.5).
                Check(c.entities.size() == 1 &&
                      c.entities[0].type == "door" &&
                      c.entities[0].x == 2.5f &&
                      c.entities[0].y == 1.5f,
                      "map legend: door entity at (2.5, 1.5)");
                Check(c.map.cells[(size_t)1 * 4 + 2] == 0,
                      "map legend: door cell is floor (0)");
            }
        }

        // 19g. Декларация двери: 'door = wall collide:on minimap:4' ->
        //     wall-kind, collide on, minimap 4 (state задаётся в коде).
        {
            Cartridge c;
            std::string error;
            const bool ok = Parse(
                MakeCartridge("", "", kCode,
                              "__entities__\ndoor = wall collide:on minimap:4\n"),
                c, error);
            Check(ok, "entities-decl: door decl parses");
            if (ok) {
                Check(c.decls.size() == 1 &&
                      c.decls[0].type == "door" &&
                      c.decls[0].kind == kEntityWall &&
                      c.decls[0].collide &&
                      c.decls[0].minimapColor == 4,
                      "entities-decl: door wall/on/4");
            }
        }

    }

    // --- 16b. __music__ в .tslvl (шаг 6a) -> ошибка whitelist: секция
    //      разрешена только в корне .tsrc и в .tsinc-фрагментах.
    {
        Level lvl;
        std::string error;
        const bool ok = ParseLevel(
            "__map__\n@=1\n@@@@@@@@\n@......@\n@......@\n@......@\n"
            "@......@\n@......@\n@......@\n@@@@@@@@\n"
            "__music__\nname=bad bpm=120\nlead sq C4 . E4 .\n",
            lvl, error, nullptr, {});
        Check(!ok && Contains(error, "__music__ is not allowed in a level file"),
              "level: __music__ in .tslvl fails");
    }

    // --- 17. Реальный main.tsrc (передаётся CMake'ом) — валиден:
    // __levels__ + __include__, корневой __code__, без __map__ (fallback
    // demo-карта + warning). Уровни проверяются через LoadLevelFile.
    if (argc > 1) {
        namespace fs = std::filesystem;
        const fs::path baseDir = fs::path(argv[1]).parent_path();
        const std::string base = baseDir.string() + "/";

        Cartridge c;
        std::string error;
        if (LoadCartridge(argv[1], c, error)) {
            Check(true, "shipped main.tsrc loads");
            Check(c.meta.title == "TasySole Demo" &&
                      c.meta.atlasTile == 64,
                  "shipped main.tsrc: meta title/atlas_tile");
            Check(Contains(c.code, "void update(float dt)"),
                  "shipped main.tsrc: __code__ has update(float)");
            // __levels__: start = level1, два уровня.
            Check(c.levels.size() == 2 && c.startLevel == "level1",
                  "shipped main.tsrc: __levels__ start=level1, 2 decls");
            if (c.levels.size() == 2) {
                Check(c.levels[0].name == "level1" &&
                          c.levels[0].file == "levels/level1.tslvl",
                      "shipped main.tsrc: level1 decl");
                Check(c.levels[1].name == "level2" &&
                          c.levels[1].file == "levels/level2.tslvl",
                      "shipped main.tsrc: level2 decl");
            }
            // __include__: 5 фрагментов; world.tsinc без __code__,
            // поэтому кодовые части: корень + 4.
            Check(c.sourceFiles.size() == 5,
                  "shipped main.tsrc: 5 source files");
            Check(c.codeParts.size() == 5, "shipped main.tsrc: 5 code parts");
            if (c.codeParts.size() == 5) {
                Check(c.codeParts[0].file == "main.tsrc",
                      "shipped main.tsrc: root code part first");
                // Файлы фрагментов — resolved-пути (baseDir + имя).
                Check(Contains(c.codeParts[1].file, "logic/helpers.tsinc") &&
                          Contains(c.codeParts[2].file, "logic/enemies.tsinc") &&
                          Contains(c.codeParts[3].file, "logic/levels.tsinc") &&
                          Contains(c.codeParts[4].file, "logic/menus.tsinc"),
                      "shipped main.tsrc: fragment parts in order");
            }
            Check(Contains(c.code, "void UpdateGuards(float dt, float px, "
                                  "float py)") &&
                      Contains(c.code, "void CheckLevelExit(float px, float py)") &&
                      Contains(c.code, "void updatePause()") &&
                      Contains(c.code, "void restartGame()"),
                  "shipped main.tsrc: fragment code merged");
            // __atlases__ из atlases/world.tsinc: general = ascii 16
            // (13 тайлов, startId=1), floors = ascii 16 (3 тайла, startId=14),
            // wooden = ascii 16 (3 тайла, startId=17), sprites = ascii 16
            // (5 тайлов, startId=20), staff = ascii 16 (6 тайлов, startId=25),
            // arrow = ascii 8 (1 тайл, startId=31), boom = ascii 16 (2 тайла,
            // startId=32), npc = ascii 16 (6 тайлов, startId=34).
            Check(c.atlases.size() == 8, "shipped main.tsrc: 8 atlases");
            if (c.atlases.size() == 8) {
                Check(c.atlases[0].name == "general" && c.atlases[0].isAscii &&
                          c.atlases[0].tileSize == 16 &&
                          c.atlases[0].startId == 1 &&
                          c.atlases[0].tileCount == 13,
                       "shipped main.tsrc: general = ascii 16 (startId=1)");
                Check(c.atlases[1].name == "floors" && c.atlases[1].isAscii &&
                          c.atlases[1].tileSize == 16 &&
                          c.atlases[1].startId == 14 &&
                          c.atlases[1].tileCount == 3,
                       "shipped main.tsrc: floors = ascii 16 (startId=14)");
                Check(c.atlases[2].name == "wooden" && c.atlases[2].isAscii &&
                          c.atlases[2].tileSize == 16 &&
                          c.atlases[2].startId == 17 &&
                          c.atlases[2].tileCount == 3,
                       "shipped main.tsrc: wooden = ascii 16 (startId=17)");
                Check(c.atlases[3].name == "sprites" && c.atlases[3].isAscii &&
                          c.atlases[3].tileSize == 16 &&
                          c.atlases[3].startId == 20 &&
                          c.atlases[3].tileCount == 5,
                       "shipped main.tsrc: sprites = ascii 16 (startId=20)");
                Check(c.atlases[4].name == "staff" && c.atlases[4].isAscii &&
                          c.atlases[4].tileSize == 16 &&
                          c.atlases[4].startId == 25 &&
                          c.atlases[4].tileCount == 6,
                       "shipped main.tsrc: staff = ascii 16 (startId=25)");
                Check(c.atlases[5].name == "arrow" && c.atlases[5].isAscii &&
                          c.atlases[5].tileSize == 8 &&
                          c.atlases[5].startId == 31 &&
                          c.atlases[5].tileCount == 1,
                       "shipped main.tsrc: arrow = ascii 8 (startId=31)");
                Check(c.atlases[6].name == "boom" && c.atlases[6].isAscii &&
                          c.atlases[6].tileSize == 16 &&
                          c.atlases[6].startId == 32 &&
                          c.atlases[6].tileCount == 2,
                       "shipped main.tsrc: boom = ascii 16 (startId=32)");
                Check(c.atlases[7].name == "npc" && c.atlases[7].isAscii &&
                          c.atlases[7].tileSize == 16 &&
                          c.atlases[7].startId == 34 &&
                          c.atlases[7].tileCount == 6,
                       "shipped main.tsrc: npc = ascii 16 (startId=34)");
            }
            // __sprites__: guard -> 39 (npc:6), health -> 21 (sprites:2),
            // key -> 22 (sprites:3), door -> 12 (general:12), exit -> 24
            // (sprites:5), npc -> 37 (npc:4), wizard -> 38 (npc:5).
            Check(c.sprites.size() == 7, "shipped main.tsrc: 7 sprite decls");
            if (c.sprites.size() == 7) {
                Check(c.sprites[0].type == "guard" &&
                          c.sprites[0].textureId == 39,
                       "shipped main.tsrc: guard = npc:6");
                Check(c.sprites[1].type == "health" &&
                          c.sprites[1].textureId == 21,
                       "shipped main.tsrc: health = sprites:2");
                Check(c.sprites[2].type == "key" &&
                          c.sprites[2].textureId == 22,
                       "shipped main.tsrc: key = sprites:3");
                Check(c.sprites[3].type == "door" &&
                          c.sprites[3].textureId == 12,
                       "shipped main.tsrc: door = general:12");
                Check(c.sprites[4].type == "exit" &&
                          c.sprites[4].textureId == 24,
                       "shipped main.tsrc: exit = sprites:5");
                Check(c.sprites[5].type == "npc" &&
                          c.sprites[5].textureId == 37,
                       "shipped main.tsrc: npc = npc:4");
                Check(c.sprites[6].type == "wizard" &&
                          c.sprites[6].textureId == 38,
                       "shipped main.tsrc: wizard = npc:5");
            }
            // Без __map__ в корне — fallback demo-карта + warning.
            Check(c.mapFromDemo && c.map.w == 8 && c.map.h == 8,
                  "shipped main.tsrc: no root __map__ -> demo map");
            Check(c.warnings.size() == 1 &&
                      Contains(c.warnings[0], "no __map__: using built-in "
                                              "demo map 8x8"),
                  "shipped main.tsrc: exactly one fallback warning");
            // __music__ (шаг 6a): секция в корне собрана текстом;
            // песни menu/dungeon/win/dead разбираются через ParseSongs.
            Check(c.music.size() == 1 &&
                      Contains(c.music[0].text, "name=menu") &&
                      Contains(c.music[0].text, "name=dungeon") &&
                      Contains(c.music[0].text, "name=win") &&
                      Contains(c.music[0].text, "name=dead"),
                  "shipped main.tsrc: __music__ with menu/dungeon/win/dead");
            {
                SongLibrary lib;
                std::vector<std::string> mwarn;
                std::string merr;
                Check(ParseSongs(c.music, c.meta.bpm, lib, mwarn, merr) &&
                         merr.empty() && lib.songs.size() == 4 &&
                         lib.Find("menu") != nullptr &&
                         lib.Find("dungeon") != nullptr &&
                         lib.Find("win") != nullptr &&
                         lib.Find("dead") != nullptr,
                      "shipped main.tsrc: 4 songs parsed");
                if (lib.songs.size() == 4) {
                    Check(lib.songs[0].bpm == 60 && lib.songs[0].loop,
                          "shipped main.tsrc: menu bpm=60 loop");
                    Check(lib.songs[1].bpm == 120 && lib.songs[1].loop &&
                              lib.songs[1].tracks.size() == 3,
                          "shipped main.tsrc: dungeon bpm=120, 3 tracks");
                    Check(lib.songs[2].loop == false,
                          "shipped main.tsrc: win not looped");
                    Check(lib.songs[3].bpm == 100 && lib.songs[3].loop == false,
                          "shipped main.tsrc: dead bpm=100 not looped");
                    // steps у ВСЕХ песен (регрессия: раньше только последняя
                    // песня источника получала steps; 0 -> RenderSong
                    // отказывался играть).
                    Check(lib.songs[0].steps > 0 &&
                              lib.songs[1].steps > 0 &&
                              lib.songs[2].steps > 0,
                          "shipped main.tsrc: all songs have steps");
                }
            }

            // Уровни: LoadLevelFile с атласами корневого картриджа.
            Level l1;
            std::string lerr;
            if (LoadLevelFile((base + "levels/level1.tslvl").c_str(), l1,
                              lerr, c.atlases)) {
                Check(true, "shipped level1.tslvl loads");
                Check(l1.map.w == 14 && l1.map.h == 10, "level1: map 14x10");
                // @=general:7 -> general startId=1 tile 7 -> id 7;
                // %=general:11 -> id 11 (клетка x=7,y=5 -> idx 77).
                Check(l1.map.cells[0] == 7 && l1.map.cells[77] == 11,
                      "level1: @=general:7 -> 7, %=general:11 -> 11");
                Check(l1.entities.size() == 8, "level1: 8 entities");
                if (l1.entities.size() == 8) {
                    // Порядок row-major по карте level1:
                    // W(12,1) N(10,2) D(7,3) K(3,6) G(8,6) D(11,7) E(1,8) G(10,9).
                    Check(l1.entities[0].type == "wizard" &&
                              l1.entities[0].x == 12.5f &&
                              l1.entities[0].y == 1.5f,
                           "level1: wizard at 12.5 1.5");
                    Check(l1.entities[1].type == "npc" &&
                              l1.entities[1].x == 10.5f &&
                              l1.entities[1].y == 2.5f,
                           "level1: npc at 10.5 2.5");
                    Check(l1.entities[2].type == "door" &&
                              l1.entities[2].x == 7.5f &&
                              l1.entities[2].y == 3.5f,
                           "level1: door at 7.5 3.5");
                    Check(l1.entities[3].type == "key" &&
                              l1.entities[3].x == 3.5f &&
                              l1.entities[3].y == 6.5f,
                           "level1: key at 3.5 6.5");
                    Check(l1.entities[4].type == "guard" &&
                              l1.entities[4].x == 8.5f &&
                              l1.entities[4].y == 6.5f,
                           "level1: guard at 8.5 6.5");
                    Check(l1.entities[5].type == "door" &&
                              l1.entities[5].x == 11.5f &&
                              l1.entities[5].y == 7.5f,
                           "level1: door at 11.5 7.5");
                    Check(l1.entities[6].type == "exit" &&
                              l1.entities[6].x == 1.5f &&
                              l1.entities[6].y == 8.5f,
                           "level1: exit at 1.5 8.5");
                    Check(l1.entities[7].type == "guard" &&
                              l1.entities[7].x == 10.5f &&
                              l1.entities[7].y == 9.5f,
                           "level1: guard at 10.5 9.5");
                }
                // FULL=floors:1 -> floors startId=14 tile 1 -> id 14.
                Check(l1.hasFloors && l1.floors.size() == 140 &&
                          l1.floors[0] == 14,
                       "level1: floors FULL=floors:1 -> 14");
                // FULL=floors:3 -> id 16.
                Check(l1.hasCeilings && l1.ceilings.size() == 140 &&
                          l1.ceilings[0] == 16,
                       "level1: ceilings FULL=floors:3 -> 16");
                Check(l1.hasSpawn && l1.spawnX == 1.5f && l1.spawnY == 1.5f &&
                          l1.spawnAngle == 0.0f,
                       "level1: spawn 1.5 1.5 angle 0");
            } else {
                std::printf("      level1 error: %s\n", lerr.c_str());
                Check(false, "shipped level1.tslvl loads");
            }

            Level l2;
            if (LoadLevelFile((base + "levels/level2.tslvl").c_str(), l2,
                              lerr, c.atlases)) {
                Check(true, "shipped level2.tslvl loads");
                Check(l2.map.w == 20 && l2.map.h == 20, "level2: map 20x20");
                // @=general:1 -> id 1; C=wooden:2 -> wooden startId=17 tile 2 -> id 18.
                Check(l2.map.cells[0] == 1, "level2: @=general:1 -> 1");
                Check(l2.entities.size() == 21, "level2: 21 entities");
                if (l2.entities.size() == 21) {
                    // Порядок row-major по карте level2:
                    // G(8,1) D(14,1) D(5,2) G(15,4) G(2,5) G(7,5) G(12,5)
                    // D(17,6) D(2,9) G(7,9) G(12,9) D(8,11) G(14,11)
                    // G(2,14) G(7,14) G(11,14) G(17,14) D(17,15) E(1,17)
                    // G(4,17) G(17,17).
                    Check(l2.entities[0].type == "guard" &&
                              l2.entities[0].x == 8.5f &&
                              l2.entities[0].y == 1.5f,
                           "level2: guard at 8.5 1.5");
                    Check(l2.entities[1].type == "door" &&
                              l2.entities[1].x == 14.5f &&
                              l2.entities[1].y == 1.5f,
                           "level2: door at 14.5 1.5");
                    Check(l2.entities[2].type == "door" &&
                              l2.entities[2].x == 5.5f &&
                              l2.entities[2].y == 2.5f,
                           "level2: door at 5.5 2.5");
                    Check(l2.entities[3].type == "guard" &&
                              l2.entities[3].x == 15.5f &&
                              l2.entities[3].y == 4.5f,
                           "level2: guard at 15.5 4.5");
                    Check(l2.entities[4].type == "guard" &&
                              l2.entities[4].x == 2.5f &&
                              l2.entities[4].y == 5.5f,
                           "level2: guard at 2.5 5.5");
                    Check(l2.entities[5].type == "guard" &&
                              l2.entities[5].x == 7.5f &&
                              l2.entities[5].y == 5.5f,
                           "level2: guard at 7.5 5.5");
                    Check(l2.entities[6].type == "guard" &&
                              l2.entities[6].x == 12.5f &&
                              l2.entities[6].y == 5.5f,
                           "level2: guard at 12.5 5.5");
                    Check(l2.entities[7].type == "door" &&
                              l2.entities[7].x == 17.5f &&
                              l2.entities[7].y == 6.5f,
                           "level2: door at 17.5 6.5");
                    Check(l2.entities[8].type == "door" &&
                              l2.entities[8].x == 2.5f &&
                              l2.entities[8].y == 9.5f,
                           "level2: door at 2.5 9.5");
                    Check(l2.entities[9].type == "guard" &&
                              l2.entities[9].x == 7.5f &&
                              l2.entities[9].y == 9.5f,
                           "level2: guard at 7.5 9.5");
                    Check(l2.entities[10].type == "guard" &&
                              l2.entities[10].x == 12.5f &&
                              l2.entities[10].y == 9.5f,
                           "level2: guard at 12.5 9.5");
                    Check(l2.entities[11].type == "door" &&
                              l2.entities[11].x == 8.5f &&
                              l2.entities[11].y == 11.5f,
                           "level2: door at 8.5 11.5");
                    Check(l2.entities[12].type == "guard" &&
                              l2.entities[12].x == 14.5f &&
                              l2.entities[12].y == 11.5f,
                           "level2: guard at 14.5 11.5");
                    Check(l2.entities[13].type == "guard" &&
                              l2.entities[13].x == 2.5f &&
                              l2.entities[13].y == 14.5f,
                           "level2: guard at 2.5 14.5");
                    Check(l2.entities[14].type == "guard" &&
                              l2.entities[14].x == 7.5f &&
                              l2.entities[14].y == 14.5f,
                           "level2: guard at 7.5 14.5");
                    Check(l2.entities[15].type == "guard" &&
                              l2.entities[15].x == 11.5f &&
                              l2.entities[15].y == 14.5f,
                           "level2: guard at 11.5 14.5");
                    Check(l2.entities[16].type == "guard" &&
                              l2.entities[16].x == 17.5f &&
                              l2.entities[16].y == 14.5f,
                           "level2: guard at 17.5 14.5");
                    Check(l2.entities[17].type == "door" &&
                              l2.entities[17].x == 17.5f &&
                              l2.entities[17].y == 15.5f,
                           "level2: door at 17.5 15.5");
                    Check(l2.entities[18].type == "exit" &&
                              l2.entities[18].x == 1.5f &&
                              l2.entities[18].y == 17.5f,
                           "level2: exit at 1.5 17.5");
                    Check(l2.entities[19].type == "guard" &&
                              l2.entities[19].x == 4.5f &&
                              l2.entities[19].y == 17.5f,
                           "level2: guard at 4.5 17.5");
                    Check(l2.entities[20].type == "guard" &&
                              l2.entities[20].x == 17.5f &&
                              l2.entities[20].y == 17.5f,
                           "level2: guard at 17.5 17.5");
                }
                // FULL=wooden:3 -> wooden startId=17 tile 3 -> id 19.
                Check(l2.hasFloors && l2.floors.size() == 400 &&
                          l2.floors[0] == 19,
                       "level2: floors FULL=wooden:3 -> 19");
                // FULL=general:3 -> general startId=1 tile 3 -> id 3.
                Check(l2.hasCeilings && l2.ceilings.size() == 400 &&
                          l2.ceilings[0] == 3,
                       "level2: ceilings FULL=general:3 -> 3");
                Check(l2.hasSpawn && l2.spawnX == 1.5f && l2.spawnY == 1.5f,
                       "level2: spawn 1.5 1.5");
            } else {
                std::printf("      level2 error: %s\n", lerr.c_str());
                Check(false, "shipped level2.tslvl loads");
            }

        } else {
            std::printf("      load error: %s\n", error.c_str());
            Check(false, "shipped main.tsrc loads");
        }
    }

    std::printf("\n%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
