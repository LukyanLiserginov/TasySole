#include "vfs.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <system_error>

#include <miniz.h>

namespace vfs
{
namespace
{

struct ArchiveFile
{
    std::vector<uint8_t> data;
    uint64_t mtimeMs = 0;
};

std::map<std::string, ArchiveFile> g_files;
bool g_mounted = false;

// "./levels/a.tslvl" -> "levels/a.tslvl"; '\\' -> '/'; схлопывание '//'.
std::string NormalizePath(const std::string& raw)
{
    std::string tmp = raw;
    for (char& c : tmp)
        if (c == '\\')
            c = '/';

    std::string out;
    out.reserve(tmp.size());
    for (char c : tmp) {
        if (c == '/' && !out.empty() && out.back() == '/')
            continue;
        out.push_back(c);
    }
    while (out.size() >= 2 && out[0] == '.' && out[1] == '/')
        out.erase(0, 2);
    return out;
}

// Путь внутри архива: относительный, без '.', '..', пустых сегментов и
// drive-префикса (TDD §4.1 — запрет '..' и абсолютных путей).
bool IsSafeArchivePath(const std::string& p)
{
    if (p.empty() || p[0] == '/')
        return false;
    if (p.size() >= 2 && p[1] == ':')
        return false;

    size_t start = 0;
    while (start <= p.size()) {
        const size_t end = p.find('/', start);
        const size_t stop = (end == std::string::npos) ? p.size() : end;
        const std::string part = p.substr(start, stop - start);
        if (part.empty() || part == "." || part == "..")
            return false;
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return true;
}

bool ReadDirectoryFile(const std::string& path, std::vector<uint8_t>& out,
                       std::string& error)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot read " + path;
        return false;
    }
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size < 0 || static_cast<uint64_t>(size) > kMaxCartridgeBytes) {
        error = "file is too large (limit 10 MB): " + path;
        return false;
    }
    in.seekg(0, std::ios::beg);
    out.assign(static_cast<size_t>(size), 0);
    if (size > 0 && !in.read(reinterpret_cast<char*>(out.data()),
                             static_cast<std::streamsize>(size))) {
        error = "read error: " + path;
        return false;
    }
    return true;
}

const ArchiveFile* FindArchiveFile(const std::string& path)
{
    const auto it = g_files.find(NormalizePath(path));
    return it == g_files.end() ? nullptr : &it->second;
}

} // namespace

bool MountCartridge(const std::string& path, std::string& error)
{
    Unmount();
    error.clear();

    mz_zip_archive zip;
    std::memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_file(&zip, path.c_str(), 0)) {
        error = "cannot open ZIP archive: " + path;
        return false;
    }

    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    int fileCount = 0;
    uint64_t totalBytes = 0;
    std::map<std::string, ArchiveFile> loaded;

    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st)) {
            error = "cannot read ZIP entry metadata";
            mz_zip_reader_end(&zip);
            return false;
        }
        if (mz_zip_reader_is_file_a_directory(&zip, i))
            continue;
        if (st.m_is_directory)
            continue;

        ++fileCount;
        if (fileCount > kMaxCartridgeFiles) {
            error = "too many files in ZIP (limit " +
                    std::to_string(kMaxCartridgeFiles) + ")";
            mz_zip_reader_end(&zip);
            return false;
        }

        const std::string name = NormalizePath(st.m_filename);
        if (!IsSafeArchivePath(name)) {
            error = "unsafe path in ZIP: " + std::string(st.m_filename);
            mz_zip_reader_end(&zip);
            return false;
        }
        if (loaded.find(name) != loaded.end()) {
            error = "duplicate file in ZIP: " + name;
            mz_zip_reader_end(&zip);
            return false;
        }

        totalBytes += st.m_uncomp_size;
        if (totalBytes > kMaxCartridgeBytes) {
            error = "unpacked size exceeds 10 MB (limit)";
            mz_zip_reader_end(&zip);
            return false;
        }

        ArchiveFile file;
        file.data.resize(static_cast<size_t>(st.m_uncomp_size));
        if (st.m_uncomp_size > 0 &&
            !mz_zip_reader_extract_to_mem(&zip, i, file.data.data(),
                                          file.data.size(), 0)) {
            error = "cannot extract from ZIP: " + name;
            mz_zip_reader_end(&zip);
            return false;
        }
        file.mtimeMs = st.m_time > 0
            ? static_cast<uint64_t>(st.m_time) * 1000u : 0u;
        loaded.emplace(name, std::move(file));
    }

    mz_zip_reader_end(&zip);
    g_files = std::move(loaded);
    g_mounted = true;
    return true;
}

void Unmount()
{
    g_files.clear();
    g_mounted = false;
}

bool IsMounted()
{
    return g_mounted;
}

bool ReadFileBytes(const std::string& path, std::vector<uint8_t>& out,
                   std::string& error)
{
    error.clear();
    if (g_mounted) {
        const ArchiveFile* file = FindArchiveFile(path);
        if (!file) {
            error = "not found in archive: " + path;
            return false;
        }
        out = file->data;
        return true;
    }
    out.clear();
    return ReadDirectoryFile(path, out, error);
}

bool ReadFile(const std::string& path, std::string& out, std::string& error)
{
    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(path, bytes, error))
        return false;
    out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

bool FileExists(const std::string& path)
{
    if (g_mounted)
        return FindArchiveFile(path) != nullptr;
    std::ifstream probe(path, std::ios::binary);
    return probe.good();
}

bool FileMtime(const std::string& path, uint64_t& mtimeMs)
{
    if (g_mounted) {
        const ArchiveFile* file = FindArchiveFile(path);
        if (!file)
            return false;
        mtimeMs = file->mtimeMs;
        return true;
    }

    std::error_code ec;
    const auto t = std::filesystem::last_write_time(path, ec);
    if (ec)
        return false;
    mtimeMs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            t.time_since_epoch()).count());
    return true;
}

} // namespace vfs
