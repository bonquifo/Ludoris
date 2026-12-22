#include "file_identity.h"

#include "sha256.h"
#include "win_handle.h"

#include <windows.h>

#include <vector>

namespace ludoris {

namespace {
Error winError(const char* api, DWORD err, ErrorCode fallback = ErrorCode::IoError) {
    ErrorCode code = fallback;
    std::string msg = "The file could not be accessed.";
    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
        code = ErrorCode::NotFound;
        msg = "The file or folder was not found.";
    } else if (err == ERROR_ACCESS_DENIED || err == ERROR_SHARING_VIOLATION) {
        code = ErrorCode::Denied;
        msg = "Access to the file was denied.";
    }
    return makeError(code, Subsystem::Platform, msg, std::string(api) + " failed with error " + std::to_string(err));
}

UniqueHandle openForAttributes(const std::filesystem::path& p) {
    return UniqueHandle(CreateFileW(p.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
}
}  // namespace

std::string FileIdentity::idString() const {
    return toHex(reinterpret_cast<const std::uint8_t*>(&volumeSerial), sizeof(volumeSerial)) + ":" +
           toHex(fileId.data(), fileId.size());
}

Result<FileIdentity> queryFileIdentity(const std::filesystem::path& file) {
    UniqueHandle h = openForAttributes(file);
    if (!h) return winError("CreateFileW", GetLastError());

    FILE_ID_INFO idInfo{};
    if (!GetFileInformationByHandleEx(h.get(), FileIdInfo, &idInfo, sizeof(idInfo)))
        return winError("GetFileInformationByHandleEx(FileIdInfo)", GetLastError());
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(h.get(), &info)) return winError("GetFileInformationByHandle", GetLastError());

    FileIdentity id;
    id.volumeSerial = idInfo.VolumeSerialNumber;
    std::copy(std::begin(idInfo.FileId.Identifier), std::end(idInfo.FileId.Identifier), id.fileId.begin());
    id.size = (static_cast<std::int64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    id.lastWriteFiletime = (static_cast<std::int64_t>(info.ftLastWriteTime.dwHighDateTime) << 32) | info.ftLastWriteTime.dwLowDateTime;
    id.creationFiletime = (static_cast<std::int64_t>(info.ftCreationTime.dwHighDateTime) << 32) | info.ftCreationTime.dwLowDateTime;
    return id;
}

Result<std::filesystem::path> canonicalPath(const std::filesystem::path& p) {
    UniqueHandle h = openForAttributes(p);
    if (!h) return winError("CreateFileW", GetLastError());
    std::vector<wchar_t> buffer(1024);
    for (;;) {
        const DWORD n = GetFinalPathNameByHandleW(h.get(), buffer.data(), static_cast<DWORD>(buffer.size()),
                                                  FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (n == 0) return winError("GetFinalPathNameByHandleW", GetLastError());
        if (n >= buffer.size()) {
            buffer.resize(static_cast<std::size_t>(n) + 1);
            continue;
        }
        std::wstring s(buffer.data(), n);
        const std::wstring prefix = L"\\\\?\\";
        const std::wstring uncPrefix = L"\\\\?\\UNC\\";
        if (s.rfind(uncPrefix, 0) == 0) {
            if (s.size() - uncPrefix.size() + 2 < 240) s = L"\\\\" + s.substr(uncPrefix.size());
        } else if (s.rfind(prefix, 0) == 0) {
            if (s.size() - prefix.size() < 240) s = s.substr(prefix.size());
        }
        return std::filesystem::path(s);
    }
}

bool isReparsePoint(const std::filesystem::path& p) {
    const DWORD attrs = GetFileAttributesW(p.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

std::int64_t filetimeToUnixMicros(std::int64_t filetime100ns) {
    constexpr std::int64_t kEpochDiff100ns = 116444736000000000LL;
    return (filetime100ns - kEpochDiff100ns) / 10;
}

}  // namespace ludoris
