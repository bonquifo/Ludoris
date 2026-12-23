#pragma once
#include "output.h"

#include <CLI/CLI.hpp>

namespace ludoris::cli {

void registerDoctor(CLI::App& app, CliContext& ctx);
void registerHardware(CLI::App& app, CliContext& ctx);
void registerHardwareStore(CLI::App& app, CliContext& ctx);   // hardware save|snapshots|choose
void registerGames(CLI::App& app, CliContext& ctx);
void registerPrefs(CLI::App& app, CliContext& ctx);
void registerMaintenance(CLI::App& app, CliContext& ctx);
void registerInspect(CLI::App& app, CliContext& ctx);   // also adds `games evidence`
void registerCapture(CLI::App& app, CliContext& ctx);   // capture preflight|start
void registerSessions(CLI::App& app, CliContext& ctx);  // sessions list|show|recover|crosscheck
void registerAnalysis(CLI::App& app, CliContext& ctx);  // sessions analyze|metrics|timeline|findings|explain|evidence|delete (after registerSessions)
void registerCompare(CLI::App& app, CliContext& ctx);   // compare, estimate, references, import, sessions export|retest-plan (after registerSessions)

}  // namespace ludoris::cli
