#pragma once
// String <-> enum mapping with strict JSON (de)serialization. An unknown string is an error, never a silent default.
#include <nlohmann/json.hpp>

#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace ludoris {

template <class E>
struct EnumNames;  // specialized by LUDORIS_ENUM; provides: static constexpr pair<E, string_view> table[]

template <class E>
std::string_view toString(E v) {
    for (const auto& entry : EnumNames<E>::table) {
        if (entry.first == v) return entry.second;
    }
    return "invalid";
}

template <class E>
std::optional<E> parseEnum(std::string_view s) {
    for (const auto& entry : EnumNames<E>::table) {
        if (entry.second == s) return entry.first;
    }
    return std::nullopt;
}

}  // namespace ludoris

// Use inside namespace ludoris, right after the enum definition:
//   LUDORIS_ENUM(MyEnum, {MyEnum::A, "a"}, {MyEnum::B, "b"})
#define LUDORIS_ENUM(Type, ...)                                                                  \
    template <>                                                                                  \
    struct EnumNames<Type> {                                                                     \
        static constexpr std::pair<Type, std::string_view> table[] = {__VA_ARGS__};              \
    };                                                                                           \
    inline void to_json(nlohmann::json& j, const Type& v) { j = std::string(toString(v)); }      \
    inline void from_json(const nlohmann::json& j, Type& v) {                                    \
        const auto s = j.get<std::string>();                                                     \
        const auto p = parseEnum<Type>(s);                                                       \
        if (!p) throw std::invalid_argument("unknown value '" + s + "' for " #Type);             \
        v = *p;                                                                                  \
    }
