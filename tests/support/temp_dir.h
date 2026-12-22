#pragma once
// Test-only helpers: unique temp directories, fixture PE files, junction creation, directory fingerprints.
#include "../../src/domain/uuid.h"
#include "../../src/platform/log.h"
#include "../../src/platform/sha256.h"
#include "../../src/platform/text.h"
#include "../../src/platform/uuid_gen.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace ludoris::testing {

class TempDir {
public:
    explicit TempDir(const std::string& tag = "t") {
        wchar_t buf[MAX_PATH + 1];
        const DWORD n = GetTempPathW(MAX_PATH, buf);
        path_ = std::filesystem::path(std::wstring(buf, n)) / L"ludoris-tests" / fromUtf8(tag + "-" + newUuid().toString());
        std::filesystem::create_directories(path_);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    ~TempDir() {
        Logger::instance().close();
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    const std::filesystem::path& path() const { return path_; }
    std::filesystem::path operator/(const std::wstring& s) const { return path_ / s; }

private:
    std::filesystem::path path_;
};

// A minimal but structurally valid PE (MZ header + "PE\0\0" at e_lfanew). `salt` makes contents unique.
inline std::vector<unsigned char> fakePeBytes(std::size_t size = 1024, unsigned char salt = 0) {
    std::vector<unsigned char> b(size < 256 ? 256 : size, 0);
    b[0] = 'M';
    b[1] = 'Z';
    b[0x3C] = 0x80;
    b[0x80] = 'P';
    b[0x81] = 'E';
    for (std::size_t i = 0x100; i < b.size(); ++i) b[i] = static_cast<unsigned char>((i * 31 + salt) & 0xFF);
    return b;
}

inline void writeFile(const std::filesystem::path& p, const std::vector<unsigned char>& bytes) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

inline void writeText(const std::filesystem::path& p, const std::string& text) {
    writeFile(p, std::vector<unsigned char>(text.begin(), text.end()));
}

inline std::filesystem::path writeFakeExe(const std::filesystem::path& p, unsigned char salt = 0, std::size_t size = 1024) {
    writeFile(p, fakePeBytes(size, salt));
    return p;
}

// Creates a directory junction (no elevation needed). Returns false on failure.
inline bool makeJunction(const std::filesystem::path& link, const std::filesystem::path& target) {
    std::wstring cmd = L"cmd /c mklink /J \"" + link.native() + L"\" \"" + target.native() + L"\" >nul 2>&1";
    return _wsystem(cmd.c_str()) == 0;
}

inline void removeJunction(const std::filesystem::path& link) { RemoveDirectoryW(link.c_str()); }

struct FileFingerprint {
    std::string sha256;
    std::int64_t size = 0;
    std::int64_t lastWrite = 0;
    bool operator==(const FileFingerprint&) const = default;
};

// Path (relative) -> fingerprint for every file under `dir`, plus directory entries as empty fingerprints.
inline std::map<std::string, FileFingerprint> fingerprintTree(const std::filesystem::path& dir) {
    std::map<std::string, FileFingerprint> out;
    for (const auto& e : std::filesystem::recursive_directory_iterator(dir)) {
        const std::string rel = pathToUtf8(e.path().lexically_relative(dir));
        FileFingerprint f;
        if (e.is_regular_file()) {
            f.size = static_cast<std::int64_t>(e.file_size());
            f.lastWrite = e.last_write_time().time_since_epoch().count();
            auto h = sha256FileHex(e.path(), {});
            f.sha256 = h ? h.value() : "unreadable";
        }
        out[rel] = f;
    }
    return out;
}

}  // namespace ludoris::testing
