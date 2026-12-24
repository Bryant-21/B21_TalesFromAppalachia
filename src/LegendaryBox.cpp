#include "pch.h"
#include "FormLookup.h"
#include "LegendaryBox.h"
#include "ResourceExists.h"
#include "UiText.h"
#include <RE/I/IFormFactory.h>
#include <mutex>
#include <unordered_map>

namespace b21tfa::legendarybox {
namespace {
std::mutex tierMutex;
std::unordered_map<const RE::TESBoundObject*, int> tiers;

RE::BGSTransform* PreviewTransform()
{
    static auto* transform = []() -> RE::BGSTransform* {
        auto* source = b21tfa::forms::LookupForm<RE::BGSTransform>(0x548799, "SeventySix.esm");
        if (!source) return nullptr;
        auto* factory = RE::IFormFactory::GetFormFactories()[static_cast<std::size_t>(RE::ENUM_FORM_ID::kTRNS)];
        auto* created = factory ? factory->DoCreate() : nullptr;
        auto* copy = created ? created->As<RE::BGSTransform>() : nullptr;
        if (!copy) return source;
        // Other converted items share this TRNS; keep the smaller box pose process-local.
        copy->data = source->data;
        copy->data.scale *= 0.4F;
        return copy;
    }();
    return transform;
}
}

int Tier(const RE::TESBoundObject* item)
{
    std::lock_guard lock(tierMutex);
    const auto found = tiers.find(item);
    return found == tiers.end() ? 0 : found->second;
}

bool Apply(RE::TESObjectMISC& item, int tier, Kind kind)
{
    static const bool available = [] {
        const bool found = resource::Exists("Meshes\\props\\legendaryitembox\\legnedaryitembox.nif");
        if (!found) spdlog::error("Legendary box mesh missing from the converted assets");
        return found;
    }();
    if (!available) return false;
    auto* data = RE::TESDataHandler::GetSingleton();
    const auto id = MaterialSwap(kind, tier);
    auto* swap = id && data ? b21tfa::forms::LookupForm<RE::BGSMaterialSwap>(id, "SeventySix.esm") : nullptr;
    if (id && !swap) return false;
    item.SetModel("props\\legendaryitembox\\legnedaryitembox.nif");
    item.swapForm = swap;
    item.colorRemappingIndex = 0.0F;
    item.boundData.boundMin = {-55, -29, 0};
    item.boundData.boundMax = {55, 28, 50};
    item.previewTransform.transform = PreviewTransform();
    { std::lock_guard lock(tierMutex); tiers.insert_or_assign(&item, std::clamp(tier, 1, 5)); }
    return true;
}

RE::TESObjectMISC* Preview(Kind kind, int tier)
{
    // Inventory model loads are asynchronous. Keep these non-inventory forms alive for the process.
    static RE::TESObjectMISC* forms[5][3]{};
    auto*& form = forms[static_cast<unsigned>(kind)][ArtworkTier(tier) - 1];
    if (form) return form;
    auto* factory = RE::IFormFactory::GetFormFactories()[static_cast<std::size_t>(RE::ENUM_FORM_ID::kMISC)];
    auto* created = factory ? factory->DoCreate() : nullptr;
    auto* item = created ? created->As<RE::TESObjectMISC>() : nullptr;
    if (!item) return nullptr;
    if (!Apply(*item, tier, kind)) { delete item; return nullptr; }
    item->fullName = i18n::Text("Legendary item");
    form = item;
    return form;
}
}
