#include "etw_schema_probe.h"

#include "../../platform/text.h"

#include <tdh.h>

#include <algorithm>
#include <map>

namespace ludoris::capture::etw {

namespace {

ProbedEvent fromInfo(const TRACE_EVENT_INFO& info, const std::uint8_t* base) {
    ProbedEvent e;
    e.id = info.EventDescriptor.Id;
    e.version = info.EventDescriptor.Version;
    e.opcode = info.EventDescriptor.Opcode;
    e.keyword = info.EventDescriptor.Keyword;
    auto text = [&](ULONG offset) { return offset ? toUtf8(reinterpret_cast<const wchar_t*>(base + offset)) : std::string(); };
    e.name = !text(info.EventNameOffset).empty() ? text(info.EventNameOffset) : text(info.TaskNameOffset);
    for (ULONG i = 0; i < info.TopLevelPropertyCount; ++i) {
        const auto& p = info.EventPropertyInfoArray[i];
        e.properties.push_back({text(p.NameOffset), static_cast<unsigned>(p.nonStructType.InType)});
    }
    return e;
}

}  // namespace

Result<std::vector<ProbedEvent>> probeManifestProvider(const GUID& provider) {
    ULONG size = 0;
    GUID g = provider;
    ULONG rc = TdhEnumerateManifestProviderEvents(&g, nullptr, &size);
    if (rc != ERROR_INSUFFICIENT_BUFFER && rc != ERROR_SUCCESS)
        return makeError(ErrorCode::NotFound, Subsystem::Capture, "The provider manifest is not registered.", "TdhEnumerateManifestProviderEvents returned " + std::to_string(rc));
    std::vector<std::uint8_t> list(size);
    rc = TdhEnumerateManifestProviderEvents(&g, reinterpret_cast<PPROVIDER_EVENT_INFO>(list.data()), &size);
    if (rc != ERROR_SUCCESS)
        return makeError(ErrorCode::IoError, Subsystem::Capture, "The provider events could not be listed.", "TdhEnumerateManifestProviderEvents returned " + std::to_string(rc));
    const auto* events = reinterpret_cast<const PROVIDER_EVENT_INFO*>(list.data());
    std::vector<ProbedEvent> result;
    for (ULONG i = 0; i < events->NumberOfEvents; ++i) {
        EVENT_DESCRIPTOR d = events->EventDescriptorsArray[i];
        ULONG infoSize = 0;
        rc = TdhGetManifestEventInformation(&g, &d, nullptr, &infoSize);
        if (rc != ERROR_INSUFFICIENT_BUFFER) continue;
        std::vector<std::uint8_t> buffer(infoSize);
        rc = TdhGetManifestEventInformation(&g, &d, reinterpret_cast<PTRACE_EVENT_INFO>(buffer.data()), &infoSize);
        if (rc != ERROR_SUCCESS) continue;
        result.push_back(fromInfo(*reinterpret_cast<const TRACE_EVENT_INFO*>(buffer.data()), buffer.data()));
    }
    return result;
}

Result<ProbedEvent> probeClassicEvent(const GUID& eventClass, unsigned opcode, unsigned version) {
    EVENT_RECORD record{};
    record.EventHeader.ProviderId = eventClass;
    record.EventHeader.EventDescriptor.Opcode = static_cast<UCHAR>(opcode);
    record.EventHeader.EventDescriptor.Version = static_cast<UCHAR>(version);
    record.EventHeader.Flags = EVENT_HEADER_FLAG_CLASSIC_HEADER | EVENT_HEADER_FLAG_64_BIT_HEADER;
    ULONG size = 0;
    ULONG rc = TdhGetEventInformation(&record, 0, nullptr, nullptr, &size);
    if (rc != ERROR_INSUFFICIENT_BUFFER)
        return makeError(ErrorCode::NotFound, Subsystem::Capture, "The kernel event schema is not known.", "TdhGetEventInformation returned " + std::to_string(rc));
    std::vector<std::uint8_t> buffer(size);
    rc = TdhGetEventInformation(&record, 0, nullptr, reinterpret_cast<PTRACE_EVENT_INFO>(buffer.data()), &size);
    if (rc != ERROR_SUCCESS)
        return makeError(ErrorCode::IoError, Subsystem::Capture, "The kernel event schema could not be read.", "TdhGetEventInformation returned " + std::to_string(rc));
    ProbedEvent e = fromInfo(*reinterpret_cast<const TRACE_EVENT_INFO*>(buffer.data()), buffer.data());
    e.opcode = opcode;
    e.version = version;
    return e;
}

std::vector<SpecCheck> verifyChosenEvents() {
    std::vector<SpecCheck> checks;
    std::vector<std::pair<GUID, std::vector<ProbedEvent>>> cache;     // provider -> events
    auto manifestEvents = [&](const GUID& g) -> const std::vector<ProbedEvent>* {
        for (const auto& c : cache)
            if (IsEqualGUID(c.first, g)) return &c.second;
        auto probed = probeManifestProvider(g);
        cache.emplace_back(g, probed ? probed.value() : std::vector<ProbedEvent>{});
        return &cache.back().second;
    };
    auto missing = [](const EtwEventSpec& spec, const ProbedEvent& e) {
        std::string out;
        for (const auto& field : spec.fields) {
            if (!field.required) continue;
            bool found = false;
            for (const auto& wanted : field.names)
                for (const auto& p : e.properties)
                    if (_stricmp(p.name.c_str(), toUtf8(wanted).c_str()) == 0) found = true;
            if (!found) out += (out.empty() ? "" : ", ") + toUtf8(field.names.front());
        }
        return out;
    };
    for (const auto& spec : etwEventSpecs()) {
        bool any = false;
        if (!spec.classic) {
            const auto* events = manifestEvents(spec.provider);
            for (const auto& e : *events) {
                if (e.id != spec.selector) continue;
                any = true;
                const std::string m = missing(spec, e);
                checks.push_back({spec.label, e.version, m.empty(), m.empty() ? "" : "missing required: " + m});
            }
        } else {
            for (unsigned version = 2; version <= 4; ++version) {
                auto e = probeClassicEvent(spec.provider, spec.selector, version);
                if (!e) continue;
                any = true;
                const std::string m = missing(spec, e.value());
                checks.push_back({spec.label, version, m.empty(), m.empty() ? "" : "missing required: " + m});
            }
        }
        if (!any) checks.push_back({spec.label, 0, false, "no schema known to TDH on this OS"});
    }
    return checks;
}

}  // namespace ludoris::capture::etw
