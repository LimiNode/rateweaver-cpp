#pragma once

#include <rateweaver/core/types.hpp>
#include <rateweaver/providers/common.hpp>
#include <nlohmann/json.hpp>

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

/// \file json_detail.hpp
/// \brief Shared JSON parsing helpers for the CDN and CBR adapters.

namespace rateweaver {
namespace provider_detail {

/// \brief Rejects raw NUL bytes and duplicate object members.
inline std::optional<nlohmann::json> read_json(std::string_view body) {
    // The JSON lexer treats a raw NUL as end of input even with an explicit range.
    if (body.find('\0') != std::string_view::npos) return std::nullopt;
    std::vector<std::set<std::string>> keys;
    bool duplicate = false;
    const auto callback = [&](int, nlohmann::json::parse_event_t event, nlohmann::json& value) {
        if (event == nlohmann::json::parse_event_t::object_start) keys.emplace_back();
        else if (event == nlohmann::json::parse_event_t::key) {
            if (!keys.back().insert(value.get<std::string>()).second) duplicate = true;
        } else if (event == nlohmann::json::parse_event_t::object_end) keys.pop_back();
        return true;
    };
    auto document = nlohmann::json::parse(body.begin(), body.end(), callback, false);
    if (duplicate || document.is_discarded()) return std::nullopt;
    return document;
}

inline std::optional<double> positive_number(const nlohmann::json& value) {
    if (!value.is_number()) return std::nullopt;
    const double number = value.get<double>();
    return is_valid_rate(number) ? std::optional<double>(number) : std::nullopt;
}

} // namespace provider_detail
} // namespace rateweaver
