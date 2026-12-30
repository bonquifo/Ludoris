#include "system_listings.h"

#include "win_handle.h"

#include <windows.h>

#include <tlhelp32.h>

namespace ludoris {
namespace {

class WindowsListings final : public SystemListings {
public:
    std::vector<ServiceEntry> services() const override {
        std::vector<ServiceEntry> out;
        const SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
        if (!manager) return out;
        std::vector<BYTE> buffer(64 * 1024);
        DWORD resume = 0;
        for (;;) {
            DWORD needed = 0;
            DWORD count = 0;
            const BOOL ok = EnumServicesStatusExW(manager, SC_ENUM_PROCESS_INFO, SERVICE_WIN32 | SERVICE_DRIVER, SERVICE_STATE_ALL,
                                                  buffer.data(), static_cast<DWORD>(buffer.size()), &needed, &count, &resume, nullptr);
            const DWORD error = ok ? ERROR_SUCCESS : GetLastError();
            if (!ok && error != ERROR_MORE_DATA) break;
            const auto* entries = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buffer.data());
            for (DWORD i = 0; i < count; ++i)
                out.push_back({entries[i].lpServiceName, entries[i].ServiceStatusProcess.dwCurrentState == SERVICE_RUNNING});
            if (ok || (count == 0 && resume == 0)) break;
        }
        CloseServiceHandle(manager);
        return out;
    }

    std::vector<ProcessEntry> processes() const override {
        std::vector<ProcessEntry> out;
        const UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        if (!snapshot) return out;
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        for (BOOL more = Process32FirstW(snapshot.get(), &entry); more; more = Process32NextW(snapshot.get(), &entry))
            out.push_back({entry.th32ProcessID, entry.th32ParentProcessID, entry.szExeFile});
        return out;
    }
};

}  // namespace

std::shared_ptr<const SystemListings> windowsListings() { return std::make_shared<WindowsListings>(); }

}  // namespace ludoris
