#include "MenuPresentationRules.h"

#include <algorithm>
#include <cctype>

namespace b21tfa::menupresentation {

std::optional<std::filesystem::path> MusicResource(std::string_view music)
{
    constexpr std::string_view root = "Music/B21/TalesFromAppalachia/Menu/";
    constexpr std::string_view legacy = "F4SE/Plugins/B21_TalesFromAppalachia/menu-media/Music/";
    if (music.starts_with(root)) music.remove_prefix(root.size());
    else if (music.starts_with(legacy)) music.remove_prefix(legacy.size());
    else return std::nullopt;
    if (music.find_first_of("/\\:") != std::string_view::npos || music.find("..") != std::string_view::npos ||
        !music.ends_with(".xwm")) return std::nullopt;
    return std::filesystem::path(std::string(root) + std::string(music));
}

std::optional<std::size_t> ChoosePair(std::span<const MediaPair> valid,
    std::string_view previousId, std::mt19937& random)
{
    if (valid.empty()) return std::nullopt;
    std::vector<std::size_t> choices;
    choices.reserve(valid.size());
    for (std::size_t i = 0; i < valid.size(); ++i)
        if (valid.size() == 1 || valid[i].id != previousId) choices.push_back(i);
    if (choices.empty()) return std::nullopt;
    std::uniform_int_distribution<std::size_t> pick(0, choices.size() - 1);
    return choices[pick(random)];
}

std::optional<std::size_t> FindPair(std::span<const MediaPair> valid, std::string_view id)
{
    for (std::size_t i = 0; i < valid.size(); ++i)
        if (std::ranges::equal(valid[i].id, id, [](char left, char right) {
                return std::tolower(static_cast<unsigned char>(left)) == std::tolower(static_cast<unsigned char>(right));
            }))
            return i;
    return std::nullopt;
}

std::optional<photo_gallery::CatalogEntry> ChoosePhoto(
    std::span<const photo_gallery::CatalogEntry> catalog,
    const std::function<bool(const photo_gallery::CatalogEntry&)>& valid,
    std::mt19937& random)
{
    std::vector<std::size_t> choices;
    for (std::size_t i = 0; i < catalog.size(); ++i)
        if (catalog[i].source != photo_gallery::Source::Legacy) choices.push_back(i);
    std::shuffle(choices.begin(), choices.end(), random);
    for (const auto index : choices)
        if (valid(catalog[index])) return catalog[index];
    return std::nullopt;
}

std::vector<std::size_t> LoadScreenCandidates(std::span<const ScreenState> states)
{
    std::vector<std::size_t> passed, unconditioned;
    for (std::size_t i = 0; i < states.size(); ++i) {
        if (states[i] == ScreenState::Passed) passed.push_back(i);
        else if (states[i] == ScreenState::Unconditioned) unconditioned.push_back(i);
    }
    return passed.empty() ? unconditioned : passed;
}

}
