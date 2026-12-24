#pragma once
// Reads which known functions each game function calls in IL2CPP machine code, without running anything. In the bytes of
// a function, an E8 (call) or E9 (jump) is taken only when its target is exactly the start of a function the metadata
// names; a stray byte pattern practically never is. A function the table does not describe has no stack frame, so it
// cannot call anything, only jump away (a one-line method, a plain constructor): for those, an E9 is taken, up to the
// next function and at most kMaxLeafBytes.
#include "../byte_source.h"
#include "../pe_parser.h"
#include "code_graph.h"

#include <stop_token>

namespace ludoris::inspection::gamecode {

inline constexpr std::uint32_t kMaxLeafBytes = 64;

struct CallScan {
    CallMap calls;                        // caller start -> called starts, each once
    std::uint64_t functions = 0;          // callers whose code was read
    std::uint64_t withoutBounds = 0;      // callers the function table does not describe; only their jumps are seen
};

// Errors: those of readFunctionRanges, and Canceled.
Result<CallScan> scanCalls(const ByteSource& binary, const PeInfo& pe, const std::vector<std::uint32_t>& callers,
                           const std::unordered_set<std::uint32_t>& starts, std::stop_token stop);

}  // namespace ludoris::inspection::gamecode
