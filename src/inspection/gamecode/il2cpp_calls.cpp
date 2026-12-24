#include "il2cpp_calls.h"

#include <algorithm>
#include <cstring>

namespace ludoris::inspection::gamecode {

Result<CallScan> scanCalls(const ByteSource& binary, const PeInfo& pe, const std::vector<std::uint32_t>& callers,
                           const std::unordered_set<std::uint32_t>& starts, std::stop_token stop) {
    LUDORIS_TRY(ranges, readFunctionRanges(binary, pe));
    std::unordered_map<std::uint32_t, std::vector<const PeFunctionRange*>> byFunction;
    for (const auto& r : ranges.value()) byFunction[r.function].push_back(&r);

    // Where each function or stretch starts: a function without a table entry ends before the next of these.
    std::vector<std::uint32_t> boundaries(starts.begin(), starts.end());
    for (const auto& r : ranges.value()) boundaries.push_back(r.begin);
    std::sort(boundaries.begin(), boundaries.end());

    CallScan out;
    std::vector<std::uint8_t> code;
    std::vector<std::uint32_t> callees;
    // Looks through the bytes [begin, begin + length) for calls and jumps to known starts.
    const auto look = [&](std::uint32_t caller, std::uint32_t begin, std::uint32_t length, bool calls) {
        const auto at = rvaToFileOffset(pe, begin, length);
        if (!at || length < 5) return false;
        code.resize(length);
        if (!binary.read(*at, code.data(), code.size())) return false;
        for (std::size_t i = 0; i + 5 <= code.size(); ++i) {
            if (code[i] != 0xE9 && !(calls && code[i] == 0xE8)) continue;
            std::int32_t displacement = 0;
            std::memcpy(&displacement, code.data() + i + 1, 4);
            const std::int64_t target = static_cast<std::int64_t>(begin) + static_cast<std::int64_t>(i) + 5 + displacement;
            if (target <= 0 || target > UINT32_MAX) continue;
            const auto rva = static_cast<std::uint32_t>(target);
            if (rva == caller || !starts.count(rva)) continue;
            if (std::find(callees.begin(), callees.end(), rva) == callees.end()) callees.push_back(rva);
        }
        return true;
    };
    for (const std::uint32_t caller : callers) {
        if (stop.stop_requested()) return makeError(ErrorCode::Canceled, Subsystem::Inspection, "Reading the game's code was canceled.");
        callees.clear();
        if (const auto found = byFunction.find(caller); found != byFunction.end()) {
            for (const PeFunctionRange* r : found->second) look(caller, r->begin, r->end - r->begin, true);
            ++out.functions;
        } else {
            ++out.withoutBounds;
            const auto next = std::upper_bound(boundaries.begin(), boundaries.end(), caller);
            std::uint32_t length = kMaxLeafBytes;
            if (next != boundaries.end()) length = std::min(length, *next - caller);
            look(caller, caller, length, false);
        }
        if (!callees.empty()) out.calls.emplace(caller, callees);
    }
    return out;
}

}  // namespace ludoris::inspection::gamecode
