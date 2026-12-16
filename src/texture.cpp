#include "texture.h"

// Реализация stb_image — ровно в одном .cpp проекта (STB_IMAGE_IMPLEMENTATION).
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include "palette.h"
#include "vfs.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr int kAtlasMaxDim  = 4096;
constexpr int kAtlasMaxBytes = 64 * 1024 * 1024;

bool IsValidTileSize(int tileSize)
{
    return tileSize == 8 || tileSize == 16 || tileSize == 32 || tileSize == 64;
}

int HexValue(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

std::vector<std::string> SplitLines(const std::string& text)
{
    std::vector<std::string> lines;
    size_t pos = 0;
    while (true) {
        const size_t nl = text.find('\n', pos);
        std::string line = (nl == std::string::npos)
                         ? text.substr(pos)
                         : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        lines.push_back(std::move(line));
        if (nl == std::string::npos)
            break;
        pos = nl + 1;
    }
    // Пустые строки допустимы только по краям (хвостовой перевод строки,
    // выравнивание в многострочной строке скрипта).
    while (!lines.empty() && lines.front().empty())
        lines.erase(lines.begin());
    while (!lines.empty() && lines.back().empty())
        lines.pop_back();
    return lines;
}

} // namespace

const Texture* TextureTable::Get(int id) const
{
    if (id < kMinId || id > kMaxId)
        return nullptr;
    const Texture& t = m_textures[id];
    return t.Valid() ? &t : nullptr;
}

int TextureTable::Width(int id) const
{
    const Texture* t = Get(id);
    return t ? t->w : 0;
}

int TextureTable::Height(int id) const
{
    const Texture* t = Get(id);
    return t ? t->h : 0;
}

bool TextureTable::IsSet(int id) const
{
    return Get(id) != nullptr;
}

bool TextureTable::Fail(const std::string& message)
{
    m_lastError = message;
    std::fprintf(stderr, "[texture] %s\n", m_lastError.c_str());
    return false;
}

bool TextureTable::SetTexture(int id, Texture tex)
{
    if (id < kMinId || id > kMaxId)
        return Fail("texture id " + std::to_string(id) + " out of range 1..255");
    if (!tex.Valid())
        return Fail("texture id " + std::to_string(id) + ": invalid dimensions/pixels");
    if (IsSet(id))
        return Fail("texture id " + std::to_string(id) + " already used");

    m_textures[id] = std::move(tex);
    ++m_count;
    return true;
}

bool TextureTable::SetFromAscii(int id, const std::string& ascii,
                                TextureSource source)
{
    if (id < kMinId || id > kMaxId)
        return Fail("SetWallTexture: id " + std::to_string(id) + " out of range 1..255");
    if (IsSet(id))
        return Fail("SetWallTexture: id " + std::to_string(id) + " already used");

    std::vector<std::string> lines = SplitLines(ascii);
    if (lines.size() != 8 && lines.size() != 16 && lines.size() != 32)
        return Fail("SetWallTexture: expected 8, 16 or 32 rows, got " +
                    std::to_string(lines.size()));

    const int size = static_cast<int>(lines.size());
    for (int y = 0; y < size; ++y) {
        if (static_cast<int>(lines[y].size()) != size)
            return Fail("SetWallTexture: row " + std::to_string(y) +
                        " has " + std::to_string(lines[y].size()) +
                        " chars, expected " + std::to_string(size));
        for (int x = 0; x < size; ++x) {
            const char c = lines[y][x];
            if (c != 'T' && c != 't' && HexValue(c) < 0)
                return Fail(std::string("SetWallTexture: bad char '") + c +
                            "' at row " + std::to_string(y) +
                            ", col " + std::to_string(x));
        }
    }

    Texture tex;
    tex.w = size;
    tex.h = size;
    tex.source = source;
    tex.rgba.resize(static_cast<size_t>(size) * size);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const char c = lines[y][x];
            // 'T'/'t' — прозрачный пиксель (0x00000000): фон спрайтов без
            // чёрной рамки; в стенах рендерится как непрозрачный чёрный.
            tex.rgba[static_cast<size_t>(y) * size + x] =
                (c == 'T' || c == 't') ? 0x00000000u : kSweetie16[HexValue(c)];
        }
    }

    m_textures[id] = std::move(tex);
    ++m_count;
    return true;
}

bool TextureTable::LoadAtlas(const char* path, int tileSize, int startId)
{
    if (!path)
        return Fail("LoadAtlas: null path");
    if (!IsValidTileSize(tileSize))
        return Fail("LoadAtlas: tileSize must be 8/16/32/64, got " +
                    std::to_string(tileSize));

    // VFS (шаг 5c-7): файл читается в память (диск или PNG внутри .tsol),
    // дальше — общий путь через stbi_*_from_memory.
    std::vector<uint8_t> bytes;
    std::string error;
    if (!vfs::ReadFileBytes(path, bytes, error))
        return Fail("LoadAtlas: cannot read " + std::string(path) +
                    (error.empty() ? std::string() : ": " + error));

    return LoadAtlasFromMemory(bytes.data(), static_cast<int>(bytes.size()),
                               tileSize, startId);
}

bool TextureTable::LoadAtlasFromMemory(const unsigned char* data, int size,
                                       int tileSize, int startId)
{
    if (!data || size <= 0)
        return Fail("LoadAtlas: empty memory buffer");
    if (!IsValidTileSize(tileSize))
        return Fail("LoadAtlas: tileSize must be 8/16/32/64, got " +
                    std::to_string(tileSize));

    int w = 0, h = 0, comp = 0;
    if (!stbi_info_from_memory(data, size, &w, &h, &comp))
        return Fail("LoadAtlas: cannot read PNG from memory");
    if (w <= 0 || h <= 0 || w > kAtlasMaxDim || h > kAtlasMaxDim)
        return Fail("LoadAtlas: atlas size must be 1..4096, got " +
                    std::to_string(w) + "x" + std::to_string(h));
    if (static_cast<long long>(w) * h * 4 > kAtlasMaxBytes)
        return Fail("LoadAtlas: atlas exceeds 64 MB");
    if (w % tileSize != 0 || h % tileSize != 0)
        return Fail("LoadAtlas: size " + std::to_string(w) + "x" + std::to_string(h) +
                    " is not a multiple of tileSize " + std::to_string(tileSize));

    const int cols = w / tileSize;
    const int rows = h / tileSize;
    const int tileCount = cols * rows;
    if (startId < kMinId || startId + tileCount - 1 > kMaxId)
        return Fail("LoadAtlas: ids " + std::to_string(startId) + ".." +
                    std::to_string(startId + tileCount - 1) + " out of range 1..255");
    for (int i = 0; i < tileCount; ++i) {
        if (IsSet(startId + i))
            return Fail("LoadAtlas: id " + std::to_string(startId + i) + " already used");
    }

    unsigned char* raw = stbi_load_from_memory(data, size, &w, &h, &comp, 4);
    if (!raw)
        return Fail("LoadAtlas: stbi_load_from_memory failed");

    std::vector<Texture> loaded(static_cast<size_t>(tileCount));
    for (int ty = 0; ty < rows; ++ty) {
        for (int tx = 0; tx < cols; ++tx) {
            Texture& t = loaded[static_cast<size_t>(ty) * cols + tx];
            t.w = tileSize;
            t.h = tileSize;
            t.source = TextureSource::Atlas;
            t.rgba.resize(static_cast<size_t>(tileSize) * tileSize);
            for (int y = 0; y < tileSize; ++y) {
                for (int x = 0; x < tileSize; ++x) {
                    const int sx = tx * tileSize + x;
                    const int sy = ty * tileSize + y;
                    const unsigned char* p = raw +
                        (static_cast<size_t>(sy) * w + sx) * 4;
                    t.rgba[static_cast<size_t>(y) * tileSize + x] =
                        (uint32_t(p[3]) << 24) | (uint32_t(p[0]) << 16) |
                        (uint32_t(p[1]) << 8)  | uint32_t(p[2]);
                }
            }
        }
    }
    stbi_image_free(raw);

    for (int i = 0; i < tileCount; ++i)
        m_textures[startId + i] = std::move(loaded[static_cast<size_t>(i)]);
    m_count += tileCount;
    return true;
}

void TextureTable::RemoveBySource(TextureSource source)
{
    for (int id = kMinId; id <= kMaxId; ++id) {
        Texture& t = m_textures[id];
        if (t.Valid() && t.source == source) {
            t = Texture{};
            --m_count;
        }
    }
}

void BlitTexture(uint32_t* dst, int dstW, int dstH,
                 const Texture& tex, int x, int y)
{
    if (!dst || !tex.Valid())
        return;

    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(dstW, x + tex.w);
    const int y1 = std::min(dstH, y + tex.h);
    if (x1 <= x0 || y1 <= y0)
        return;

    for (int py = y0; py < y1; ++py) {
        const int sy = py - y;
        const uint32_t* src = tex.rgba.data() + static_cast<size_t>(sy) * tex.w;
        uint32_t* row = dst + static_cast<size_t>(py) * dstW;
        for (int px = x0; px < x1; ++px) {
            const int sx = px - x;
            row[px] = src[sx];
        }
    }
}

void BlitTextureMasked(uint32_t* dst, int dstW, int dstH,
                       const Texture& tex, int x, int y)
{
    if (!dst || !tex.Valid())
        return;

    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(dstW, x + tex.w);
    const int y1 = std::min(dstH, y + tex.h);
    if (x1 <= x0 || y1 <= y0)
        return;

    for (int py = y0; py < y1; ++py) {
        const int sy = py - y;
        const uint32_t* src = tex.rgba.data() + static_cast<size_t>(sy) * tex.w;
        uint32_t* row = dst + static_cast<size_t>(py) * dstW;
        for (int px = x0; px < x1; ++px) {
            const int sx = px - x;
            const uint32_t c = src[sx];
            if ((c & 0xFF000000u) != 0xFF000000u)
                continue; // прозрачный пиксель — dst не трогаем
            row[px] = c;
        }
    }
}
