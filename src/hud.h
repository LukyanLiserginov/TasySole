#pragma once

#include <cstdint>

// ---------------------------------------------------------------------------
// HUD/UI-текст в пиксельный буфер (БЕЗ SDL): встроенный шрифт (font.h),
// UTF-8 (ASCII + кириллица + типографика), прямоугольники, битмапы.
// Используется FrameRenderer (обёртки в m_buffer) и headless-тестом
// (test_hud), а также годится любому бэкенду (libretro) без изменений.
// ---------------------------------------------------------------------------
namespace hud
{
constexpr int kGlyphW       = 5; // базовая ширина глифа (узкие/широкие — по font::Glyph::w)
constexpr int kGlyphH       = 8; // высота строки: 7 px «тело» + 1 px выносные
constexpr int kGlyphSpacing = 1; // межсимвольный зазор, px

// Ширина строки в пикселях (пропорциональная, с учётом зазора), scale=1.
// '\n' — новая строка; возвращается ширина самой длинной.
int TextWidth(const char* text, int scale = 1);
// Высота одной строки в пикселях (kGlyphH * scale).
int TextHeight(int scale = 1);
// Высота многострочного текста: '\n' начинает новую строку.
int TextHeight(const char* text, int scale = 1);

// Текст в UTF-8: '\n' — новая строка, неизвестная кодовая точка — '?'.
// Битая UTF-8-последовательность рисуется как '?' и не выходит за буфер.
// Пиксели вне буфера клиппятся; цвет пишется как есть (A=255).
void DrawText(uint32_t* pixels, int w, int h, const char* text,
              int x, int y, uint32_t color, int scale = 1);

// Прямоугольник: alpha 0 — ничего не меняет, 255 — копирует цвет,
// иначе RGB смешивается с существующим пикселем (результат A=255).
void FillRect(uint32_t* pixels, int w, int h,
              int x, int y, int rw, int rh, uint32_t color);

// Битмап из ASCII-строки: строки из '0'/'1', разделители '/' или '\n'.
// '1' рисуется цветом, '0' пропускается; клиппинг по краям.
void DrawBitmap(uint32_t* pixels, int w, int h,
                const char* bits, int x, int y, uint32_t color);
} // namespace hud
