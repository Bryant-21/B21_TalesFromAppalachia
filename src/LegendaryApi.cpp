#include "pch.h"
#include "LegendaryApi.h"

#include "EquipmentBonuses.h"
#include "FormLookup.h"
#include "LegendaryBox.h"
#include "LegendaryCrafting/LooseModPool.h"
#include "LegendaryCrafting/LooseModReturn.h"
#include "LegendaryCrafting/QuestRewards.h"

#include "fusionframework/Api.h"
#include "fusionframework/Items.h"

#include <string_view>

namespace b21tfa::legendaryapi {
namespace {
constexpr std::string_view kOwnPlugin = "B21_TalesFromAppalachia.esm";
constexpr std::uint32_t kBountyBossValueID = 0xFFD820;
constexpr std::uint32_t kScorchbeastQueenID = 0x3E2720;

// The Scorchbeast Queen wears the bounty crown whenever she is legendary.
void RankApplied(RE::Actor* actor, int rank)
{
    static auto* queen = b21tfa::forms::LookupForm<RE::TESNPC>(kScorchbeastQueenID, "SeventySix.esm");
    auto* boss = BountyBossValue();
    if (!actor || !queen || !boss || actor->GetNPC() != queen || actor->GetActorValue(*boss) > 0.0F) return;
    actor->SetActorValue(*boss, 1.0F);
    spdlog::info("actor {:08X}: Scorchbeast Queen boss crown enabled at rank {}", actor->formID, rank);
}

const B21Legendary_Provider provider{
    .size = sizeof(B21Legendary_Provider),
    .itemTier = [](const RE::TESBoundObject* object) { return legendarybox::Tier(object); },
    .uniqueItem = [](const RE::TESBoundObject* object, const RE::ExtraDataList* extra) {
        return object && equipmentbonuses::HasUnique(*const_cast<RE::TESBoundObject*>(object), extra);
    },
    .rankApplied = RankApplied,
    .poolsRebuilt = [] { legendarycrafting::LooseModPool::Apply(); },
};

bool EngineOwnsName(const RE::ExtraDataList& extra)
{
    const auto* text = extra.GetByType<RE::ExtraTextDisplayData>();
    return text && (text->displayNameText || text->ownerQuest);
}

bool HasCustomName(const RE::ExtraDataList& extra)
{
    const auto* text = extra.GetByType<RE::ExtraTextDisplayData>();
    return text && text->ownerInstance == RE::ExtraTextDisplayData::DisplayDataType::kCustomName;
}

template <class Form>
const RE::BGSKeywordForm* InstanceKeywords(const typename Form::InstanceData& base, const RE::ExtraDataList& extra)
{
    const auto* instance = extra.GetByType<RE::ExtraInstanceData>();
    const auto* data = instance && instance->data ? static_cast<const typename Form::InstanceData*>(instance->data.get()) : &base;
    return data->keywords;
}

// FO76 names its uniques (The Fixer, Perfect Storm) from a CustomItemName_ keyword a unique OMOD adds.
const RE::BGSKeyword* UniqueNameKeyword(const RE::TESBoundObject& object, const RE::ExtraDataList& extra)
{
    const RE::BGSKeywordForm* keywords = nullptr;
    if (const auto* weapon = object.As<RE::TESObjectWEAP>()) keywords = InstanceKeywords<RE::TESObjectWEAP>(weapon->weaponData, extra);
    else if (const auto* armor = object.As<RE::TESObjectARMO>()) keywords = InstanceKeywords<RE::TESObjectARMO>(armor->armorData, extra);
    for (std::uint32_t i = 0; keywords && i < keywords->numKeywords; ++i) {
        const auto* keyword = keywords->keywords[i];
        const char* editorID = keyword ? keyword->formEditorID.c_str() : nullptr;
        if (editorID && std::string_view{editorID}.starts_with("CustomItemName_")) return keyword;
    }
    return nullptr;
}

// After B21_Legendary's effect prefix (order 100): a FO76 unique keeps its own name, unprefixed.
const char* UniqueName(const RE::TESBoundObject* object, const RE::ExtraDataList* extra, const char* name)
{
    const bool gear = object && (object->Is(RE::ENUM_FORM_ID::kWEAP) || object->Is(RE::ENUM_FORM_ID::kARMO));
    if (!name || !*name || !gear || !extra || EngineOwnsName(*extra) || HasCustomName(*extra)) return name;
    const auto* keyword = UniqueNameKeyword(*object, *extra);
    const auto* instance = keyword ? extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
    if (!instance || !instance->values) return name;
    for (const auto& attached : instance->GetIndexData()) {
        const auto* mod = attached.disabled ? nullptr : RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(attached.objectID);
        const char* uniqueName = mod ? mod->GetFullName() : nullptr;
        if (!uniqueName || !*uniqueName) continue;
        for (const auto& property : mod->GetBuffer<RE::BGSMod::Property::Mod>(1))
            if (property.target == 31 && property.type == RE::BGSMod::Property::TYPE::kForm &&
                (property.op == RE::BGSMod::Property::OP::kAdd || property.op == RE::BGSMod::Property::OP::kSet) &&
                property.data.form == keyword)
                return uniqueName;
    }
    return name;
}
}

const B21Legendary_Api* Api()
{
    static const B21Legendary_Api* api{};
    if (!api) api = fusionframework::api::Find<B21Legendary_Api>(kB21LegendaryApi);
    return api;
}

bool Ready()
{
    const auto* api = Api();
    return (FUSIONFRAMEWORK_API_HAS(api, ready) && api->ready) && api->ready();
}

int ItemStars(const RE::TESBoundObject* object, const RE::ExtraDataList* extra)
{
    const auto* api = Api();
    return (FUSIONFRAMEWORK_API_HAS(api, itemStars) && api->itemStars) ? api->itemStars(object, extra) : 0;
}

int StarSlot(const RE::BGSMod::Attachment::Mod* mod)
{
    const auto* api = Api();
    return (FUSIONFRAMEWORK_API_HAS(api, starSlot) && api->starSlot) ? api->starSlot(mod) : 0;
}

bool AttachCandidate(RE::TESObjectREFR* item, unsigned stars)
{
    const auto* api = Api();
    return (FUSIONFRAMEWORK_API_HAS(api, attachCandidate) && api->attachCandidate) && api->attachCandidate(item, stars);
}

bool GenerateItem(RE::TESObjectREFR* container, int stars)
{
    const auto* api = Api();
    return (FUSIONFRAMEWORK_API_HAS(api, generateItem) && api->generateItem) && api->generateItem(container, stars);
}

bool ForceRank(RE::Actor* actor, int rank)
{
    const auto* api = Api();
    return (FUSIONFRAMEWORK_API_HAS(api, forceRank) && api->forceRank) && api->forceRank(actor, rank);
}

unsigned RecentPenalty(std::uint32_t baseFormID)
{
    const auto* api = Api();
    return (FUSIONFRAMEWORK_API_HAS(api, recentPenalty) && api->recentPenalty) ? api->recentPenalty(baseFormID) : 0;
}

void RecordGranted(std::uint32_t baseFormID)
{
    if (const auto* api = Api(); (FUSIONFRAMEWORK_API_HAS(api, recordGranted) && api->recordGranted)) api->recordGranted(baseFormID);
}

RE::ActorValueInfo* BountyBossValue()
{
    return b21tfa::forms::LookupForm<RE::ActorValueInfo>(kBountyBossValueID, kOwnPlugin);
}

void Install()
{
    if (!fusionframework::items::AddNameDecorator(110, UniqueName))
        spdlog::error("legendary: FO76 unique item names unavailable");
    legendarycrafting::LooseModReturn::Install();
    const auto* api = Api();
    if (!(FUSIONFRAMEWORK_API_HAS(api, addProvider) && api->addProvider)) {
        spdlog::warn("legendary: B21_Legendary not loaded; no legendary stars, drops or Scrip items");
        return;
    }
    api->addProvider(&provider);
}

void OnMessage(std::uint32_t type, void* data)
{
    switch (type) {
    case F4SE::MessagingInterface::kPreLoadGame:
        legendarycrafting::QuestRewards::SetLoading(true);
        break;
    case F4SE::MessagingInterface::kNewGame:
        legendarycrafting::QuestRewards::SetLoading(true);
        legendarycrafting::QuestRewards::SetLoading(false);
        break;
    case F4SE::MessagingInterface::kPostLoadGame:
        if (data) legendarycrafting::QuestRewards::SetLoading(false);
        break;
    default:
        break;
    }
}

bool Register()
{
    auto* papyrus = F4SE::GetPapyrusInterface();
    if (!papyrus || !F4SE::GetTaskInterface()) return false;
    return papyrus->Register([](RE::BSScript::IVirtualMachine* vm) {
        if (!vm) return false;
        constexpr const char* kScript = "B21_TFA_LegendaryStarsNative";
        vm->BindNativeMethod(kScript, "IsReady", +[](std::monostate) { return Ready(); });
        vm->BindNativeMethod(kScript, "GetRankValue", +[](std::monostate) -> RE::ActorValueInfo* {
            const auto* api = Api();
            return (FUSIONFRAMEWORK_API_HAS(api, rankValue) && api->rankValue) ? api->rankValue() : nullptr;
        });
        vm->BindNativeMethod(kScript, "GetBountyBossValue", +[](std::monostate) { return BountyBossValue(); });
        return legendarycrafting::QuestRewards::Register(vm);
    });
}
}
