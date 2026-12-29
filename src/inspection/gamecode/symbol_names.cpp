#include "symbol_names.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <set>
#include <system_error>

namespace ludoris::inspection::gamecode {

namespace {

constexpr std::size_t kMaxNames = 500'000, kMaxLineBytes = 512;

// The key comes from a stored recording, so it may only be digits and '-' before it becomes part of a file name.
std::filesystem::path namesFile(const std::filesystem::path& cacheDir, const std::string& key) {
    if (key.empty() || key.size() > 64 || key.find_first_not_of("0123456789-") != std::string::npos) return {};
    return cacheDir / "il2cpp" / (key + ".names");
}

}  // namespace

std::string codeFileKey(const std::filesystem::path& file) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    if (ec) return {};
    const auto changed = std::filesystem::last_write_time(file, ec);
    if (ec) return {};
    return std::to_string(size) + "-" + std::to_string(changed.time_since_epoch().count());
}

void writeFunctionNames(const std::filesystem::path& cacheDir, const std::string& key,
                        const std::map<std::uint32_t, std::string>& names) {
    const auto file = namesFile(cacheDir, key);
    if (file.empty() || names.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (ec) return;
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    std::size_t written = 0;
    for (const auto& [address, name] : names) {
        if (++written > kMaxNames) break;
        out << address << '\t' << name.substr(0, kMaxLineBytes - 16) << '\n';
    }
}

std::map<std::uint32_t, std::string> readFunctionNames(const std::filesystem::path& cacheDir, const std::string& key,
                                                       const std::vector<std::uint32_t>& addresses) {
    std::map<std::uint32_t, std::string> out;
    const auto file = namesFile(cacheDir, key);
    if (file.empty() || addresses.empty()) return out;
    const std::set<std::uint32_t> wanted(addresses.begin(), addresses.end());
    std::ifstream in(file, std::ios::binary);
    std::string line;
    for (std::size_t n = 0; n < kMaxNames && out.size() < wanted.size() && std::getline(in, line); ++n) {
        const auto tab = line.find('\t');
        if (tab == std::string::npos || line.size() > kMaxLineBytes) continue;
        const auto address = static_cast<std::uint32_t>(std::strtoul(line.c_str(), nullptr, 10));
        if (wanted.count(address)) out.emplace(address, line.substr(tab + 1));
    }
    return out;
}

}  // namespace ludoris::inspection::gamecode
