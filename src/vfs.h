#pragma once

#include <cstdint>
#include <string>
#include <vector>

// VFS (шаг 5c-7, TDD §4.1): единая точка чтения контента картриджа.
//
// Два backend'а:
//   * каталог на диске (поведение как раньше, main.tsrc + levels/ + ...);
//   * .tsol — ZIP-архив, распакованный в память при MountCartridge().
//
// Ядро (tsrc/engine/map_png/texture) больше не открывает файлы напрямую:
// путь передаётся сюда. Для ZIP путь нормализуется (./, \\ -> /) и ищется
// в кэше; PNG читается из памяти через stbi_load_from_memory.
//
// Ограничения ZIP (TDD §4.1): распакованный размер <= 10 МБ, файлов <= 128,
// запрещены абсолютные пути и '..'. Архив только для чтения.

namespace vfs
{

constexpr size_t kMaxCartridgeBytes = 10u * 1024u * 1024u; // 10 МБ
constexpr int kMaxCartridgeFiles = 128;

// Смонтировать .tsol (ZIP). Предыдущий архив выгружается. false + error —
// не ZIP, превышены лимиты или небезопасные пути. Пути в архиве
// нормализуются к виду "levels/level1.tslvl".
bool MountCartridge(const std::string& path, std::string& error);

// Выгрузить архив; VFS возвращается к чтению с диска.
void Unmount();

// true — смонтирован .tsol (иначе directory-backend).
bool IsMounted();

// Прочитать файл целиком (лимит 10 МБ). Для каталога путь относительный
// от CWD/абсолютный; для архива — путь внутри архива.
bool ReadFile(const std::string& path, std::string& out, std::string& error);
bool ReadFileBytes(const std::string& path, std::vector<uint8_t>& out,
                   std::string& error);

bool FileExists(const std::string& path);

// Время модификации в миллисекундах (для будущего hot-reload; .tsol —
// read-only, время берётся из ZIP-записи). false — файла нет.
bool FileMtime(const std::string& path, uint64_t& mtimeMs);

} // namespace vfs
