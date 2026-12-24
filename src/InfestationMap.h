#pragma once

#include <span>
#include <string>
#include <string_view>

namespace b21tfa::infestations::map {
struct Fog {
    std::uint32_t id{};
    float x{}, y{}, radius{}, siteX{}, siteY{};
    bool discovered{};
    std::string name;
};

bool Install();
void Update(std::string_view world, std::span<const Fog> fogs);
void ClearSession();
}
