#pragma once
#include <filesystem>

namespace ludoris {

// The folder that holds the running program; empty if Windows will not say.
std::filesystem::path executableDirectory();

}  // namespace ludoris
