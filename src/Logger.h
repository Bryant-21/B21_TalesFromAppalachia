#pragma once
#include "fusionframework/Log.h"

namespace b21tfa::logger {

inline void init()
{
    fusionframework::log::Init("B21_TalesFromAppalachia");
}

} // namespace b21tfa::logger
