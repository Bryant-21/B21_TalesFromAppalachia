#include "pch.h"
#include "FormLookup.h"
#include "PerkDescription.h"

namespace b21tfa {
std::string ResolvePerkDescriptionGlobals(std::string_view text, std::string_view plugin)
{
    return ExpandPerkDescriptionGlobals(text, [plugin](std::uint32_t id) -> std::optional<float> {
        const auto* global = forms::LookupForm<RE::TESGlobal>(id, plugin);
        return global ? std::optional(global->value) : std::nullopt;
    });
}
}
