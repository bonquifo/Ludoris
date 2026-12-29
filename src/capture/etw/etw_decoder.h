#pragma once
// B3.9: TDH-based decoder that turns an EVENT_RECORD into the small normalized EtwEvent the aggregator consumes.
// Only the integer fields we need are copied; the record itself is never retained. Schemas are read with
// TdhGetEventInformation once per (provider, event id or opcode, version, pointer size) and cached as fixed byte offsets.
// One decoder per consumer thread (no locking).
#include "../session_clock.h"
#include "etw_events.h"

#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ludoris::capture::etw {

// Provider and event-class GUIDs (see docs\validation\B3-detailed.md for how they were chosen).
inline constexpr GUID kProviderKernelFile = {0xEDD08927, 0x9CC4, 0x4E65, {0xB9, 0x70, 0xC2, 0x56, 0x0F, 0xB5, 0xC2, 0x89}};
inline constexpr GUID kProviderKernelDisk = {0xC7BDE69A, 0xE1E0, 0x4177, {0xB6, 0xEF, 0x28, 0x3A, 0xD1, 0x52, 0x52, 0x71}};
inline constexpr GUID kProviderKernelMemory = {0xD1D93EF7, 0xE1F2, 0x4F45, {0x99, 0x43, 0x03, 0xD2, 0x45, 0xFE, 0x6C, 0x00}};
inline constexpr GUID kProviderKernelProcess = {0x22FB2CD6, 0x0E7B, 0x422B, {0xA0, 0xC7, 0x2F, 0xAD, 0x1F, 0xD0, 0xE7, 0x16}};
inline constexpr GUID kClassThread = {0x3D6FA8D1, 0xFE05, 0x11D0, {0x9D, 0xDA, 0x00, 0xC0, 0x4F, 0xD7, 0xBA, 0x7C}};
inline constexpr GUID kClassProcess = {0x3D6FA8D0, 0xFE05, 0x11D0, {0x9D, 0xDA, 0x00, 0xC0, 0x4F, 0xD7, 0xBA, 0x7C}};
inline constexpr GUID kClassPageFault = {0x3D6FA8D3, 0xFE05, 0x11D0, {0x9D, 0xDA, 0x00, 0xC0, 0x4F, 0xD7, 0xBA, 0x7C}};
inline constexpr GUID kClassDiskIo = {0x3D6FA8D4, 0xFE05, 0x11D0, {0x9D, 0xDA, 0x00, 0xC0, 0x4F, 0xD7, 0xBA, 0x7C}};
inline constexpr GUID kClassFileIo = {0x90CBDC39, 0x4A3E, 0x11D1, {0x84, 0xF4, 0x00, 0x00, 0xF8, 0x04, 0x64, 0xE3}};
inline constexpr GUID kClassImage = {0x2CB15D1D, 0x5FC1, 0x11D2, {0xAB, 0xE1, 0x00, 0xA0, 0xC9, 0x11, 0xF5, 0x18}};
inline constexpr GUID kClassPerfInfo = {0xCE1DBFB4, 0x137E, 0x4DA6, {0x87, 0xB0, 0x3F, 0x59, 0xAA, 0x10, 0x2C, 0xBC}};

enum class FieldRole : std::uint8_t { Pid, Tid, Tid2, Bytes, Latency, FileObject, Irp, State, Address, Flags, Options, Name, Count };

struct EtwFieldSpec {
    FieldRole role;
    std::vector<std::wstring> names;   // alternative property names across schema versions
    bool required;
};

// One decoded event type: which payload properties carry which role.
struct EtwEventSpec {
    GUID provider;
    bool classic;                       // classic (MOF) event: selected by opcode; manifest event: selected by event id
    std::uint16_t selector;
    EtwOrigin origin;
    EtwEventKind kind;
    bool write;
    bool pidFromHeader;                 // the issuing process is the header ProcessId (the thread the header ThreadId)
    std::string label;                  // for documentation and diagnostics
    std::vector<EtwFieldSpec> fields;
};

// The events this provider decodes. Everything else is ignored without calling TDH.
const std::vector<EtwEventSpec>& etwEventSpecs();

struct EtwDecoderStats {
    std::uint64_t decoded = 0;
    std::uint64_t ignored = 0;           // not one of the chosen events (or outside the clock range)
    std::uint64_t schemaErrors = 0;      // TDH failed or a required property is missing
    std::uint64_t truncated = 0;         // payload shorter than the schema layout
    std::vector<std::string> schemaProblems;   // first few distinct problems, e.g. "Kernel-Disk id 10 v0: TDH 1168"
};

class EtwDecoder {
public:
    EtwDecoder();
    // Returns true and fills `out` when the record is one of the chosen events and decodes cleanly.
    bool decode(const EVENT_RECORD& record, const SessionClock& clock, EtwOrigin expectedOrigin, EtwEvent& out);
    const EtwDecoderStats& stats() const { return stats_; }
    std::size_t cachedSchemas() const { return plans_.size(); }

private:
    struct Slot {
        bool present = false;
        std::uint32_t offset = 0;
        std::uint8_t size = 0;
        bool wide = true;          // for a string: UTF-16, else narrow
    };
    struct Plan {
        const EtwEventSpec* spec = nullptr;
        bool valid = false;
        bool fixedLayout = false;   // built from the documented fixed layout because TDH has no schema for this version
        Slot slots[static_cast<std::size_t>(FieldRole::Count)];
    };
    struct Key {
        GUID provider;
        std::uint16_t selector;
        std::uint8_t version;
        std::uint8_t flags;
        bool operator==(const Key& o) const {
            return selector == o.selector && version == o.version && flags == o.flags && IsEqualGUID(provider, o.provider);
        }
    };
    struct KeyHash {
        std::size_t operator()(const Key& k) const;
    };
    struct SpecKey {
        GUID provider;
        std::uint16_t selector;
        bool classic;
        bool operator==(const SpecKey& o) const {
            return selector == o.selector && classic == o.classic && IsEqualGUID(provider, o.provider);
        }
    };
    struct SpecKeyHash {
        std::size_t operator()(const SpecKey& k) const;
    };

    Plan buildPlan(const EtwEventSpec& spec, const EVENT_RECORD& record);
    void noteProblem(const EtwEventSpec& spec, const EVENT_RECORD& record, const std::string& what);

    std::unordered_map<SpecKey, const EtwEventSpec*, SpecKeyHash> specs_;
    std::unordered_map<Key, Plan, KeyHash> plans_;
    EtwDecoderStats stats_;
};

}  // namespace ludoris::capture::etw
