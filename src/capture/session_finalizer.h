#pragma once
// B3.7: finalization and crash recovery of a session's staging directory.
//
// Finalize: validate the CRC-checked spools, then insert streams, frames, sensors and events and the session's final row
// in ONE transaction; mark the manifest "committed"; delete the staging directory (owned path only).
// Recovery (startup): see the matrix in MASTER_PLAN B3.7. It never marks an incomplete session completed.
#include "../domain/dto/capture.h"
#include "../storage/repositories.h"
#include "../storage/store.h"

#include <string>
#include <vector>

namespace ludoris::capture {

struct FinalizeSpec {
    SessionId session;
    CaptureState finalState = CaptureState::Completed;     // Completed | Failed | Interrupted (recovered)
    StopReason stopReason = StopReason::None;
    std::string completeness = "complete";                 // downgraded to "partial" when the spool shows data loss
    UtcMicros endUtc;
    std::optional<std::int64_t> activeDurationNs;
    std::optional<std::int64_t> framesReceived, framesLost, framesDropped;
    nlohmann::json clock = nlohmann::json::object();
    nlohmann::json providerVersions = nlohmann::json::object();
    nlohmann::json captureProfile = nlohmann::json::object();
    nlohmann::json streamAttribution = nlohmann::json::object();   // stored with every stream
    std::optional<std::string> adapterKey;
    std::optional<std::int64_t> targetPid, targetCreationFiletime;
    bool retainRaw = false;
    bool mergeIntoExisting = true;                         // keep existing non-empty JSON fields of the row when the spec's are empty
};

struct FinalizeReport {
    std::int64_t streams = 0, frames = 0, channels = 0, sensorSamples = 0, events = 0;
    bool framesTornTail = false, sensorsTornTail = false, eventsTornTail = false;
    bool rawRetained = false;
    bool stagingRemoved = false;
    std::string completeness;
};

Result<FinalizeReport> finalizeSession(storage::Store& store, const FinalizeSpec& spec);

// Removes only this session's staging directory and marks the row `discarded` (or `canceled`) with its reason.
Status discardSession(storage::Store& store, const SessionId& id, CaptureState finalState, StopReason reason);

struct RecoveryReport {
    std::vector<SessionId> markedInterrupted;      // pending/active rows with a staging dir (offer `sessions recover`)
    std::vector<SessionId> pendingWithoutStaging;  // rows that never produced data; marked interrupted
    std::vector<SessionId> stagingRemovedCommitted;
    std::vector<std::string> orphansRemoved;       // directory names with no session row
    std::vector<SessionId> skippedLive;            // owned by a live process (possibly another instance)
    std::vector<std::string> errors;
};
// Reconciles sessions\staging with the database. Safe to run at every start. Never labels anything completed.
Result<RecoveryReport> reconcileStaging(storage::Store& store);

// `sessions recover <id>`: finalizes an interrupted session from its spool as `interrupted` + completeness partial
// (the data becomes readable; the label stays honest).
Result<FinalizeReport> recoverInterruptedSession(storage::Store& store, const SessionId& id);

}  // namespace ludoris::capture
