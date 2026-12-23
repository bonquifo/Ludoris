#pragma once
// Self-contained HTML of a report document: no scripts, no external resources, every value escaped.
#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis {

struct ChartPoint {
    double seconds = 0;
    std::optional<double> low, high;     // absent = gap in the data
};
struct Chart {
    std::string title;
    std::string unit;
    std::vector<ChartPoint> points;
};

std::string renderSessionHtml(const nlohmann::json& report, const std::vector<Chart>& charts);
// Any other result document, as nested tables.
std::string renderDocumentHtml(const std::string& title, const nlohmann::json& document);
std::string renderChartSvg(const Chart& chart);

}  // namespace ludoris::analysis
