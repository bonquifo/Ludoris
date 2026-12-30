#include "registry.h"

#include <windows.h>

#include <algorithm>

namespace ludoris {
namespace {

constexpr DWORD kMaxEntries = 4096;
constexpr DWORD kMaxValueBytes = 4096;

struct Key {
    HKEY handle = nullptr;
    Key(HKEY root, const wchar_t* subkey, REGSAM view = 0) {
        if (RegOpenKeyExW(root, subkey, 0, KEY_READ | view, &handle) != ERROR_SUCCESS) handle = nullptr;
    }
    ~Key() {
        if (handle) RegCloseKey(handle);
    }
    Key(const Key&) = delete;
    Key& operator=(const Key&) = delete;
};

std::wstring text(HKEY key, const wchar_t* name) {
    wchar_t buffer[kMaxValueBytes / sizeof(wchar_t)];
    DWORD bytes = sizeof(buffer);
    DWORD type = 0;
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, &type, buffer, &bytes) != ERROR_SUCCESS) return {};
    return std::wstring(buffer, wcsnlen(buffer, bytes / sizeof(wchar_t)));
}

class WindowsRegistry final : public RegistryReader {
public:
    std::vector<UninstallEntry> uninstallEntries() const override {
        std::vector<UninstallEntry> out;
        const wchar_t* path = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
        const struct {
            HKEY root;
            REGSAM view;
        } places[] = {{HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY}, {HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY}, {HKEY_CURRENT_USER, 0}};
        for (const auto& place : places) {
            const Key list(place.root, path, place.view);
            if (!list.handle) continue;
            for (DWORD i = 0; out.size() < kMaxEntries; ++i) {
                wchar_t name[256];
                DWORD chars = 256;
                if (RegEnumKeyExW(list.handle, i, name, &chars, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
                const Key entry(list.handle, name, place.view);
                if (!entry.handle) continue;
                UninstallEntry e;
                e.key = name;
                e.displayName = text(entry.handle, L"DisplayName");
                e.installLocation = text(entry.handle, L"InstallLocation");
                e.uninstallString = text(entry.handle, L"UninstallString");
                e.publisher = text(entry.handle, L"Publisher");
                out.push_back(std::move(e));
            }
        }
        return out;
    }

    std::vector<RegistryValue> currentUserValues(const std::wstring& subkey) const override {
        std::vector<RegistryValue> out;
        const Key key(HKEY_CURRENT_USER, subkey.c_str());
        if (!key.handle) return out;
        for (DWORD i = 0; i < kMaxEntries; ++i) {
            wchar_t name[256];
            DWORD chars = 256;
            std::vector<BYTE> data(kMaxValueBytes);
            DWORD bytes = static_cast<DWORD>(data.size());
            DWORD type = 0;
            const LSTATUS status = RegEnumValueW(key.handle, i, name, &chars, nullptr, &type, data.data(), &bytes);
            if (status == ERROR_NO_MORE_ITEMS) break;
            if (status != ERROR_SUCCESS) continue;   // a value too large to matter here
            RegistryValue v;
            v.name.assign(name, chars);
            if (type == REG_DWORD && bytes >= 4) {
                v.number = *reinterpret_cast<const std::uint32_t*>(data.data());
            } else if (type == REG_SZ || type == REG_EXPAND_SZ) {
                const auto* wide = reinterpret_cast<const wchar_t*>(data.data());
                v.text.assign(wide, wcsnlen(wide, bytes / sizeof(wchar_t)));
            } else if (type == REG_BINARY) {   // Unity stores strings as UTF-8 bytes
                const auto end = std::find(data.begin(), data.begin() + bytes, BYTE{0});
                const std::string utf8(data.begin(), end);
                const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
                v.text.resize(static_cast<std::size_t>(std::max(n, 0)));
                if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), v.text.data(), n);
            } else {
                continue;
            }
            out.push_back(std::move(v));
        }
        return out;
    }
};

}  // namespace

std::shared_ptr<const RegistryReader> windowsRegistry() { return std::make_shared<WindowsRegistry>(); }

}  // namespace ludoris
