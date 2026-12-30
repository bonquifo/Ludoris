#pragma once
// A registry the tests fill themselves, so no test reads this PC's installed programs.
#include "../../src/platform/registry.h"

#include <map>

namespace ludoris::testing {

class FakeRegistry final : public RegistryReader {
public:
    std::vector<UninstallEntry> entries;
    std::map<std::wstring, std::vector<RegistryValue>> keys;   // HKCU subkey -> values

    std::vector<UninstallEntry> uninstallEntries() const override { return entries; }
    std::vector<RegistryValue> currentUserValues(const std::wstring& subkey) const override {
        const auto it = keys.find(subkey);
        return it == keys.end() ? std::vector<RegistryValue>{} : it->second;
    }
};

}  // namespace ludoris::testing
