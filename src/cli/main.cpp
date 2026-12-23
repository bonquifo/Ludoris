#include <ludoris/build_info.h>
#include "../platform/console_ctrl.h"
#include "commands.h"
#include "exit_codes.h"
#include "output.h"

#include <CLI/CLI.hpp>

#include <exception>
#include <iostream>

int main(int argc, char** argv) {
    using namespace ludoris;
    using namespace ludoris::cli;

    std::stop_source stopSource;
    installConsoleStopHandler(stopSource);

    CliContext ctx;
    ctx.stop = stopSource.get_token();

    CLI::App app{"Ludoris command-line interface: evidence-based game performance analysis (headless).", "ludoris-cli"};
    app.set_version_flag("--version", std::string("ludoris-cli ") + LUDORIS_VERSION);
    app.require_subcommand(1);
    app.footer(
        "Exit codes: 0 ok, 1 internal error, 2 usage/validation error, 3 unavailable (capability/permission), "
        "4 I/O or collection error, 5 canceled.\n"
        "Machine-readable JSON goes to stdout; progress and hints go to stderr.");
    app.add_option("--data-dir", ctx.dataDir, "Use this directory as the Ludoris data root (tests and portable use).");
    app.add_flag("-v,--verbose", ctx.verbose, "Include technical detail in errors.");

    registerDoctor(app, ctx);
    registerHardware(app, ctx);
    registerHardwareStore(app, ctx);
    registerGames(app, ctx);
    registerInspect(app, ctx);
    registerCapture(app, ctx);
    registerSessions(app, ctx);
    registerAnalysis(app, ctx);
    registerCompare(app, ctx);
    registerPrefs(app, ctx);
    registerMaintenance(app, ctx);

    try {
        argv = app.ensure_utf8(argv);
        app.parse(argc, argv);
    } catch (const CLI::ParseError& e) {
        const int rc = app.exit(e);
        return rc == 0 ? 0 : kExitValidation;
    } catch (const std::exception& e) {
        std::cerr << "internal error: " << e.what() << "\n";
        return kExitInternal;
    }
    return ctx.exitCode;
}
