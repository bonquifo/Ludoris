#include "data_root.h"

#include "../platform/file_identity.h"
#include "../platform/text.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cwctype>

namespace ludoris::storage {

namespace {

Error pathUnsafe(const std::string& why, const std::filesystem::path& p) {
    return makeError(ErrorCode::PathUnsafe, Subsystem::Storage, "That path is outside the Ludoris data folder or is not safe to use.",
                     why + ": " + pathToUtf8(p));
}

Error ioError(const char* api, DWORD err, const std::filesystem::path& p) {
    const ErrorCode code = err == ERROR_DISK_FULL || err == ERROR_HANDLE_DISK_FULL ? ErrorCode::DiskFull
                           : err == ERROR_ACCESS_DENIED                                ? ErrorCode::Denied
                                                                                        : ErrorCode::IoError;
    return makeError(code, Subsystem::Storage, "A file operation in the Ludoris data folder failed.",
                     std::string(api) + " error " + std::to_string(err) + " for " + pathToUtf8(p));
}

bool equalsNoCase(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

bool isReservedDeviceName(const std::wstring& comp) {
    std::wstring base = comp.substr(0, comp.find(L'.'));
    while (!base.empty() && (base.back() == L' ')) base.pop_back();
    std::wstring up;
    for (wchar_t c : base) up.push_back(static_cast<wchar_t>(std::towupper(c)));
    static const wchar_t* names[] = {L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$"};
    for (const wchar_t* n : names)
        if (up == n) return true;
    if (up.size() == 4 && (up.rfind(L"COM", 0) == 0 || up.rfind(L"LPT", 0) == 0) && up[3] >= L'1' && up[3] <= L'9') return true;
    return false;
}

// Extended-length form of an absolute path so that every Win32 call below works past MAX_PATH
// (for example Ghidra's compiled script bundles). Relative or already-prefixed paths are returned unchanged.
std::wstring ext(const std::filesystem::path& p) {
    const std::wstring& n = p.native();
    if (n.rfind(L"\\\\?\\", 0) == 0 || n.rfind(L"\\\\.\\", 0) == 0) return n;
    if (n.size() >= 3 && n[1] == L':' && (n[2] == L'\\' || n[2] == L'/')) {
        std::wstring r = L"\\\\?\\" + n;
        std::replace(r.begin() + 4, r.end(), L'/', L'\\');
        return r;
    }
    if (n.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + n.substr(2);
    return n;
}

bool hasReparseAttr(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(ext(path).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

}  // namespace

std::string OwnedPath::relativeUtf8() const {
    std::string s = pathToUtf8(relative_);
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

Result<DataRoot> DataRoot::open(const std::filesystem::path& dataDirOverride, bool create) {
    std::filesystem::path base = dataDirOverride;
    if (base.empty()) {
        PWSTR known = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known)) || !known) {
            if (known) CoTaskMemFree(known);
            return makeError(ErrorCode::Unavailable, Subsystem::Storage, "The local application data folder could not be located.");
        }
        base = std::filesystem::path(known) / L"Ludoris";
        CoTaskMemFree(known);
    }
    std::error_code ec;
    if (create) {
        std::filesystem::create_directories(base, ec);
        if (ec) return makeError(ErrorCode::IoError, Subsystem::Storage, "The data folder could not be created.", ec.message() + ": " + pathToUtf8(base));
    }
    auto canon = canonicalPath(base);
    if (!canon) return canon.error();
    DataRoot root(canon.value());
    if (create) {
        for (Dir d : {Dir::Db, Dir::SessionsStaging, Dir::SessionsCommitted, Dir::Artwork, Dir::Cache, Dir::Logs, Dir::Tmp, Dir::Exports}) {
            std::filesystem::create_directories(root.dir(d), ec);
            if (ec) return makeError(ErrorCode::IoError, Subsystem::Storage, "A data subfolder could not be created.", ec.message());
        }
    }
    return root;
}

std::filesystem::path DataRoot::dir(Dir d) const {
    switch (d) {
        case Dir::Db: return root_ / L"db";
        case Dir::SessionsStaging: return root_ / L"sessions" / L"staging";
        case Dir::SessionsCommitted: return root_ / L"sessions" / L"committed";
        case Dir::Artwork: return root_ / L"artwork";
        case Dir::Cache: return root_ / L"cache";
        case Dir::Logs: return root_ / L"logs";
        case Dir::Tmp: return root_ / L"tmp";
        case Dir::Exports: return root_ / L"exports";
    }
    return root_;
}

Result<OwnedPath> DataRoot::resolveUtf8(std::string_view relOrAbs) const { return resolve(pathFromUtf8(relOrAbs)); }

Result<OwnedPath> DataRoot::resolve(const std::filesystem::path& relOrAbs) const {
    if (relOrAbs.empty()) return pathUnsafe("empty path", relOrAbs);
    const std::wstring raw = relOrAbs.native();
    if (raw.rfind(L"\\\\?\\", 0) == 0 || raw.rfind(L"\\\\.\\", 0) == 0) return pathUnsafe("device or extended-length prefix", relOrAbs);
    std::filesystem::path full = relOrAbs.is_absolute() ? relOrAbs : (root_ / relOrAbs);
    if (relOrAbs.has_root_name() && !relOrAbs.is_absolute()) return pathUnsafe("drive-relative path", relOrAbs);
    if (relOrAbs.has_root_directory() && !relOrAbs.has_root_name()) return pathUnsafe("rooted path without a drive", relOrAbs);
    full = full.lexically_normal();
    full.make_preferred();

    // Component-wise containment (case-insensitive), computed after lexical normalization so ".." cannot escape.
    std::vector<std::wstring> rootParts, fullParts;
    for (const auto& c : root_) rootParts.push_back(c.native());
    for (const auto& c : full) fullParts.push_back(c.native());
    if (fullParts.size() <= rootParts.size()) return pathUnsafe("not strictly inside the data root", relOrAbs);
    for (std::size_t i = 0; i < rootParts.size(); ++i)
        if (!equalsNoCase(rootParts[i], fullParts[i])) return pathUnsafe("outside the data root", relOrAbs);

    std::filesystem::path rel;
    std::filesystem::path walk = root_;
    for (std::size_t i = rootParts.size(); i < fullParts.size(); ++i) {
        const std::wstring& comp = fullParts[i];
        if (comp.empty() || comp == L"." || comp == L"..") return pathUnsafe("invalid component", relOrAbs);
        if (comp.find_first_of(L"<>:\"|?*") != std::wstring::npos) return pathUnsafe("invalid character or alternate stream", relOrAbs);
        if (comp.back() == L' ' || comp.back() == L'.') return pathUnsafe("component ends with space or dot", relOrAbs);
        if (isReservedDeviceName(comp)) return pathUnsafe("reserved device name", relOrAbs);
        walk /= comp;
        rel /= comp;
        if (hasReparseAttr(walk.native())) return pathUnsafe("reparse point in path", walk);
    }
    return OwnedPath(walk, rel);
}

Status DataRoot::ensureDirectory(const OwnedPath& p) const {
    std::error_code ec;
    std::filesystem::create_directories(p.path(), ec);
    if (ec) return makeError(ErrorCode::IoError, Subsystem::Storage, "A folder could not be created.", ec.message() + ": " + pathToUtf8(p.path()));
    // Re-check after creation: a racing junction would be caught here.
    auto again = resolve(p.path());
    if (!again) return again.error();
    return Ok();
}

namespace {

Result<RemovalCounts> measureTree(const std::filesystem::path& dir) {
    RemovalCounts counts;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW(ext(dir / L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return counts;
        return ioError("FindFirstFileExW", e, dir);
    }
    do {
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        const auto child = dir / name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            ++counts.links;
        } else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            auto sub = measureTree(child);
            if (!sub) {
                FindClose(h);
                return sub;
            }
            counts.files += sub.value().files;
            counts.directories += sub.value().directories + 1;
            counts.links += sub.value().links;
            counts.bytes += sub.value().bytes;
        } else {
            ++counts.files;
            counts.bytes += (static_cast<std::int64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return counts;
}

void clearReadOnly(const std::filesystem::path& p, DWORD attrs) {
    if (attrs & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(ext(p).c_str(), attrs & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY));
}

// Deletes the children of `dir`. Reparse points are deleted as links (never followed).
Result<RemovalCounts> deleteChildren(const std::filesystem::path& dir) {
    RemovalCounts counts;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW(ext(dir / L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return counts;
        return ioError("FindFirstFileExW", e, dir);
    }
    std::vector<std::pair<std::wstring, DWORD>> entries;
    do {
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        entries.emplace_back(name, fd.dwFileAttributes);
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    for (const auto& [name, attrs] : entries) {
        const auto child = dir / name;
        if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
            const bool ok = (attrs & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(ext(child).c_str()) != 0 : DeleteFileW(ext(child).c_str()) != 0;
            if (!ok) return ioError("remove link", GetLastError(), child);
            ++counts.links;
        } else if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
            auto sub = deleteChildren(child);
            if (!sub) return sub;
            counts.files += sub.value().files;
            counts.directories += sub.value().directories;
            counts.links += sub.value().links;
            counts.bytes += sub.value().bytes;
            clearReadOnly(child, attrs);
            if (!RemoveDirectoryW(ext(child).c_str())) return ioError("RemoveDirectoryW", GetLastError(), child);
            ++counts.directories;
        } else {
            WIN32_FILE_ATTRIBUTE_DATA info{};
            if (GetFileAttributesExW(ext(child).c_str(), GetFileExInfoStandard, &info))
                counts.bytes += (static_cast<std::int64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
            clearReadOnly(child, attrs);
            if (!DeleteFileW(ext(child).c_str())) return ioError("DeleteFileW", GetLastError(), child);
            ++counts.files;
        }
    }
    return counts;
}

}  // namespace

Result<RemovalCounts> DataRoot::measure(const OwnedPath& p) const {
    const DWORD attrs = GetFileAttributesW(ext(p.path()).c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return RemovalCounts{};
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        RemovalCounts c;
        c.files = 1;
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (GetFileAttributesExW(ext(p.path()).c_str(), GetFileExInfoStandard, &info))
            c.bytes = (static_cast<std::int64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
        return c;
    }
    return measureTree(p.path());
}

Result<RemovalCounts> DataRoot::removeFile(const OwnedPath& p) const {
    // Re-validate at delete time (defends against a path swapped for a link after resolve()).
    LUDORIS_TRY(again, resolve(p.path()));
    const DWORD attrs = GetFileAttributesW(ext(p.path()).c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return RemovalCounts{};   // already gone
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "Expected a file but found a folder.", pathToUtf8(p.path()));
    RemovalCounts c;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(ext(p.path()).c_str(), GetFileExInfoStandard, &info))
        c.bytes = (static_cast<std::int64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    clearReadOnly(p.path(), attrs);
    if (!DeleteFileW(ext(p.path()).c_str())) return ioError("DeleteFileW", GetLastError(), p.path());
    c.files = 1;
    return c;
}

Result<RemovalCounts> DataRoot::clearDirectory(const OwnedPath& p) const {
    LUDORIS_TRY(again, resolve(p.path()));
    return deleteChildren(p.path());
}

Result<RemovalCounts> DataRoot::removeTree(const OwnedPath& p) const {
    LUDORIS_TRY(again, resolve(p.path()));
    const DWORD attrs = GetFileAttributesW(ext(p.path()).c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return RemovalCounts{};
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) return removeFile(p);
    LUDORIS_TRY(counts, deleteChildren(p.path()));
    RemovalCounts c = counts.value();
    clearReadOnly(p.path(), attrs);
    if (!RemoveDirectoryW(ext(p.path()).c_str())) return ioError("RemoveDirectoryW", GetLastError(), p.path());
    ++c.directories;
    return c;
}

}  // namespace ludoris::storage
