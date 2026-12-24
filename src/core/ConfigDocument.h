#pragma once
#include "fusionframework/Config.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace b21tfa::config {
using ::fusionframework::config::Document;

// The string rows of a free-form table such as [CompanionCards]; nullopt when the table is absent.
// Rows holding anything but a string are skipped.
inline std::optional<std::map<std::string, std::string>> StringRows(const Document& doc, std::string_view table)
{
    const auto* found = doc.Table(table);
    if (!found) return std::nullopt;
    std::map<std::string, std::string> rows;
    for (const auto& [key, value] : found->as_table())
        if (value.is_string()) rows.emplace(key, value.as_string());
    return rows;
}
}
