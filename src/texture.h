#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Единая таблица текстур (TDD §7.2): и PNG-атлас, и ASCII-текстуры из кода
// живут в одной абстракции. Сэмплер рейкастера не знает, откуда пришли
// пиксели — он смотрит только на w/h/rgba.
//
// ID: 1..255, 0 зарезервирован за «нет стены». Внутри TextureTable ID —
// это индекс массива, поэтому доступ O(1) без map.
// ---------------------------------------------------------------------------
enum class TextureSource
{
    Code,       // SetWallTexture / __textures__ (секция картриджа)
    Atlas,      // LoadAtlas (PNG-атлас)
    AsciiAtlas  // тайлы ASCII-атласа из __atlases__
};

struct Texture
{
    int w = 0;
    int h = 0;
    std::vector<uint32_t> rgba; // ARGB8888, 0xAARRGGBB, row-major
    TextureSource source = TextureSource::Code;

    bool Valid() const
    {
        return w > 0 && h > 0 && rgba.size() == static_cast<size_t>(w) * h;
    }
};

class TextureTable
{
public:
    static constexpr int kMinId = 1;
    static constexpr int kMaxId = 255;

    // Получить текстуру по ID; nullptr — ID свободен/вне диапазона.
    const Texture* Get(int id) const;
    int Width(int id) const;
    int Height(int id) const;
    int Count() const { return m_count; }
    bool IsSet(int id) const;

    // Занять ID. Конфликт (ID уже занят) — ошибка без изменения старой
    // текстуры: возврат false и LastError().
    bool SetTexture(int id, Texture tex);

    // ASCII-текстура: ровно 16 или 32 строки одинаковой длины 16/32.
    // Символы 0-9A-F (строчные тоже), 0 — palette[0], T/t — прозрачный
    // пиксель (0x00000000): фон спрайтов без рамки; в стенах рендерится
    // как непрозрачный чёрный. Пустые строки допускаются только по краям.
    // source — происхождение: Code (__textures__/SetWallTexture) по
    // умолчанию, AsciiAtlas для тайлов __atlases__ (их снимает
    // LoadAtlases, а не ApplyCodeTextures).
    bool SetFromAscii(int id, const std::string& ascii,
                      TextureSource source = TextureSource::Code);

    // PNG-атлас: сетка tileSize x tileSize, ID идут построчно с startId.
    // Валидация (stbi_info) до stbi_load; конфликт любого ID — ошибка,
    // таблица не меняется.
    bool LoadAtlas(const char* path, int tileSize, int startId);
    // То же из памяти (тесты: синтетический PNG / уже прочитанный файл).
    bool LoadAtlasFromMemory(const unsigned char* data, int size,
                             int tileSize, int startId);

    // Убрать текстуры с указанным источником, не трогая остальные
    // (при старте хоста — source==Code перед применением __textures__).
    void RemoveBySource(TextureSource source);

    const std::string& LastError() const { return m_lastError; }

private:
    bool Fail(const std::string& message);

    std::array<Texture, kMaxId + 1> m_textures{};
    int m_count = 0;
    std::string m_lastError;
};

// Отрисовка текстуры в ARGB8888-буфер с клиппингом по краям (бывший
// FrameRenderer::DrawSprite; вынесено из SDL-кода, чтобы тестировалось
// headless). Альфа пока не смешивается — пиксели копируются как есть.
void BlitTexture(uint32_t* dst, int dstW, int dstH,
                 const Texture& tex, int x, int y);

// То же, но с маской альфы: пиксели с alpha < 255 НЕ пишутся (SDL-блендинг
// в Present() не включён, поэтому HUD-спрайты должны быть прозрачными
// через альфу, а не полупрозрачными).
void BlitTextureMasked(uint32_t* dst, int dstW, int dstH,
                       const Texture& tex, int x, int y);
