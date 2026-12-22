#pragma once
// A measured value is present only when its status is Ok. Missing is never zero.
#include "enum_traits.h"

#include <optional>
#include <string>
#include <utility>

namespace ludoris {

enum class MetricStatus { Ok, Unsupported, Denied, NotCollected, Lost, Invalid, Ambiguous };
LUDORIS_ENUM(MetricStatus, {MetricStatus::Ok, "ok"}, {MetricStatus::Unsupported, "unsupported"},
             {MetricStatus::Denied, "denied"}, {MetricStatus::NotCollected, "not_collected"},
             {MetricStatus::Lost, "lost"}, {MetricStatus::Invalid, "invalid"}, {MetricStatus::Ambiguous, "ambiguous"})

struct SourceRef {
    std::string source;   // e.g. "nvml", "win32.GlobalMemoryStatusEx", "presentmon"
    std::string version;  // provider/API version when known
    std::string scope;    // system | device | process | thread
};
inline void to_json(nlohmann::json& j, const SourceRef& s) {
    j = nlohmann::json{{"source", s.source}, {"version", s.version}, {"scope", s.scope}};
}
inline void from_json(const nlohmann::json& j, SourceRef& s) {
    s.source = j.value("source", "");
    s.version = j.value("version", "");
    s.scope = j.value("scope", "");
}

template <class T>
struct Measured {
    std::optional<T> value;
    MetricStatus status = MetricStatus::NotCollected;
    std::string reason;  // why a value is missing; may also annotate an Ok value
    SourceRef source;

    static Measured ok(T v, SourceRef src = {}) {
        Measured m;
        m.value = std::move(v);
        m.status = MetricStatus::Ok;
        m.source = std::move(src);
        return m;
    }
    // Non-Ok statuses never carry a value. Passing MetricStatus::Ok here is a programming error and becomes Invalid.
    static Measured missing(MetricStatus status, std::string why, SourceRef src = {}) {
        Measured m;
        m.status = status == MetricStatus::Ok ? MetricStatus::Invalid : status;
        m.reason = std::move(why);
        m.source = std::move(src);
        return m;
    }
    bool hasValue() const { return status == MetricStatus::Ok && value.has_value(); }
};

template <class T>
void to_json(nlohmann::json& j, const Measured<T>& m) {
    j = nlohmann::json::object();
    if (m.hasValue()) j["value"] = *m.value; else j["value"] = nullptr;  // explicit null, never 0
    j["status"] = m.status;
    if (!m.reason.empty()) j["reason"] = m.reason;
    j["source"] = m.source;
}

template <class T>
void from_json(const nlohmann::json& j, Measured<T>& m) {
    m = Measured<T>{};
    m.status = j.at("status").get<MetricStatus>();
    if (m.status == MetricStatus::Ok) {
        if (!j.contains("value") || j.at("value").is_null())
            throw std::invalid_argument("measured value has status ok but no value");
        m.value = j.at("value").get<T>();
    } else if (j.contains("value") && !j.at("value").is_null()) {
        throw std::invalid_argument("measured value has a non-ok status but carries a value");
    }
    m.reason = j.value("reason", "");
    if (j.contains("source")) m.source = j.at("source").get<SourceRef>();
}

}  // namespace ludoris
