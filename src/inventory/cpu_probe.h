#pragma once
#include "providers.h"

namespace ludoris::inventory {

// Production CPU probe: GetLogicalProcessorInformationEx(RelationAll) across all processor groups, CPUID identity,
// the versioned microarchitecture table and the registry's reported nominal MHz.
class CpuProbe final : public ICpuProbe {
public:
    Result<CpuInfo> query() override;
};

}  // namespace ludoris::inventory
