#include "pch.h"
#include "PhotoModeSky.h"
#include "FormLookup.h"
#include "GameIDs.h"

#include <RE/C/Calendar.h>
#include <RE/S/Sky.h>
#include <RE/T/TESWeather.h>
#include <cstring>
#include <format>
#include <optional>

namespace b21tfa::photomode::sky {
namespace {
struct Weather {
    std::uint32_t id;
    const char* plugin;
    const char* label;
};
// Options skip forms the installed masters lack.
constexpr Weather kWeathers[]{
    {0x4398AE, "SeventySix.esm", "$B21_PM_WeatherClear"},                // NewWeatherClear_i
    {0x2DB890, "SeventySix.esm", "$B21_PM_WeatherOvercast"},             // NewWeatherOvercast
    {0x2DB88D, "SeventySix.esm", "$B21_PM_WeatherFoggy"},                // NewWeatherFoggy
    {0x2DB88E, "SeventySix.esm", "$B21_PM_WeatherMisty"},                // NewWeatherMisty
    {0x2DB892, "SeventySix.esm", "$B21_PM_WeatherRain"},                 // NewWeatherRain
    {0x76B55A, "SeventySix.esm", "$B21_PM_WeatherThunderstorm"},         // ATX_Weather_Thunderstorm
    {0x2DB891, "SeventySix.esm", "$B21_PM_WeatherRadstorm"},             // NewWeatherRadstorm
    {0x7263BD, "SeventySix.esm", "$B21_PM_WeatherSnow"},                 // ATX_Weather_Snow01
    {0x7B24CF, "SeventySix.esm", "$B21_PM_WeatherAurora"},               // ATX_Weather_SnowAurora01
    {0x8B0D79, "SeventySix.esm", "$B21_PM_WeatherRainbow"},              // ATX_Weather_Rainbow
    {0x8F2158, "SeventySix.esm", "$B21_PM_WeatherBloodMoon"},            // S26_Weather_BloodMoon
    {0x3AA623, "SeventySix.esm", "$B21_PM_WeatherToxicValley"},          // NewWeatherClear_Toxic
    {0x3A1AA0, "SeventySix.esm", "$B21_PM_WeatherMire"},                 // NewWeatherMisty_Swamp
    {0x43E30D, "SeventySix.esm", "$B21_PM_WeatherCranberryBog"},         // NewWeatherOvercast_Bog
    {0x509F0C, "SeventySix.esm", "$B21_PM_WeatherAshHeap"},              // NewWeatherAshstorm_MTR
    {0x2BDCA8, "SeventySix.esm", "$B21_PM_WeatherNukeZone"},             // NewWeatherPostNukeBlast
    {0x02B52A, "Fallout4.esm", "$B21_PM_WeatherCommonwealthClear"},      // CommonwealthClear
    {0x1C8556, "Fallout4.esm", "$B21_PM_WeatherCommonwealthOvercast"},   // CommonwealthOvercast
    {0x1C3473, "Fallout4.esm", "$B21_PM_WeatherCommonwealthFoggy"},      // CommonwealthFoggy
    {0x1CA7E4, "Fallout4.esm", "$B21_PM_WeatherCommonwealthRain"},       // CommonwealthRain
    {0x1C3D5E, "Fallout4.esm", "$B21_PM_WeatherCommonwealthRadstorm"},   // CommonwealthGSRadstorm
};
constexpr std::size_t kHourScan = 0x200;
// Clouds::bForceUpdate and PlayerRegionState::pLastKnownWeatherRegion; UndoCameraMoveTransition writes both at
// these offsets on OG 1.10.163 and AE 1.11.240.
constexpr std::size_t kCloudsForceUpdate = 0x512, kLastWeatherRegion = 0x48;
// Set by ForceWeather, cleared by Sky::Update: precipitation, sounds and effects are rebuilt for the current weather.
constexpr auto kWeatherForced = static_cast<RE::Sky::Flags>(1 << 1);

using GetHour = float (*)(RE::Calendar*);
GetHour originalGetHour{};
REL::Trampoline trampoline{"B21_PhotoModeSky"};
std::optional<float> hour;
RE::TESWeather* weather{};
std::vector<RE::TESWeather*> choices;
// The engine's one weather-state buffer, as WorldCameraMode transitions use it, holds the sky from before the
// first Photo Mode change.
bool held{};
void* region{};

// Only Sky::Update's hour comes from here, so the calendar, game-time timers and NPC schedules keep the real time.
float SkyHour(RE::Calendar* calendar)
{
    const float result = hour ? *hour : originalGetHour(calendar);
    // Sky::UpdateWeather replaces any weather, forced ones included, once the sky hour runs its duration past
    // lastWeatherUpdate. Pinning it keeps the chosen sky until Photo Mode restores the original.
    if (auto* sky = held ? RE::Sky::GetSingleton() : nullptr) sky->lastWeatherUpdate = result;
    return result;
}

void WeatherState(RE::Sky* sky, RE::Sky::WeatherStateOperation operation)
{
    using Perform = void (*)(RE::Sky*, RE::Sky::WeatherStateOperation);
    static REL::Relocation<Perform> perform{ids::PhotoMode::PerformWeatherStateOp};
    perform(sky, operation);
}

// ForceWeather clears it, and with no region the next weather update rolls a new region weather instead of
// keeping the restored one.
void*& LastWeatherRegion()
{
    static REL::Relocation<std::byte**> state{ids::PhotoMode::PlayerRegionState};
    return *reinterpret_cast<void**>(*state + kLastWeatherRegion);
}

// Main::OnIdle_UpdateSky skips Sky::Update under Freeze Time; WorldCameraMode refreshes a restored sky this way.
// Sky::LoadGame does not reload cloud textures, so without the force flag the forced weather's clouds stay.
void Refresh(RE::Sky* sky)
{
    using Update = void (*)(RE::Sky*, float);
    static REL::Relocation<Update> update{RE::ID::Sky::Update};
    if (sky->clouds) *reinterpret_cast<bool*>(reinterpret_cast<std::byte*>(sky->clouds) + kCloudsForceUpdate) = true;
    update(sky, 0.0F);
}

// Every change starts again from the original sky, so a selection back to Current needs no separate undo.
void Apply()
{
    auto* sky = RE::Sky::GetSingleton();
    if (!sky) return;
    if (held) {
        // kRestore only adds what the saved weather has: without the reset a clear sky keeps the chosen weather's snow
        // falling, and without the flag the saved weather's own sounds stay off.
        using Reset = void (*)(RE::Sky*);
        static REL::Relocation<Reset> reset{ids::PhotoMode::ResetWeather};
        reset(sky);
        WeatherState(sky, RE::Sky::WeatherStateOperation::kRestore);
        sky->flags.set(kWeatherForced);
        LastWeatherRegion() = region;
        held = false;
    }
    if (hour || weather) {
        WeatherState(sky, RE::Sky::WeatherStateOperation::kSave);
        region = LastWeatherRegion();
        held = true;
        if (weather) sky->ForceWeather(weather, true);
    }
    Refresh(sky);
}

bool Calls(std::uintptr_t site, std::uintptr_t target)
{
    std::int32_t displacement{};
    std::memcpy(&displacement, reinterpret_cast<const void*>(site + 1), sizeof(displacement));
    return *reinterpret_cast<const std::uint8_t*>(site) == 0xE8 && site + 5 + displacement == target;
}
}

bool Install()
{
    if (originalGetHour) return true;
    REL::Relocation<std::uintptr_t> update{RE::ID::Sky::Update}, getHour{ids::PhotoMode::CalendarGetHour};
    std::vector<std::uintptr_t> sites;
    for (std::size_t offset = 0; offset + 5 <= kHourScan; ++offset)
        if (Calls(update.address() + offset, getHour.address())) sites.push_back(update.address() + offset);
    if (sites.size() != 1) {
        spdlog::warn("PhotoMode: Sky::Update has {} Calendar::GetHour calls in its first {:#x} bytes; Time of Day off",
            sites.size(), kHourScan);
        return false;
    }
    trampoline.create(64);
    originalGetHour = reinterpret_cast<GetHour>(trampoline.write_call<5>(sites.front(), &SkyHour));
    return true;
}

std::vector<std::string> Options(std::string_view name)
{
    auto* sky = RE::Sky::GetSingleton();
    if (!sky || sky->mode != RE::Sky::Mode::kFull || (name == kTimeOfDay && !originalGetHour)) return {};
    std::vector<std::string> options{"$B21_PM_SkyCurrent"};
    if (name == kTimeOfDay) {
        for (unsigned value = 0; value < 24; ++value) options.push_back(std::format("{:02}:00", value));
    } else if (name == kWeather) {
        choices.clear();
        for (const auto& [id, plugin, label] : kWeathers) {
            if (auto* form = forms::LookupForm<RE::TESWeather>(id, plugin)) {
                choices.push_back(form);
                options.push_back(label);
            }
        }
        if (choices.empty()) return {};
    } else return {};
    return options;
}

bool Select(std::string_view name, unsigned index)
{
    if (name == kTimeOfDay && originalGetHour && index <= 24) hour = index ? std::optional(float(index - 1)) : std::nullopt;
    else if (name == kWeather && index <= choices.size()) weather = index ? choices[index - 1] : nullptr;
    else return false;
    Apply();
    return true;
}

void End()
{
    hour.reset();
    weather = nullptr;
    if (held) Apply();
}
}
