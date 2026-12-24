#pragma once
// The scrip, bullion, stamp and badge exchanges' window: Fusion HUD's exchange window (FUSIONHUD_Api::exchangeShow),
// fed from HudProvider/ExchangeHud.cpp. One exchange shows at a time.
#include <cstdint>
#include <string>
#include <vector>

namespace RE { class TESBoundObject; class ExtraDataList; }

namespace b21tfa::trade {
enum class Channel { Scrip, Bullion };
// FUSIONHUD_EXCHANGE_* tabs; Auto picks one from the row's object.
enum class Category : std::int32_t { Auto = -1, Weapons = 1, Apparel, Aid, Misc, Junk, Mods, Ammo };
struct Row {
    std::string name;
    std::uint32_t count{}, selected{}, price{}, stars{};
    Category category{Category::Auto};
    double weight{-1};
    RE::TESBoundObject* object{};
    const RE::ExtraDataList* extra{};
    RE::TESBoundObject* preview{};  // the model shown while the row is focused (the Purveyor's weapon or armor type)
    bool countKnown{true};
};
struct Frame {
    std::uint64_t generation{}, revision{};
    bool buying{};
    std::uint32_t balance{};
    std::string notice;
    std::vector<Row> rows;
    bool bullion{}, finiteStock{}, busy{};
    std::string title;
    bool stamps{};
    std::uint32_t badge{};  // 1 Tadpole, 2 Possum
};
// (generation, revision, action, row): main thread.
using Action = void (*)(std::uint64_t, std::uint64_t, std::string, std::uint32_t);
void Register(Channel channel, Action action);
void Show(Channel channel);
void Hide(Channel channel);
void Publish(Channel channel, Frame frame);
// Fusion HUD's exchangeAction.
void OnAction(std::uint64_t revision, const char* action, std::uint32_t row);
}
