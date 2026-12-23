#pragma once
// "Save session summaries" off: recordings made then are marked temporary and deleted when Ludoris closes (or, after a
// crash, the next time it starts).
#include "../domain/uuid.h"
#include "../storage/store.h"

namespace ludoris::application {

Status markTemporary(storage::Store& store, const SessionId& session);
// Deletes every finished recording marked temporary; returns how many.
Result<int> removeTemporary(storage::Store& store);

}  // namespace ludoris::application
