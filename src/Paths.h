#pragma once
#include "fusionframework/Paths.h"

namespace b21tfa::paths {

inline const std::filesystem::path& data_dir()
{
    static const auto dir = fusionframework::paths::DataDir("B21_TalesFromAppalachia");
    return dir;
}

} // namespace b21tfa::paths
