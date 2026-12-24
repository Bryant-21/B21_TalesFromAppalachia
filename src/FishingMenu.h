#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace b21tfa::fishing::menu {

struct BaitDisplay {
    std::string name;
    std::uint32_t count{};
    std::uint32_t formID{};
    bool regionSpecific{};
};

struct Frame {
    std::uint64_t generation{};
    std::uint32_t state{};
    std::uint32_t selectedBait{};
    float slicePercent{};
    float sliceAngle{};
    float fishRadians{};
    float fishProgress{};
    float joystickAngle{};
    float joystickProgress{};
    bool fishInSlice{};
    bool canHook{};
    std::vector<BaitDisplay> bait;
};

void Register();
void Show(Frame frame);
void Publish(Frame frame);
void Hide();
void ShowAvailability(bool available, bool fishing = false);
bool TakeCloseRequest(std::uint64_t generation);

}
