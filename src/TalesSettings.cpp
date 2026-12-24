#include "pch.h"
#include "TalesSettings.h"
#include "fusionframework/Paths.h"

namespace b21tfa::settings {
namespace {
    constexpr unsigned char kShipped[] = {
#include "B21_TalesFromAppalachia.toml.h"
    };

    fusionframework::config::Store& Store()
    {
        static fusionframework::config::Store store(
            fusionframework::paths::GameRoot() / "Data" / "F4SE" / "Plugins" / "B21_TalesFromAppalachia.toml",
            {reinterpret_cast<const char*>(kShipped), sizeof(kShipped)});
        return store;
    }
}

std::filesystem::path Path()
{
    return Store().Path();
}

config::Document Load()
{
    return Store().Load();
}

bool Update(const std::function<void(config::Document&)>& edit)
{
    return Store().Update(edit);
}

bool Reset()
{
    return Store().Reset();
}
}
