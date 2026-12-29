// EtwDecoder tests (B3.9): TDH decoding of SYNTHETIC EVENT_RECORDs built to the layouts TDH reports for this OS build.
// No trace session is started and no ETW rights are needed: TDH resolves the schemas of the installed manifests and of the
// classic kernel event classes from the OS.
#include "../../../src/capture/etw/etw_schema_probe.h"
#include "etw_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>

namespace ludoris::capture::etw {
namespace {

using namespace testing;

GUID parseGuid(const std::string& text) {
    std::string hex;
    for (char c : text)
        if (c != '-') hex += c;
    auto part = [&](std::size_t pos, std::size_t len) { return std::stoull(hex.substr(pos, len), nullptr, 16); };
    GUID g{};
    g.Data1 = static_cast<unsigned long>(part(0, 8));
    g.Data2 = static_cast<unsigned short>(part(8, 4));
    g.Data3 = static_cast<unsigned short>(part(12, 4));
    for (std::size_t i = 0; i < 8; ++i) g.Data4[i] = static_cast<unsigned char>(part(16 + 2 * i, 2));
    return g;
}

class EtwDecoderTest : public ::testing::Test {
protected:
    bool decode(SyntheticRecord& r, EtwOrigin origin, EtwEvent& out) { return decoder_.decode(r.get(), clock_, origin, out); }
    EtwDecoder decoder_;
    SessionClock clock_ = testClock();
};

TEST(EtwGuidTest, ConstantsMatchTheDocumentedGuids) {
    EXPECT_TRUE(IsEqualGUID(kProviderKernelFile, parseGuid("edd08927-9cc4-4e65-b970-c2560fb5c289")));
    EXPECT_TRUE(IsEqualGUID(kProviderKernelDisk, parseGuid("c7bde69a-e1e0-4177-b6ef-283ad1525271")));
    EXPECT_TRUE(IsEqualGUID(kProviderKernelMemory, parseGuid("d1d93ef7-e1f2-4f45-9943-03d245fe6c00")));
    EXPECT_TRUE(IsEqualGUID(kProviderKernelProcess, parseGuid("22fb2cd6-0e7b-422b-a0c7-2fad1fd0e716")));
    EXPECT_TRUE(IsEqualGUID(kClassThread, parseGuid("3d6fa8d1-fe05-11d0-9dda-00c04fd7ba7c")));
    EXPECT_TRUE(IsEqualGUID(kClassProcess, parseGuid("3d6fa8d0-fe05-11d0-9dda-00c04fd7ba7c")));
    EXPECT_TRUE(IsEqualGUID(kClassPageFault, parseGuid("3d6fa8d3-fe05-11d0-9dda-00c04fd7ba7c")));
    EXPECT_TRUE(IsEqualGUID(kClassDiskIo, parseGuid("3d6fa8d4-fe05-11d0-9dda-00c04fd7ba7c")));
    EXPECT_TRUE(IsEqualGUID(kClassFileIo, parseGuid("90cbdc39-4a3e-11d1-84f4-0000f80464e3")));
    EXPECT_TRUE(IsEqualGUID(kClassPerfInfo, parseGuid("ce1dbfb4-137e-4da6-87b0-3f59aa102cbc")));
}

TEST_F(EtwDecoderTest, ContextSwitchFields) {
    auto r = cswitchRecord(12.5, 7, 4242, 1717, kThreadStateWaiting);
    EtwEvent e;
    ASSERT_TRUE(decode(r, EtwOrigin::Kernel, e));
    EXPECT_EQ(e.kind, EtwEventKind::ContextSwitch);
    EXPECT_EQ(e.tid, 4242u);
    EXPECT_EQ(e.tid2, 1717u);
    EXPECT_EQ(e.state, kThreadStateWaiting);
    EXPECT_EQ(e.cpu, 7u);
    EXPECT_EQ(e.timestampNs, msToNs(12.5));          // raw QPC ticks -> session elapsed ns
}

// Found by the first elevated run: the real kernel emits CSwitch version 5 and TDH has no schema for it on Windows 11 build 26300
// (TdhGetEventInformation returns ERROR_NOT_FOUND = 1168), so no thread was ever seen running. The documented 24-byte layout is
// used instead. The record below is SYNTHETIC; whether the real v5 payload equals this layout is checked by the elevated test
// EtwRightsRealTest.TierKMeasuresPerThreadCpuOfABusyWorker.
TEST_F(EtwDecoderTest, ContextSwitchVersion5DecodesEvenWhenTdhHasNoSchemaForIt) {
    Payload p;
    p.u32(4242).u32(1717).u8(8).u8(8).u8(0).u8(0).u8(0).u8(0).u8(kThreadStateWaiting).u8(0).u32(0).u32(0);
    auto r = classicRecord(kClassThread, 36, 5, msToTicks(3.0), p, 0, 0, 2);
    EtwEvent e;
    ASSERT_TRUE(decode(r, EtwOrigin::Kernel, e));
    EXPECT_EQ(e.kind, EtwEventKind::ContextSwitch);
    EXPECT_EQ(e.tid, 4242u);
    EXPECT_EQ(e.tid2, 1717u);
    EXPECT_EQ(e.state, kThreadStateWaiting);
}

TEST_F(EtwDecoderTest, ContextSwitchVersion5ShorterThanTheDocumentedLayoutIsNeverGuessed) {
    Payload p;
    p.u32(4242).u32(1717).u8(8).u8(8);   // 10 bytes: far too short for any CSwitch layout
    auto r = classicRecord(kClassThread, 36, 5, msToTicks(3.0), p, 0, 0, 2);
    EtwEvent e;
    EXPECT_FALSE(decode(r, EtwOrigin::Kernel, e));
}

TEST_F(EtwDecoderTest, ReadyThreadThreadStartAndHardFaultAndSample) {
    EtwEvent e;
    auto ready = readyRecord(1, 55);
    ASSERT_TRUE(decode(ready, EtwOrigin::Kernel, e));
    EXPECT_EQ(e.kind, EtwEventKind::ReadyThread);
    EXPECT_EQ(e.tid, 55u);

    auto start = threadStartRecord(1, 100, 55);
    ASSERT_TRUE(decode(start, EtwOrigin::Kernel, e));
    EXPECT_EQ(e.kind, EtwEventKind::ThreadStart);
    EXPECT_EQ(e.pid, 100u);
    EXPECT_EQ(e.tid, 55u);
    auto dcEnd = threadStartRecord(1, 100, 56, 4);
    ASSERT_TRUE(decode(dcEnd, EtwOrigin::Kernel, e));
    EXPECT_EQ(e.kind, EtwEventKind::ThreadEnd);

    auto fault = hardFaultRecord(2, 55, 8192);
    ASSERT_TRUE(decode(fault, EtwOrigin::Kernel, e));
    EXPECT_EQ(e.kind, EtwEventKind::HardFault);
    EXPECT_EQ(e.tid, 55u);
    EXPECT_EQ(e.bytes, 8192u);

    auto sample = sampleRecord(3, 55);
    ASSERT_TRUE(decode(sample, EtwOrigin::Kernel, e));
    EXPECT_EQ(e.kind, EtwEventKind::CpuSample);
    EXPECT_EQ(e.tid, 55u);
}

TEST_F(EtwDecoderTest, KernelDiskAndFileIo) {
    EtwEvent e;
    auto d = diskIoRecord(1, false, 65536, 1234, 0xAAAA, 0xBBBB, 77);
    ASSERT_TRUE(decode(d, EtwOrigin::Kernel, e));
    EXPECT_EQ(e.kind, EtwEventKind::DiskIo);
    EXPECT_FALSE(e.write);
    EXPECT_EQ(e.bytes, 65536u);
    EXPECT_EQ(e.latencyTicks, 1234u);
    EXPECT_EQ(e.fileObject, 0xAAAAu);
    EXPECT_EQ(e.irp, 0xBBBBu);
    EXPECT_EQ(e.tid, 77u);
    auto w = diskIoRecord(1, true, 512, 5, 1, 2, 78);
    ASSERT_TRUE(decode(w, EtwOrigin::Kernel, e));
    EXPECT_TRUE(e.write);

    auto f = fileIoRecord(1, true, 4096, 0xC0, 0xC1, 91, 100);
    ASSERT_TRUE(decode(f, EtwOrigin::Kernel, e));
    EXPECT_EQ(e.kind, EtwEventKind::FileIo);
    EXPECT_TRUE(e.write);
    EXPECT_EQ(e.bytes, 4096u);
    EXPECT_EQ(e.tid, 91u);
    EXPECT_EQ(e.pid, 100u);                           // the issuing process is the header process id
    EXPECT_EQ(e.fileObject, 0xC0u);
    EXPECT_EQ(e.irp, 0xC1u);
}

TEST_F(EtwDecoderTest, ManifestFileDiskProcessMemory) {
    EtwEvent e;
    auto f = manifestFileRecord(1, false, 1 << 20, 0xAB, 0xCD, 33, 100);
    ASSERT_TRUE(decode(f, EtwOrigin::Manifest, e));
    EXPECT_EQ(e.kind, EtwEventKind::FileIo);
    EXPECT_EQ(e.origin, EtwOrigin::Manifest);
    EXPECT_EQ(e.bytes, 1u << 20);
    EXPECT_EQ(e.tid, 33u);
    EXPECT_EQ(e.pid, 100u);
    EXPECT_EQ(e.fileObject, 0xABu);

    // Kernel-File version 0 names the thread "ThreadId" and stores it pointer-sized.
    Payload v0;
    v0.u64(0).ptr(0xCD).ptr(34).ptr(0xAB).ptr(0xF11E).u32(4096).u32(0);
    auto old = manifestRecord(kProviderKernelFile, 16, 0, msToTicks(1), v0, 100, 1);
    ASSERT_TRUE(decode(old, EtwOrigin::Manifest, e));
    EXPECT_TRUE(e.write);
    EXPECT_EQ(e.tid, 34u);
    EXPECT_EQ(e.bytes, 4096u);

    auto d = manifestDiskRecord(2, false, 4096, 777, 0xAB, 0xEE);
    ASSERT_TRUE(decode(d, EtwOrigin::Manifest, e));
    EXPECT_EQ(e.kind, EtwEventKind::DiskIo);
    EXPECT_EQ(e.bytes, 4096u);
    EXPECT_EQ(e.latencyTicks, 777u);
    EXPECT_EQ(e.irp, 0xEEu);
    EXPECT_EQ(e.tid, 0u);                             // the manifest disk event does not name the thread

    auto t = manifestThreadRecord(3, true, 100, 35);
    ASSERT_TRUE(decode(t, EtwOrigin::Manifest, e));
    EXPECT_EQ(e.kind, EtwEventKind::ThreadStart);
    EXPECT_EQ(e.pid, 100u);
    EXPECT_EQ(e.tid, 35u);
    auto stop = manifestThreadRecord(4, false, 100, 35);
    ASSERT_TRUE(decode(stop, EtwOrigin::Manifest, e));
    EXPECT_EQ(e.kind, EtwEventKind::ThreadEnd);

    Payload procStop;
    procStop.u32(100).u64(1).u64(0).u64(0).u32(0);
    auto ps = manifestRecord(kProviderKernelProcess, 2, 2, msToTicks(5), procStop);
    ASSERT_TRUE(decode(ps, EtwOrigin::Manifest, e));
    EXPECT_EQ(e.kind, EtwEventKind::ProcessEnd);
    EXPECT_EQ(e.pid, 100u);

    Payload swap;
    swap.u32(100).u32(0).ptr(250);
    auto ws = manifestRecord(kProviderKernelMemory, 5, 1, msToTicks(6), swap);
    ASSERT_TRUE(decode(ws, EtwOrigin::Manifest, e));
    EXPECT_EQ(e.kind, EtwEventKind::WorkingSetOut);
    EXPECT_EQ(e.pid, 100u);
    EXPECT_EQ(e.bytes, 250u);
}

// Layouts as TDH reports them on Windows 11 build 26300; the values are synthetic.
TEST_F(EtwDecoderTest, ImageLoadCarriesBaseSizeProcessAndPath) {
    Payload p;   // v3
    p.ptr(0x7FF700000000).ptr(0x200000).u32(100).u32(0).u32(0).u8(0).u8(0).u16(0).ptr(0x140000000).u32(0).u32(0).u32(0).u32(0);
    p.wstr(L"\\Device\\HarddiskVolume3\\Games\\Sample\\sample.dll");
    auto r = classicRecord(kClassImage, 10, 3, msToTicks(2), p);
    EtwEvent e;
    ASSERT_TRUE(decode(r, EtwOrigin::Kernel, e));
    EXPECT_EQ(e.kind, EtwEventKind::ImageLoad);
    EXPECT_EQ(e.address, 0x7FF700000000u);
    EXPECT_EQ(e.bytes, 0x200000u);
    EXPECT_EQ(e.pid, 100u);
    EXPECT_EQ(e.name, L"\\Device\\HarddiskVolume3\\Games\\Sample\\sample.dll");
}

TEST_F(EtwDecoderTest, ThreadNameIsReadAndAnUnterminatedOneIsBounded) {
    Payload p;   // v2: ProcessId ThreadId ThreadName
    p.u32(100).u32(35).wstr(L"render");
    auto r = classicRecord(kClassThread, 72, 2, msToTicks(2), p);
    EtwEvent e;
    ASSERT_TRUE(decode(r, EtwOrigin::Kernel, e));
    EXPECT_EQ(e.kind, EtwEventKind::ThreadName);
    EXPECT_EQ(e.tid, 35u);
    EXPECT_EQ(e.name, L"render");

    Payload open;
    open.u32(100).u32(35);
    for (int i = 0; i < 5000; ++i) open.u16(L'x');
    auto longName = classicRecord(kClassThread, 72, 2, msToTicks(3), open);
    if (decode(longName, EtwOrigin::Kernel, e)) EXPECT_LE(e.name.size(), 1024u);
}

TEST_F(EtwDecoderTest, SchemasAreCachedPerProviderEventAndVersion) {
    EtwEvent e;
    for (int i = 0; i < 5; ++i) {
        auto r = cswitchRecord(i, 0, 1, 2, kThreadStateWaiting);
        ASSERT_TRUE(decode(r, EtwOrigin::Kernel, e));
    }
    EXPECT_EQ(decoder_.cachedSchemas(), 1u);
    auto ready = readyRecord(1, 1);
    ASSERT_TRUE(decode(ready, EtwOrigin::Kernel, e));
    EXPECT_EQ(decoder_.cachedSchemas(), 2u);
    // The same event id in another version is another schema.
    Payload p;
    p.u32(1).u32(2).u8(0).u8(0).u8(0).u8(0).u8(0).u8(0).u8(5).u8(0).u32(0).u32(0);
    auto v3 = classicRecord(kClassThread, 36, 3, msToTicks(1), p);
    ASSERT_TRUE(decode(v3, EtwOrigin::Kernel, e));
    EXPECT_EQ(decoder_.cachedSchemas(), 3u);
}

TEST_F(EtwDecoderTest, UnknownEventsAndWrongOriginAreIgnoredWithoutTdh) {
    EtwEvent e;
    Payload p;
    p.u32(1);
    auto unknown = classicRecord(kClassThread, 99, 2, msToTicks(1), p);          // not a chosen opcode
    EXPECT_FALSE(decode(unknown, EtwOrigin::Kernel, e));
    auto kernelEventOnManifestSession = cswitchRecord(1, 0, 1, 2, 5);
    EXPECT_FALSE(decode(kernelEventOnManifestSession, EtwOrigin::Manifest, e));
    EXPECT_EQ(decoder_.stats().ignored, 2u);
    EXPECT_EQ(decoder_.cachedSchemas(), 0u);
    EXPECT_EQ(decoder_.stats().schemaErrors, 0u);
}

TEST_F(EtwDecoderTest, TruncatedPayloadsAreRejectedAndCounted) {
    Payload p;
    p.u32(1);                                          // a context switch needs 8 bytes for its two thread ids
    auto r = classicRecord(kClassThread, 36, 2, msToTicks(1), p);
    EtwEvent e;
    EXPECT_FALSE(decode(r, EtwOrigin::Kernel, e));
    EXPECT_EQ(decoder_.stats().truncated, 1u);
}

TEST_F(EtwDecoderTest, UnresolvableSchemaIsReportedOnceAndNeverRetriedPerEvent) {
    Payload p;
    p.u32(1).u32(2);
    auto r = classicRecord(kClassThread, 36, 200, msToTicks(1), p);               // no such schema version
    EtwEvent e;
    EXPECT_FALSE(decode(r, EtwOrigin::Kernel, e));
    EXPECT_FALSE(decode(r, EtwOrigin::Kernel, e));
    EXPECT_EQ(decoder_.stats().schemaErrors, 1u);                                 // cached as unusable: no repeated TDH calls
    ASSERT_EQ(decoder_.stats().schemaProblems.size(), 1u);
    EXPECT_NE(decoder_.stats().schemaProblems[0].find("TdhGetEventInformation returned"), std::string::npos);
}

TEST_F(EtwDecoderTest, RecordsOutsideTheClockRangeAreIgnored) {
    ClockMetadata m;
    m.qpcFrequency = 0;                                 // an invalid clock cannot convert ticks
    const auto bad = SessionClock::fromMetadata(m);
    auto r = readyRecord(1, 1);
    EtwEvent e;
    EXPECT_FALSE(decoder_.decode(r.get(), bad, EtwOrigin::Kernel, e));
}

TEST(EtwSchemaProbeTest, ChosenEventsExistWithTheirRequiredPropertiesOnThisOs) {
    const auto checks = verifyChosenEvents();
    ASSERT_FALSE(checks.empty());
    std::map<std::string, bool> anyOk;
    for (const auto& c : checks) {
        anyOk[c.label] = anyOk[c.label] || c.ok;
        if (!c.ok) ADD_FAILURE() << c.label << " v" << c.version << ": " << c.detail;
    }
    for (const auto& spec : etwEventSpecs()) EXPECT_TRUE(anyOk[spec.label]) << spec.label;
}

TEST(EtwSchemaProbeTest, ManifestProbeListsTheKernelFileReadEvent) {
    const auto events = probeManifestProvider(kProviderKernelFile);
    ASSERT_TRUE(events.ok());
    bool found = false;
    for (const auto& e : events.value()) {
        if (e.id != 15 || e.version != 1) continue;
        found = true;
        std::vector<std::string> names;
        for (const auto& p : e.properties) names.push_back(p.name);
        EXPECT_NE(std::find(names.begin(), names.end(), "IssuingThreadId"), names.end());
        EXPECT_NE(std::find(names.begin(), names.end(), "IOSize"), names.end());
    }
    EXPECT_TRUE(found);
}

TEST(EtwSchemaProbeTest, ClassicProbeReadsCSwitch) {
    const auto e = probeClassicEvent(kClassThread, 36, 2);
    ASSERT_TRUE(e.ok());
    ASSERT_GE(e.value().properties.size(), 2u);
    EXPECT_EQ(e.value().properties[0].name, "NewThreadId");
    EXPECT_EQ(e.value().properties[1].name, "OldThreadId");
    EXPECT_FALSE(probeClassicEvent(kClassThread, 36, 200).ok());
}

}  // namespace
}  // namespace ludoris::capture::etw
