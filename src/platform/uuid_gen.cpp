#include "uuid_gen.h"

#include <windows.h>
#include <bcrypt.h>

#include <cstdlib>

#pragma comment(lib, "bcrypt.lib")

namespace ludoris {

Result<Uuid> tryNewUuid() {
    std::array<std::uint8_t, 16> random{};
    const NTSTATUS status = BCryptGenRandom(nullptr, random.data(), static_cast<ULONG>(random.size()),
                                            BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (status < 0)
        return makeError(ErrorCode::Internal, Subsystem::Platform, "The system random number generator failed.",
                         "BCryptGenRandom returned 0x" + std::to_string(static_cast<unsigned long>(status)));
    return Uuid::fromRandomBytes(random);
}

Uuid newUuid() {
    auto r = tryNewUuid();
    if (!r) std::abort();
    return r.value();
}

}  // namespace ludoris
