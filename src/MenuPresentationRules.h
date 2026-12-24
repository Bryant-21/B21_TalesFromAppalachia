#pragma once

#include "PhotoGallery.h"

#include <functional>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

namespace b21tfa::menupresentation {

struct MediaPair {
    std::string id;
    std::filesystem::path loop;
    std::filesystem::path music;
};

std::optional<std::filesystem::path> MusicResource(std::string_view music);

std::optional<std::size_t> ChoosePair(std::span<const MediaPair> valid,
    std::string_view previousId, std::mt19937& random);

std::optional<std::size_t> FindPair(std::span<const MediaPair> valid, std::string_view id);

std::optional<photo_gallery::CatalogEntry> ChoosePhoto(
    std::span<const photo_gallery::CatalogEntry> catalog,
    const std::function<bool(const photo_gallery::CatalogEntry&)>& valid,
    std::mt19937& random);

// An FO76 loading screen at the destination: no conditions, conditions that pass, or conditions that fail (or that
// Tales can't answer as FO76 does).
enum class ScreenState { Unconditioned, Passed, Failed };

// The screens FO4's LoadingMenu::PopulateLoadScreens picks among: the passing conditioned ones, else the unconditioned.
std::vector<std::size_t> LoadScreenCandidates(std::span<const ScreenState> states);

}
