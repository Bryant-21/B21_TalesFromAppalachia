#include "pch.h"
#include "FormLookup.h"
#include "CndBridge.h"
#include "Purveyor.h"
#include "LegendaryBox.h"
#include "GameIDs.h"
#include "LegendaryApi.h"
#include "ScripPurchase.h"
#include "UiText.h"

#include <algorithm>
#include <random>

namespace b21tfa::exchange::purveyor {
namespace {
constexpr std::uint32_t kLegendaryModule = 0x5652F9;
RE::TESNPC* vendor{};
std::uint32_t Count(RE::TESObjectREFR* owner, RE::TESBoundObject* object)
{
    if (!owner || !object || !owner->inventoryList) return 0;
    RE::BSAutoReadLock lock{owner->inventoryList->rwLock};
    for (const auto& item : owner->inventoryList->data) if (item.object == object) return item.GetCount();
    return 0;
}

void Add(RE::TESObjectREFR* owner, RE::TESBoundObject* object, std::uint32_t amount)
{
    RE::BSTSmartPointer<RE::ExtraDataList> extra;
    owner->AddObjectToContainer(object, extra, amount, nullptr, RE::ITEM_REMOVE_REASON::kNone);
}

RE::NiPointer<RE::TESObjectREFR> Prepare(const Offer& offer)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player->GetParentCell();
    auto* list = b21tfa::forms::LookupForm<RE::TESLevItem>(offer.listID, offer.plugin);
    if (!cell || !list) return {};
    if (offer.stars && !legendaryapi::Ready()) return {};
    for (int attempt = 0; attempt < 32; ++attempt) {
        RE::BSScrapArray<RE::CALCED_OBJECT> calculated;
        list->CalculateCurrentFormListForRef(player, calculated, false);
        static thread_local std::mt19937 rng{std::random_device{}()};
        std::shuffle(calculated.begin(), calculated.end(), rng);
        if (offer.stars) std::stable_sort(calculated.begin(), calculated.end(), [](const auto& a, const auto& b) {
            return legendaryapi::RecentPenalty(a.object ? a.object->formID : 0) <
                   legendaryapi::RecentPenalty(b.object ? b.object->formID : 0);
        });
        for (auto& entry : calculated) {
            if (!entry.object || (!entry.object->As<RE::TESObjectWEAP>() && !entry.object->As<RE::TESObjectARMO>())) continue;
            if (offer.stars && attempt < 8 && legendaryapi::RecentPenalty(entry.object->formID)) continue;
            auto* weapon = entry.object->As<RE::TESObjectWEAP>();
            const auto type = weapon ? *weapon->weaponData.type : RE::WEAPON_TYPE::kNone;
            if (type == RE::WEAPON_TYPE::kGrenade || type == RE::WEAPON_TYPE::kMine) continue;
            RE::NEW_REFR_DATA spawn;
            spawn.location = player->data.location;
            spawn.direction = player->data.angle;
            spawn.object = entry.object;
            spawn.interior = cell->IsInterior() ? cell : nullptr;
            spawn.world = cell->IsInterior() ? nullptr : cell->worldSpace;
            spawn.instanceFilter = &entry.instanceFilter;
            spawn.initiallyDisabled = true;
            auto item = data->CreateReferenceAtLocation(spawn).get();
            if (!item) continue;
            const bool complete = !offer.stars || legendaryapi::AttachCandidate(item.get(), offer.stars);
            auto* instance = item->extraList ? item->extraList->GetByType<RE::ExtraInstanceData>() : nullptr;
            if (complete && entry.object->GetPlayable(instance ? instance->data.get() : nullptr)) {
                if (cnd::Enabled() && entry.object->As<RE::TESObjectWEAP>() && item->extraList)
                    item->extraList->SetHealthPerc(1.5F);
                return item;
            }
            item->SetWantsDelete(true);
        }
    }
    return {};
}
}

void Install()
{
    vendor = b21tfa::forms::LookupForm<RE::TESNPC>(0x3F878E, "SeventySix.esm");
}

bool IsVendor(RE::TESObjectREFR* reference)
{
    return reference && vendor && reference->GetObjectReference() == vendor &&
        !reference->IsDeleted() && !reference->IsDisabled();
}

std::vector<Offer> Offers()
{
    std::vector<Offer> result;
    if (!legendaryapi::Ready()) return result;
    constexpr auto ranks = 3U;
    const std::array<std::uint32_t, 3> armor{15,30,60}, weapon{25,50,100}, power{50,75,120}, any{20,45,90};
    for (std::uint32_t star = 1; star <= ranks; ++star) {
        // Armor, weapon or power armor, a third each; priced below the category offers.
        if (b21tfa::forms::LookupForm<RE::TESLevItem>(0xFFF1E2, "B21_TalesFromAppalachia.esm"))
            result.push_back(Offer{i18n::Text("Legendary item"), any[star-1], star, 0xFFF1E2, "B21_TalesFromAppalachia.esm"});
        for (const auto& offer : {
            Offer{i18n::Text("Legendary armor"), armor[star-1], star, 0x417C4A},
            Offer{i18n::Text("Legendary melee weapon"), weapon[star-1], star, 0x417C49},
            Offer{i18n::Text("Legendary ranged weapon"), weapon[star-1], star, 0x417C45},
            Offer{i18n::Text("Legendary power armor"), power[star-1], star, 0x60624D}}) {
            if (b21tfa::forms::LookupForm<RE::TESLevItem>(offer.listID, "SeventySix.esm")) result.push_back(offer);
        }
    }
    // These lists spawn the named weapon through their instance filter, so no stars are rolled.
    constexpr std::uint32_t unique = 150;
    for (const auto& offer : {
        Offer{i18n::Text("Survival mode reward weapon"), unique, 0, 0xFFF1E1, "B21_TalesFromAppalachia.esm"},
        Offer{"Zeta's Revenge", unique, 0, 0x621A93},
        Offer{"Nuka Launcher", unique, 0, 0x8F20EA},
        Offer{"Piercing Love", unique, 0, 0x8F6B2C},
        Offer{"Slasher Axe", unique, 0, 0x8E0709}}) {
        if (b21tfa::forms::LookupForm<RE::TESLevItem>(offer.listID, offer.plugin)) result.push_back(offer);
    }
    // Converted named-weapon recipes take Legendary Modules, 100 Scrip each.
    if (auto* module = b21tfa::forms::LookupForm<RE::TESObjectMISC>(kLegendaryModule, "SeventySix.esm")) {
        const char* name = module->GetFullName();
        result.push_back(Offer{name && *name ? name : i18n::Text("Legendary Module"), 100, 0, 0, "SeventySix.esm", kLegendaryModule});
    }
    return result;
}

RE::TESObjectMISC* Preview(const Offer& offer)
{
    if (offer.itemID) return b21tfa::forms::LookupForm<RE::TESObjectMISC>(offer.itemID, offer.plugin);
    using legendarybox::Kind;
    Kind kind;
    switch (offer.listID) {
    case 0x417C4A: kind = Kind::Armor; break;
    case 0x417C49: kind = Kind::Melee; break;
    case 0x417C45: kind = Kind::Ranged; break;
    case 0x60624D: kind = Kind::PowerArmor; break;
    default: return nullptr;
    }
    return legendarybox::Preview(kind, offer.stars);
}

bool Purchase(const Offer& offer, RE::TESObjectMISC* currency)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto balance = Count(player, currency);
    if (!offer.price || balance < offer.price) return false;
    struct Inventory {
        RE::TESObjectREFR* player;
        std::uint32_t Count(RE::TESBoundObject* item) { return purveyor::Count(player, item); }
        void Add(RE::TESBoundObject* item, std::uint32_t amount) { purveyor::Add(player, item, amount); }
        void Remove(RE::TESBoundObject* item, std::uint32_t amount) {
            RE::TESObjectREFR::RemoveItemData removal{item, static_cast<std::int32_t>(amount)};
            player->RemoveItem(removal);
        }
    } inventory{player};
    if (offer.itemID) {
        auto* item = b21tfa::forms::LookupForm<RE::TESObjectMISC>(offer.itemID, offer.plugin);
        if (!item || !PayScrip(inventory, static_cast<RE::TESBoundObject*>(currency), static_cast<RE::TESBoundObject*>(item),
                offer.price, [&] { Add(player, item, 1); })) {
            spdlog::warn("Purveyor: purchase failed for {:08X}; no completed payment", offer.itemID);
            return false;
        }
        spdlog::info("Purveyor: purchased {:08X} for {} Scrip", item->formID, offer.price);
        return true;
    }
    auto candidate = Prepare(offer);
    if (!candidate) return false;
    auto* object = candidate->GetObjectReference();
    const auto before = Count(player, object);
    const bool success = PayScrip(inventory, static_cast<RE::TESBoundObject*>(currency), object, offer.price, [&] {
        using Mark = void (*)(RE::TESObjectREFR*);
        using Deliver = void (*)(RE::TESObjectREFR*, RE::TESObjectREFR*, std::int32_t);
        static REL::Relocation<Mark> mark{ids::Purveyor::MarkAsPickedUp};
        static REL::Relocation<Deliver> deliver{ids::Purveyor::AddReferenceItem};
        mark(candidate.get());
        deliver(player, candidate.get(), 1);
        candidate->Enable(false);
    });
    if (!success) {
        if (Count(player, object) == before) candidate->SetWantsDelete(true);
        spdlog::warn("Purveyor: purchase failed for {:08X}; no completed payment", object->formID);
        return false;
    }
    spdlog::info("Purveyor: purchased {:08X} with {} effects for {} Scrip", object->formID, offer.stars, offer.price);
    if (offer.stars) legendaryapi::RecordGranted(object->formID);
    return true;
}
}
