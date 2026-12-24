#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#	define NOMINMAX
#endif

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include <F4SE/F4SE.h>
#include <RE/Fallout.h>
#include "PapyrusCompat.h"

// CommonLib gives RE::Actor no TYPE_ID, so it inherits ObjectReference's: the VM then refuses the Actor arguments we pass
// ("Type mismatch for argument") and leaves natives that declare Actor unbound ("does not match existing signature").
namespace RE::BSScript {
template <>
[[nodiscard]] constexpr std::uint32_t GetVMTypeID<Actor>() noexcept { return static_cast<std::uint32_t>(ENUM_TYPE_ID::kActor); }
}

#include <REL/Relocation.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/spdlog.h>

#include <Windows.h>
#include <ShlObj.h>
#include <combaseapi.h>
