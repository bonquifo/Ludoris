#pragma once
// B3.9: runtime schema probing. The chosen provider events (etw_decoder.cpp) were selected by reading the schemas of the
// installed manifests and kernel event classes with TDH; these functions repeat that read so the choice can be re-verified on
// any OS build (they need no ETW rights and start no trace).
#include "../../domain/result.h"
#include "etw_decoder.h"

#include <string>
#include <vector>

namespace ludoris::capture::etw {

struct ProbedProperty {
    std::string name;
    unsigned inType = 0;
};

struct ProbedEvent {
    unsigned id = 0;
    unsigned version = 0;
    unsigned opcode = 0;
    unsigned long long keyword = 0;
    std::string name;
    std::vector<ProbedProperty> properties;
};

// TdhEnumerateManifestProviderEvents + TdhGetManifestEventInformation for a registered manifest provider.
Result<std::vector<ProbedEvent>> probeManifestProvider(const GUID& provider);

// TdhGetEventInformation on a header-only record for one classic kernel event (class GUID, opcode, version).
Result<ProbedEvent> probeClassicEvent(const GUID& eventClass, unsigned opcode, unsigned version);

struct SpecCheck {
    std::string label;
    unsigned version = 0;
    bool ok = false;
    std::string detail;     // the missing property names, or the TDH error
};

// For every chosen event, every schema version the OS knows: are the required properties present?
std::vector<SpecCheck> verifyChosenEvents();

}  // namespace ludoris::capture::etw
