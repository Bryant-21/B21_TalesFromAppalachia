#pragma once

#include "PerkCardState.h"
#include <nlohmann/json.hpp>
#include <span>
#include <string_view>
#include <functional>

namespace RE { class BGSPerk; }

namespace b21tfa::perkcards {
std::size_t ValidateCardAbilities(const nlohmann::json& source, Catalog& catalog,
    std::span<const std::string_view> nativeOwned = {});
using ConsumerReady = std::function<bool(std::string_view, unsigned, unsigned, const RE::BGSPerk*, unsigned)>;
std::size_t ValidateCardConsumers(const nlohmann::json& source, Catalog& catalog, const ConsumerReady& ready);
}
