#pragma once
#include "../domain/measured.h"
#include "../domain/result.h"

#include <string>

namespace ludoris {

// Facts about the current process token. Ludoris never elevates; it only reports what it has.
struct TokenFacts {
    bool elevated = false;                     // TokenElevation of the current process
    bool performanceLogUsersMember = false;    // S-1-5-32-559 present and enabled (not deny-only) in the token
    bool administratorsEnabled = false;        // S-1-5-32-544 present and enabled (false for a filtered, non-elevated admin)
    bool systemProfilePrivilegePresent = false;  // SeSystemProfilePrivilege held (enabled or not)
};

Result<TokenFacts> queryTokenFacts();

struct OsFacts {
    std::string version;       // major.minor.build.ubr
    unsigned buildNumber = 0;
    unsigned logicalProcessors = 0;  // across all processor groups
};
OsFacts queryOsFacts();

}  // namespace ludoris
