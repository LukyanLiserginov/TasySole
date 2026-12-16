// test_tsol.cpp — VFS и ZIP-картридж .tsol (шаг 5c-7, steps.md §11.4).
//
// Проверяет:
//  - directory-backend и ZIP дают одинаковый картридж/уровень;
//  - main.tsrc, levels/*.tslvl и PNG читаются через VFS/MEMFS;
//  - PNG из архива грузится в TextureTable через stbi_load_from_memory;
//  - лимиты TDD §4.1: <=10 МБ распакованного, <=128 файлов, запрет '..';
//  - отсутствующий файл и ошибки монтирования дают внятный error.

#include "tsrc.h"
#include "texture.h"
#include "vfs.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <miniz.h>

namespace
{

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

std::vector<uint8_t> ReadDiskBytes(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> data(static_cast<size_t>(size > 0 ? size : 0));
    if (!data.empty())
        in.read(reinterpret_cast<char*>(data.data()),
                static_cast<std::streamsize>(data.size()));
    return data;
}

bool WriteDiskBytes(const std::string& path, const std::vector<uint8_t>& data)
{
    std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    if (!data.empty())
        out.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(out);
}

bool WriteDiskText(const std::string& path, const std::string& text)
{
    return WriteDiskBytes(path, std::vector<uint8_t>(text.begin(), text.end()));
}

using ZipFile = std::pair<std::string, std::vector<uint8_t>>;

bool MakeZip(const std::string& path, const std::vector<ZipFile>& files)
{
    mz_zip_archive zip;
    std::memset(&zip, 0, sizeof(zip));
    if (!mz_zip_writer_init_file(&zip, path.c_str(), 0))
        return false;

    bool ok = true;
    for (const ZipFile& f : files) {
        if (!mz_zip_writer_add_mem(&zip, f.first.c_str(), f.second.data(),
                                   f.second.size(), MZ_DEFAULT_COMPRESSION)) {
            ok = false;
            break;
        }
    }
    if (ok)
        ok = mz_zip_writer_finalize_archive(&zip) != MZ_FALSE;
    if (!mz_zip_writer_end(&zip))
        ok = false;
    return ok;
}

std::vector<uint8_t> BytesOf(const char* text)
{
    return std::vector<uint8_t>(text, text + std::strlen(text));
}

bool SameMap(const WorldMap& a, const WorldMap& b)
{
    return a.w == b.w && a.h == b.h && a.cells == b.cells;
}

const char* kCartridgeText =
    "__meta__\n"
    "title: tsol test\n"
    "api: 1\n"
    "\n"
    "__atlases__\n"
    "walls = atlas.png\n"
    "\n"
    "__levels__\n"
    "start = a\n"
    "a = levels/a.tslvl\n"
    "\n"
    "__code__\n"
    "void update(float dt)\n"
    "{\n"
    "}\n";

const char* kLevelText =
    "__map__\n"
    "111\n"
    "1.1\n"
    "111\n";

} // namespace

int main(int argc, char** argv)
{
    const std::string pngPath =
        (argc > 1) ? argv[1] : "atlases/atlas.png";
    const std::vector<uint8_t> png = ReadDiskBytes(pngPath);
    Check(!png.empty(), "test PNG read from disk");

    // --- 1. Подготовка каталога (directory-backend) ---------------------
    const std::string dir = "tsol_dir";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir + "/levels", ec);
    Check(WriteDiskText(dir + "/main.tsrc", kCartridgeText), "dir: main.tsrc");
    Check(WriteDiskText(dir + "/levels/a.tslvl", kLevelText), "dir: level");
    Check(WriteDiskBytes(dir + "/atlas.png", png), "dir: atlas.png");

    Cartridge dirCart;
    std::string error;
    Check(LoadCartridge((dir + "/main.tsrc").c_str(), dirCart, error),
          "dir: LoadCartridge");
    Level dirLevel;
    Check(LoadLevelFile((dir + "/levels/a.tslvl").c_str(), dirLevel, error, {},
                        {}),
          "dir: LoadLevelFile");

    // --- 2. Собираем .tsol из тех же файлов -----------------------------
    const std::string tsol = "tsol_game.tsol";
    {
        std::vector<ZipFile> files;
        files.emplace_back("main.tsrc", BytesOf(kCartridgeText));
        files.emplace_back("levels/a.tslvl", BytesOf(kLevelText));
        files.emplace_back("atlas.png", png);
        Check(MakeZip(tsol, files), "zip: archive built");

        Check(vfs::MountCartridge(tsol, error), "zip: MountCartridge");
        Check(vfs::IsMounted(), "zip: mounted");
    }

    // --- 3. VFS читает zip так же, как каталог --------------------------
    std::string text;
    Check(vfs::ReadFile("main.tsrc", text, error) && text == kCartridgeText,
          "zip: ReadFile(main.tsrc)");
    Check(vfs::FileExists("main.tsrc"), "zip: FileExists");
    Check(!vfs::FileExists("missing.txt"), "zip: FileExists(missing)");
    uint64_t mtime = 0;
    Check(vfs::FileMtime("main.tsrc", mtime), "zip: FileMtime");

    std::vector<uint8_t> zipPng;
    Check(vfs::ReadFileBytes("atlas.png", zipPng, error), "zip: ReadFileBytes");
    Check(zipPng == png, "zip: PNG bytes identical");

    Cartridge zipCart;
    Check(LoadCartridge("main.tsrc", zipCart, error), "zip: LoadCartridge");
    Check(zipCart.meta.title == "tsol test", "zip: meta");
    Check(zipCart.startLevel == "a", "zip: start level");
    Check(!zipCart.atlases.empty(), "zip: __atlases__ parsed via VFS");
    Check(SameMap(zipCart.map, dirCart.map), "zip: map == dir map");

    Level zipLevel;
    Check(LoadLevelFile("levels/a.tslvl", zipLevel, error, {}, {}),
          "zip: LoadLevelFile");
    Check(SameMap(zipLevel.map, dirLevel.map), "zip: level map == dir level map");

    // PNG из архива -> TextureTable (stbi_load_from_memory).
    TextureTable table;
    Check(table.LoadAtlas("atlas.png", 64, 1), "zip: PNG atlas from memory");
    Check(table.Get(1) != nullptr, "zip: atlas tile 1 present");

    // --- 4. Ошибки: отсутствующий файл ---------------------------------
    {
        std::string out;
        std::string err;
        Check(!vfs::ReadFile("nope.txt", out, err), "zip: missing file fails");
        Check(Contains(err, "not found"), "zip: missing file error text");
    }

    // --- 5. ZIP-slip: '..' запрещён ------------------------------------
    {
        vfs::Unmount();
        const std::string evil = "tsol_evil.tsol";
        std::vector<ZipFile> files;
        files.emplace_back("../evil.txt", BytesOf("nope"));
        Check(MakeZip(evil, files), "zip-slip: archive built");
        std::string err;
        Check(!vfs::MountCartridge(evil, err), "zip-slip: mount rejected");
        Check(Contains(err, "unsafe path"), "zip-slip: error text");
        Check(!vfs::IsMounted(), "zip-slip: not mounted");
    }

    // --- 6. Лимит файлов (>128) ----------------------------------------
    {
        const std::string many = "tsol_many.tsol";
        std::vector<ZipFile> files;
        for (int i = 0; i < vfs::kMaxCartridgeFiles + 1; ++i)
            files.emplace_back("f" + std::to_string(i) + ".txt", BytesOf("x"));
        Check(MakeZip(many, files), "many: archive built");
        std::string err;
        Check(!vfs::MountCartridge(many, err), "many: mount rejected");
        Check(Contains(err, "too many files"), "many: error text");
    }

    // --- 7. Лимит распакованного размера (>10 МБ) -----------------------
    {
        const std::string big = "tsol_big.tsol";
        std::vector<uint8_t> data(vfs::kMaxCartridgeBytes + 1, 0x5A);
        std::vector<ZipFile> files;
        files.emplace_back("big.bin", data);
        Check(MakeZip(big, files), "big: archive built");
        std::string err;
        Check(!vfs::MountCartridge(big, err), "big: mount rejected");
        Check(Contains(err, "exceeds 10 MB"), "big: error text");
    }

    // --- 8. Unmount -> снова каталог -----------------------------------
    {
        vfs::Unmount();
        Check(!vfs::IsMounted(), "unmount: not mounted");
        Cartridge cart;
        std::string err;
        Check(LoadCartridge((dir + "/main.tsrc").c_str(), cart, err),
              "unmount: directory load works again");
    }

    if (g_failures == 0)
        std::printf("ALL TESTS PASSED\n");
    return g_failures == 0 ? 0 : 1;
}
