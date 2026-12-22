#pragma once
// Every sensor channel is defined once: id, unit, scope and meaning. Samples must reference a registered id.
#include "dto/capture.h"

#include <span>
#include <string_view>

namespace ludoris {

struct MetricDef {
    std::string_view id;
    std::string_view unit;        // "bytes", "bytes_per_s", "percent", "core_equivalents", "mhz", "celsius", "milliwatts", ...
    MetricScope scope;
    std::string_view description;
};

std::span<const MetricDef> allMetrics();
const MetricDef* findMetric(std::string_view id);

}  // namespace ludoris
