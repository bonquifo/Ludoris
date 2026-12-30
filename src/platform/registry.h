#pragma once
// Read-only access to the few registry places Ludoris may read: Windows' installed-programs list and a game's own key.
// Every open asks for KEY_READ; nothing is ever written.
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ludoris {

struct UninstallEntry {
    std::wstring key;                // the entry's subkey name
    std::wstring displayName;
    std::wstring installLocation;
    std::wstring uninstallString;
    std::wstring publisher;
};

struct RegistryValue {
    std::wstring name;
    std::wstring text;                       // REG_SZ / REG_EXPAND_SZ, or UTF-8 bytes of REG_BINARY read as text
    std::optional<std::uint32_t> number;     // REG_DWORD
};

class RegistryReader {
public:
    virtual ~RegistryReader() = default;
    // Entries under ...\CurrentVersion\Uninstall in HKLM (both views) and HKCU.
    virtual std::vector<UninstallEntry> uninstallEntries() const = 0;
    // The values of one key under HKCU; empty when it does not exist. At most 4096 values of at most 4 KiB each.
    virtual std::vector<RegistryValue> currentUserValues(const std::wstring& subkey) const = 0;
};

std::shared_ptr<const RegistryReader> windowsRegistry();

}  // namespace ludoris
