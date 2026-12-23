// How a run's recording method enters a comparison.
#include "../../src/analysis/compare/fields.h"

#include <gtest/gtest.h>

namespace {

using namespace ludoris;
using namespace ludoris::analysis;

std::string collector(bool overlay, bool recorded = true) {
    nlohmann::json scopes = {{"hardwareCounters", true}, {"detailedTrace", false}};
    if (recorded) scopes["overlay"] = overlay;
    FieldMap fields;
    addCollectorField(fields, SessionKind::Baseline, {{"sampleIntervalMs", 1000}, {"scopes", scopes}}, nlohmann::json::object());
    return fields[field::kCollector];
}

TEST(CollectorField, ARunWithTheReadoutOnScreenDiffersFromOneWithout) {
    EXPECT_NE(collector(true), collector(false));
    EXPECT_NE(collector(true).find("readout"), std::string::npos);
}

TEST(CollectorField, RunsRecordedBeforeTheReadoutExistedStillMatchRunsWithoutIt) {
    EXPECT_EQ(collector(false, false), collector(false));
}

}  // namespace
