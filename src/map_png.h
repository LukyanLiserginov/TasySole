#pragma once

#include <cstdint>
#include <string>

#include "tsrc.h" // Cartridge, WorldMap

// ---------------------------------------------------------------------------
// Карта из map.png (TDD §6.1): 1 пиксель = 1 клетка, цвет — индекс Sweetie16
// (0..15): 0 = нет стены, 1..15 = ID текстуры. map.png рядом с main.tsrc
// переопределяет текстовый __map__ (с предупреждением в лог); если map.png
// удалён — карта снова из __map__ (нормальный режим, не ошибка).
// ---------------------------------------------------------------------------

// Загрузка карты из PNG: stbi_info -> валидация (<=256x256, цвета в палитре
// Sweetie16 с допуском) -> stbi_load -> WorldMap. При ошибке false и error;
// out не меняется.
bool LoadMapPng(const char* path, WorldMap& out, std::string& error);

// Применить map.png к картриджу:
//   - файл существует и валиден -> переопределяет c.map (c.mapFromDemo = false)
//     и добавляет warning "map.png overrides __map__";
//   - файла нет -> no-op (карта из __map__/демо), logError пуст;
//   - файл невалиден -> c.map не трогает, logError содержит причину
//     (fallback на __map__).
// Возвращает true, только если map.png применён.
bool ApplyMapPng(Cartridge& c, const char* mapPngPath, std::string& logError);
