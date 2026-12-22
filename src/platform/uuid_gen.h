#pragma once
#include "../domain/result.h"
#include "../domain/uuid.h"

namespace ludoris {

// Cryptographically random version-4 UUID (BCryptGenRandom). Fails only if the OS RNG is unavailable.
Result<Uuid> tryNewUuid();
// Convenience wrapper: the OS RNG failing is unrecoverable for the process, so this terminates.
Uuid newUuid();

template <class Tag>
Id<Tag> newId() {
    return Id<Tag>{newUuid()};
}

}  // namespace ludoris
