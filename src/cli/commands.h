#pragma once
#include "output.h"

#include <CLI/CLI.hpp>

namespace ludoris::cli {

void registerDoctor(CLI::App& app, CliContext& ctx);

}  // namespace ludoris::cli
