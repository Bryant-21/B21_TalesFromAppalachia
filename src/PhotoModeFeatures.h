#pragma once

#include <optional>
#include <string>
#include <vector>

namespace b21tfa::photomode::features {
struct Overlay {
    std::string path;
    double x{}, y{}, width{}, height{}, offsetX{}, offsetY{};
    bool topmost{};
};
void Begin(bool forcedThirdPerson);
void End();
void Update(float delta);
bool WorldMustRun();
std::vector<std::string> Options(std::string_view name);
bool Select(std::string_view name, unsigned index);
void Strength(float value);
std::optional<Overlay> GetOverlay(std::string_view name, unsigned index);
}
