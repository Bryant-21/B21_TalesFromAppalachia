#pragma once

#include <cstdint>
#include <optional>
#include <nlohmann/json.hpp>

namespace b21tfa::perkcards::punchcards {
inline constexpr const char* kName = "B21SpecialBuildsMenu";
void Register();
void Hide();
std::uint64_t Begin();
std::optional<nlohmann::json> Frame(std::uint64_t generation, std::uint64_t& sequence);
void Dispatch(std::uint64_t generation, const std::string& action, const nlohmann::json& payload);
}
