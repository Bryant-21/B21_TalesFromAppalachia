#include "pch.h"
#include "TalesConfig.h"
#include "TalesConfigMenu.h"
#include "TalesSettings.h"
#include "PhotoMode.h"
#include "ScaleformTranslations.h"
#include "UiText.h"

#include "fusionui/PauseMenu.h"

namespace b21tfa::talesconfig {

void Install()
{
    RegisterMenu();
    translations::Load();
    fusionui::pause::AddEntry({.id = "tales.photomode", .label = i18n::Text("PHOTO MODE"),
        .shown = [] { return settings::Load().GetBool("PhotoMode", "bEnabled", true); },
        .enabled = [] { return photomode::CanOpenFromPauseMenu("PauseMenu"); },
        .activate = [] { photomode::OpenFromPauseMenu("PauseMenu"); }});
    spdlog::info("tales config: shared settings panel registered; PHOTO MODE added to the pause menu");
}
}
