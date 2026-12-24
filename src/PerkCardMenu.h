#pragma once

#include <cstdint>
#include <optional>
#include <nlohmann/json.hpp>

namespace b21tfa::perkcards::menu {
inline constexpr const char* kName = "B21PerkCardsMenu";
void Register();
void RegisterRoute();
void RestoreChart();
void Hide();
std::uint64_t Begin();
void End(std::uint64_t generation);
std::optional<nlohmann::json> Frame(std::uint64_t generation, std::uint64_t& sequence,
    std::uint32_t& coins);
bool CanOpenPack(std::uint64_t generation);
void Dispatch(std::uint64_t generation, const std::string& action, const nlohmann::json& payload);
}
