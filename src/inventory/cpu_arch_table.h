#pragma once
// Versioned CPU family/model -> microarchitecture lookup. Entries are added only where the mapping is
// unambiguous without stepping information. Anything not listed is reported as unknown, never guessed.
#include <optional>
#include <string>
#include <string_view>

namespace ludoris::inventory {

inline constexpr std::string_view kCpuArchTableVersion = "cpu_arch_table v1";

// vendor is the CPUID vendor string ("GenuineIntel" / "AuthenticAMD").
std::optional<std::string> lookupMicroarchitecture(std::string_view vendor, int family, int model);

}  // namespace ludoris::inventory
