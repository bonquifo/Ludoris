#include "temporary.h"

#include "../analysis/services/session_service.h"
#include "../storage/repositories.h"

namespace ludoris::application {
namespace {
constexpr const char* kTemporary = "temporary";
}

Status markTemporary(storage::Store& store, const SessionId& session) {
    auto guard = store.lock();
    LUDORIS_TRY(row, storage::sessions::get(guard.db(), session));
    if (!row.value().captureProfile.is_object()) row.value().captureProfile = nlohmann::json::object();
    row.value().captureProfile[kTemporary] = true;
    return storage::sessions::update(guard.db(), row.value());
}

Result<int> removeTemporary(storage::Store& store) {
    std::vector<SessionId> marked;
    {
        auto guard = store.lock();
        LUDORIS_TRY(rows, storage::sessions::withStates(guard.db(), {CaptureState::Completed, CaptureState::Failed,
                                                                     CaptureState::Interrupted}));
        for (const auto& row : rows.value())
            if (row.captureProfile.is_object() && row.captureProfile.value(kTemporary, false)) marked.push_back(row.id);
    }
    analysis::SessionService sessions(store);
    int removed = 0;
    for (const auto& id : marked)
        if (sessions.remove(id)) ++removed;
    return removed;
}

}  // namespace ludoris::application
