#include "take_snapshot.h"

namespace ludoris::inspection::settings {

SettingsSnapshot takeSettingsSnapshot(const GameSettingsRequest& request, const SettingsRoots& roots, NvidiaDrs* nvidia,
                                      std::int64_t nowUtcMicros) {
    SettingsSnapshot out;
    out.takenUtcMicros = nowUtcMicros;
    out.games = readGameSettings(request, roots);
    out.windows = readWindowsSettings(request.executable, roots);
    if (nvidia) out.nvidia = readNvidiaProfile(*nvidia, request.executable);
    return out;
}

}  // namespace ludoris::inspection::settings
