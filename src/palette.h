#pragma once

#include <cstdint>

// ---------------------------------------------------------------------------
// Sweetie16 — единственная палитра для текстовых ассетов (TDD §2.2, §5.5).
// Порядок фиксирован TDD; ASCII-текстура использует символы 0..9,A..F как
// индексы в этот массив. Значения — ARGB8888 (0xAARRGGBB), alpha = 0xFF.
// ---------------------------------------------------------------------------
constexpr int kPaletteSize = 16;

constexpr uint32_t kSweetie16[kPaletteSize] = {
    0xFF1A1C2C, // 0
    0xFF5D275D, // 1
    0xFFB13E53, // 2
    0xFFEF7D57, // 3
    0xFFFFCD75, // 4
    0xFFA7F070, // 5
    0xFF38B764, // 6
    0xFF257179, // 7
    0xFF29366F, // 8
    0xFF3B5DC9, // 9
    0xFF41A6F6, // A
    0xFF73EFF7, // B
    0xFFF4F4F4, // C
    0xFF94B0C2, // D
    0xFF566C86, // E
    0xFF333C57, // F
};
