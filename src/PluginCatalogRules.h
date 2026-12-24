#pragma once
#include "fusionframework/PluginCatalogRules.h"

namespace b21tfa::catalog {
using namespace ::fusionframework::catalog;

// node.value(key, fallback), except a node that is not an object, a missing key, null (BACUP's "unmapped") or a
// value of the wrong type gives the fallback instead of throwing.
template <class T>
T ValueOr(const nlohmann::json& node, const char* key, T fallback)
{
    const auto found = node.is_object() ? node.find(key) : node.end();
    if (found == node.end() || found->is_null()) return fallback;
    try {
        return found->get<T>();
    } catch (const nlohmann::json::exception&) {
        return fallback;
    }
}

inline std::string ValueOr(const nlohmann::json& node, const char* key, const char* fallback)
{
    return ValueOr<std::string>(node, key, fallback);
}
}
