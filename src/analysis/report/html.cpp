#include "html.h"

#include "../../storage/interchange.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ludoris::analysis {

namespace {

std::string esc(const std::string& s) { return storage::escapeHtmlText(s); }

std::string num(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

// A value for a table cell. A missing value is shown as missing, never as 0.
std::string cell(const nlohmann::json& v) {
    if (v.is_null()) return "<span class=\"na\">not available</span>";
    if (v.is_string()) return esc(v.get<std::string>());
    if (v.is_number_float()) return num(v.get<double>());
    return esc(v.dump());
}

std::string tree(const nlohmann::json& v, int depth) {
    if (depth > 12) return esc(v.dump());
    if (v.is_object()) {
        if (v.empty()) return "<span class=\"na\">none</span>";
        std::string out = "<table>";
        for (const auto& [k, x] : v.items()) out += "<tr><th>" + esc(k) + "</th><td>" + tree(x, depth + 1) + "</td></tr>";
        return out + "</table>";
    }
    if (v.is_array()) {
        if (v.empty()) return "<span class=\"na\">none</span>";
        std::string out = "<ul>";
        const std::size_t shown = std::min<std::size_t>(v.size(), 200);
        for (std::size_t i = 0; i < shown; ++i) out += "<li>" + tree(v[i], depth + 1) + "</li>";
        if (shown < v.size()) out += "<li>" + std::to_string(v.size() - shown) + " more (see the JSON export)</li>";
        return out + "</ul>";
    }
    return cell(v);
}

std::string page(const std::string& title, const std::string& body) {
    return "<!doctype html>\n<html lang=\"en\"><head><meta charset=\"utf-8\">"
           "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; style-src 'unsafe-inline'\">"
           "<title>" + esc(title) +
           "</title><style>body{font:14px/1.45 'Segoe UI',sans-serif;margin:24px;max-width:1100px;color:#1a1d20}"
           "table{border-collapse:collapse;margin:4px 0}th,td{border:1px solid #d5d9dd;padding:3px 9px;text-align:left;vertical-align:top}"
           "th{font-weight:600;background:#f3f5f7}.na{color:#6b737a}svg{display:block;border:1px solid #d5d9dd;margin:4px 0 16px}"
           "h2{margin-top:28px}</style></head><body><h1>" + esc(title) + "</h1>\n" + body + "</body></html>\n";
}

}  // namespace

std::string renderChartSvg(const Chart& chart) {
    constexpr double w = 1000, h = 180, left = 56, right = 8, top = 8, bottom = 22;
    double tMin = 0, tMax = 0, vMax = 0;
    bool any = false;
    for (const auto& p : chart.points) {
        if (!p.high) continue;
        if (!any) tMin = tMax = p.seconds;
        any = true;
        tMin = std::min(tMin, p.seconds);
        tMax = std::max(tMax, p.seconds);
        vMax = std::max(vMax, *p.high);
    }
    std::string out = "<h3>" + esc(chart.title) + " (" + esc(chart.unit) + ")</h3>";
    if (!any) return out + "<p class=\"na\">no data</p>";
    if (vMax <= 0) vMax = 1;
    const auto x = [&](double t) { return left + (tMax > tMin ? (t - tMin) / (tMax - tMin) : 0.0) * (w - left - right); };
    const auto y = [&](double v) { return top + (1.0 - std::clamp(v / vMax, 0.0, 1.0)) * (h - top - bottom); };
    out += "<svg viewBox=\"0 0 1000 180\" width=\"1000\" height=\"180\" role=\"img\">";
    // One vertical min..max stroke per bucket: spikes stay visible.
    std::string path;
    for (const auto& p : chart.points) {
        if (!p.high) continue;
        const double lo = p.low.value_or(*p.high);
        path += "M" + num(x(p.seconds)) + " " + num(y(lo)) + "V" + num(std::min(y(*p.high), y(lo) - 1.0));
    }
    out += "<path d=\"" + path + "\" stroke=\"#2f6fde\" stroke-width=\"2\" fill=\"none\"/>";
    out += "<text x=\"4\" y=\"16\" font-size=\"11\">" + num(vMax) + "</text><text x=\"4\" y=\"" + num(h - bottom) + "\" font-size=\"11\">0</text>";
    out += "<text x=\"" + num(left) + "\" y=\"" + num(h - 6) + "\" font-size=\"11\">" + num(tMin) + " s</text>";
    out += "<text x=\"" + num(w - right) + "\" y=\"" + num(h - 6) + "\" font-size=\"11\" text-anchor=\"end\">" + num(tMax) + " s</text></svg>";
    return out;
}

std::string renderSessionHtml(const nlohmann::json& report, const std::vector<Chart>& charts) {
    const auto at = [&](const char* key) { return report.contains(key) ? report[key] : nlohmann::json(nullptr); };
    std::string body;
    const auto reference = at("reference");
    if (reference.is_object() && reference.contains("game"))
        body += "<p>Game: " + cell(reference["game"].value("name", nlohmann::json())) + "</p>";
    body += "<h2>Recording</h2>" + tree(at("session"), 0);
    if (reference.is_object()) {
        body += "<h2>Test conditions</h2>" + tree(reference.value("conditions", nlohmann::json()), 0);
        body += "<h2>Configuration</h2>" + tree(reference.value("fields", nlohmann::json()), 0);
        body += "<h2>Measured frame statistics</h2><p>1% low is 1000 / P99 frame time (percentile reciprocal).</p>" +
                tree(reference.value("metrics", nlohmann::json()), 0);
    }
    body += "<h2>Frame times and sensors</h2>";
    for (const auto& c : charts) body += renderChartSvg(c);
    body += "<h2>Findings</h2>";
    const auto findings = at("findings");
    if (findings.is_array() && !findings.empty()) {
        body += "<table><tr><th>Rule</th><th>State</th><th>Result</th><th>Confidence</th><th>Explanation</th><th>Retest</th></tr>";
        for (const auto& f : findings)
            body += "<tr><td>" + cell(f.value("ruleId", nlohmann::json())) + "</td><td>" + cell(f.value("state", nlohmann::json())) +
                    "</td><td>" + cell(f.value("classification", nlohmann::json())) + "</td><td>" +
                    cell(f.value("confidence", nlohmann::json())) + "</td><td>" + cell(f.value("plain", nlohmann::json())) + "</td><td>" +
                    cell(f.value("retest", nlohmann::json())) + "</td></tr>";
        body += "</table>";
    } else {
        body += "<p class=\"na\">none stored</p>";
    }
    body += "<h2>Evidence</h2>" + tree(at("evidence"), 0);
    body += "<h2>Estimates that used this recording (not measurements)</h2>" + tree(at("estimates"), 0);
    return page("Ludoris session report", body);
}

std::string renderDocumentHtml(const std::string& title, const nlohmann::json& document) { return page(title, tree(document, 0)); }

}  // namespace ludoris::analysis
