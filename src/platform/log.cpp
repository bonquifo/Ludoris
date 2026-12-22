#include "log.h"

#include "qpc.h"
#include "text.h"
#include "win_handle.h"

#include <windows.h>

#include <ctime>
#include <mutex>
#include <string>

namespace ludoris {

struct Logger::Impl {
    std::mutex mutex;
    UniqueHandle file;
    std::filesystem::path path;
    std::int64_t maxBytes = 0;
    int keep = 0;
    std::int64_t size = 0;

    bool openFile() {
        file.reset(CreateFileW(path.c_str(), FILE_APPEND_DATA | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file) return false;
        LARGE_INTEGER sz{};
        size = GetFileSizeEx(file.get(), &sz) ? sz.QuadPart : 0;
        return true;
    }

    void rotate() {
        file.reset();
        for (int i = keep; i >= 1; --i) {
            const auto from = i == 1 ? path : std::filesystem::path(path.native() + L"." + std::to_wstring(i - 1));
            const auto to = std::filesystem::path(path.native() + L"." + std::to_wstring(i));
            if (i == keep) DeleteFileW(to.c_str());
            MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
        openFile();
    }
};

Logger& Logger::instance() {
    static Logger logger;
    return logger;
}

Logger::Impl* Logger::impl() {
    static Impl impl;
    return &impl;
}

Status Logger::open(const std::filesystem::path& dir, std::int64_t maxBytes, int keep) {
    Impl* p = impl();
    std::lock_guard lock(p->mutex);
    p->file.reset();
    p->path = dir / L"ludoris.log";
    p->maxBytes = maxBytes;
    p->keep = keep < 1 ? 1 : keep;
    if (!p->openFile())
        return makeError(ErrorCode::IoError, Subsystem::Platform, "The log file could not be opened.", "CreateFileW error " + std::to_string(GetLastError()));
    return Ok();
}

void Logger::close() {
    Impl* p = impl();
    std::lock_guard lock(p->mutex);
    p->file.reset();
}

void Logger::log(LogLevel level, std::string_view subsystem, std::string_view message) {
    Impl* p = impl();
    std::lock_guard lock(p->mutex);
    if (!p->file) return;
    const std::int64_t micros = utcNowMicros();
    std::time_t secs = static_cast<std::time_t>(micros / 1000000);
    std::tm tm{};
    gmtime_s(&tm, &secs);
    char stamp[40];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%S", &tm);
    const char* lv = level == LogLevel::Debug ? "DEBUG" : level == LogLevel::Info ? "INFO " : level == LogLevel::Warn ? "WARN " : "ERROR";
    std::string line = std::string(stamp) + "." + std::to_string(1000000 + micros % 1000000).substr(1, 3) + "Z " + lv + " " +
                       std::string(subsystem) + " " + std::string(message.substr(0, 2000)) + "\n";
    for (char& c : line)
        if (static_cast<unsigned char>(c) < 0x20 && c != '\n') c = ' ';
    DWORD written = 0;
    if (WriteFile(p->file.get(), line.data(), static_cast<DWORD>(line.size()), &written, nullptr)) p->size += written;
    if (p->size > p->maxBytes) p->rotate();
}

}  // namespace ludoris
