#pragma once

#include <rateweaver/core/currency.hpp>
#include <rateweaver/core/types.hpp>
#include <rateweaver/providers/common.hpp>
#include <pugixml.hpp>

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

/// \file ecb.hpp
/// \brief XML adapter for the European Central Bank daily reference rates.

namespace rateweaver {
namespace provider_detail {

inline std::string_view xml_local_name(std::string_view name) noexcept {
    const auto colon = name.find(':');
    return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

inline std::string xml_namespace(pugi::xml_node node) {
    const std::string_view name(node.name());
    const auto colon = name.find(':');
    const std::string attribute = colon == std::string_view::npos ? "xmlns" :
        "xmlns:" + std::string(name.substr(0, colon));
    for (auto ancestor = node; ancestor; ancestor = ancestor.parent()) {
        const auto declaration = ancestor.attribute(attribute.c_str());
        if (declaration) return declaration.value();
    }
    return {};
}

inline bool is_ecb_cube(pugi::xml_node node) {
    return xml_local_name(node.name()) == "Cube" &&
        xml_namespace(node) == "http://www.ecb.int/vocabulary/2002-08-01/eurofxref";
}

// A zero code unit can terminate parsing early. Individual zero bytes are
// normal in UTF-16 and UTF-32, so check only aligned units in the original body.
inline bool complete_xml_units(std::string_view body, pugi::xml_encoding encoding) noexcept {
    std::size_t width;
    switch (encoding) {
        case pugi::encoding_utf16_le:
        case pugi::encoding_utf16_be: width = 2; break;
        case pugi::encoding_utf32_le:
        case pugi::encoding_utf32_be: width = 4; break;
        default: return body.find('\0') == std::string_view::npos;
    }
    if (body.size() % width != 0) return false;
    const std::string_view zero("\0\0\0\0", width);
    for (std::size_t i = 0; i < body.size(); i += width) {
        if (body.substr(i, width) == zero) return false;
    }
    return true;
}

// Check references before expansion. A decoded U+0000 would truncate the
// C strings exposed by pugixml, hiding the rest of a rate, date or currency.
inline bool valid_xml_char_refs(std::string_view text) noexcept {
    for (auto pos = text.find("&#"); pos != std::string_view::npos; pos = text.find("&#")) {
        text.remove_prefix(pos + 2);
        const bool hex = !text.empty() && text.front() == 'x';
        if (hex) text.remove_prefix(1);
        std::uint32_t value = 0;
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, value, hex ? 16 : 10);
        if (parsed.ec != std::errc{} || parsed.ptr == end || *parsed.ptr != ';') return false;
        // XML 1.0, sections 2.2 (Char) and 4.1 (Legal Character).
        if (!(value == 9 || value == 10 || value == 13 ||
              (value >= 0x20 && value <= 0xd7ff) || (value >= 0xe000 && value <= 0xfffd) ||
              (value >= 0x10000 && value <= 0x10ffff))) return false;
        text.remove_prefix(static_cast<std::size_t>(parsed.ptr - text.data()) + 1);
    }
    return true;
}

inline bool may_have_xml_char_refs(std::string_view body) noexcept {
    const auto amp = body.find('&');
    if (amp == std::string_view::npos) return false;
    // UTF-16 and UTF-32 separate '&' and '#' with zero bytes in either byte order.
    return body.find("&#", amp) != std::string_view::npos ||
        (body.find('\0', amp) != std::string_view::npos && body.find('#', amp) != std::string_view::npos);
}

inline bool load_ecb_xml(pugi::xml_document& document, std::string_view body) {
    // Let pugixml handle code unit widths and distinguish text from CDATA.
    const bool check_refs = may_have_xml_char_refs(body);
    const auto flags = check_refs ? pugi::parse_default & ~pugi::parse_escapes : pugi::parse_default;
    const auto parsed = document.load_buffer(body.data(), body.size(), flags);
    if (!parsed || !complete_xml_units(body, parsed.encoding)) return false;
    if (!check_refs) return true;

    const auto invalid = document.find_node([](pugi::xml_node node) {
        if (node.type() == pugi::node_pcdata) return !valid_xml_char_refs(node.value());
        for (const auto& attr : node.attributes()) {
            if (!valid_xml_char_refs(attr.value())) return true;
        }
        return false;
    });
    if (invalid) return false;
    return document.load_buffer(body.data(), body.size(), pugi::parse_default, parsed.encoding);
}

} // namespace provider_detail

/// \brief Parses the official daily ECB XML feed without requiring JSON or HTTP.
inline Provider ecb_provider() {
    const std::string source = "ecb-daily";
    return {source, "https://www.ecb.europa.eu/stats/eurofxref/eurofxref-daily.xml",
        [source](std::string_view body, ts_ms_t retrieved) {
            ParseResult result;
            pugi::xml_document document;
            if (!provider_detail::load_ecb_xml(document, body)) {
                result.diagnostic = "Malformed ECB XML";
                return result;
            }
            const auto root = document.document_element();
            std::size_t root_elements = 0;
            for (const auto& child : document.children()) if (child.type() == pugi::node_element) ++root_elements;
            if (root_elements != 1 || provider_detail::xml_local_name(root.name()) != "Envelope" ||
                provider_detail::xml_namespace(root) != "http://www.gesmes.org/xml/2002-08-01") {
                result.diagnostic = "Invalid ECB envelope";
                return result;
            }
            // Reject ambiguous XML attributes even when the XML parser accepts
            // them. A daily feed must contain exactly one dated rate group.
            std::vector<pugi::xml_node> pending{root};
            while (!pending.empty()) {
                const auto node = pending.back();
                pending.pop_back();
                std::set<std::string> names;
                for (const auto& attribute : node.attributes()) {
                    if (!names.insert(attribute.name()).second) {
                        result.diagnostic = "Duplicate ECB XML attribute";
                        return result;
                    }
                }
                for (const auto& child : node.children()) if (child.type() == pugi::node_element) pending.push_back(child);
            }
            pugi::xml_node outer, dated;
            for (const auto& child : root.children()) if (provider_detail::is_ecb_cube(child)) {
                if (outer) { result.diagnostic = "Multiple ECB rate groups"; return result; }
                outer = child;
            }
            for (const auto& child : outer.children()) if (child.type() == pugi::node_element) {
                if (!provider_detail::is_ecb_cube(child)) { result.diagnostic = "Invalid ECB rate group"; return result; }
                if (dated) { result.diagnostic = "Multiple ECB dates"; return result; }
                dated = child;
            }
            const auto effective = provider_detail::date_ms(dated.attribute("time").value());
            if (!dated || !effective) { result.diagnostic = "Missing or invalid ECB source date"; return result; }
            std::set<std::string> currencies;
            for (const auto& child : dated.children()) {
                if (child.type() != pugi::node_element) continue;
                const std::string_view raw(child.attribute("currency").value());
                const auto currency = normalize_currency_code(raw);
                const std::string_view value(child.attribute("rate").value());
                double rate = 0;
                const auto number = std::from_chars(value.data(), value.data() + value.size(), rate);
                if (!provider_detail::is_ecb_cube(child) || !provider_detail::is_feed_currency(raw) ||
                    value.empty() || number.ec != std::errc{} || number.ptr != value.data() + value.size() ||
                    !is_valid_rate(rate) || !currencies.insert(currency).second || (currency == "EUR" && rate != 1.0)) {
                    ++result.rejected_entries;
                    continue;
                }
                if (currency != "EUR") result.quotes.emplace_back("EUR", currency, rate, source,
                    QuoteOrigin::Observed, std::nullopt, retrieved, effective);
            }
            provider_detail::finish(result);
            if (result.rejected_entries) result.diagnostic = "ECB entries rejected";
            return result;
        }};
}

} // namespace rateweaver
