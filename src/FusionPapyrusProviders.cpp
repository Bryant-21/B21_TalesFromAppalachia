#include "pch.h"
#include "FusionPapyrusProviders.h"
#include "Keypad.h"
#include "NukeZones.h"
#include "PhotoMode.h"

#include "fusionpapyrus/Providers.h"

// Tales systems behind Fusion:FO76 functions (FusionPapyrus Providers.h): IsInNukeZone, GetKeypadCodeLength,
// ShowSelfieMenu.
namespace b21tfa::fusionpapyrusproviders {
namespace {
bool IsInNukeZone(RE::TESObjectREFR* ref)
{
    const auto* cell = ref ? ref->GetParentCell() : nullptr;
    const auto* world = cell ? cell->worldSpace : nullptr;
    return world && nukes::OverlapsZone(world->GetFormID(), ref->GetPositionX(), ref->GetPositionY(), 0.0F);
}

void OpenPhotoMode()
{
    if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask([] { photomode::Open(); });
}

const FusionPapyrus_NukeZones nukeZoneTable{ sizeof(FusionPapyrus_NukeZones), IsInNukeZone };
const FusionPapyrus_Keypad keypadTable{ sizeof(FusionPapyrus_Keypad), keypad::CodeLength };
const FusionPapyrus_PhotoMode photoModeTable{ sizeof(FusionPapyrus_PhotoMode), OpenPhotoMode };
}

void Register()
{
    namespace providers = fusionpapyrus::providers;
    const bool ok = providers::Provide(providers::kNukeZones, &nukeZoneTable) && providers::Provide(providers::kKeypad, &keypadTable) &&
                    providers::Provide(providers::kPhotoMode, &photoModeTable);
    if (!ok) spdlog::warn("FusionPapyrus providers not registered (FusionPapyrus.dll missing?)");
}
}
