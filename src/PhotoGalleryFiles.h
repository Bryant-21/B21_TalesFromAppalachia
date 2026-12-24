#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace b21tfa::photo_gallery::files {

struct Photo {
    std::filesystem::path path;
    std::uintmax_t size{};
    std::filesystem::file_time_type modified{};
    std::uint32_t width{};
    std::uint32_t height{};
};

using Snapshot = std::unordered_map<std::wstring,
    std::pair<std::uintmax_t, std::filesystem::file_time_type>>;

std::wstring Key(const std::filesystem::path& path);
std::vector<Photo> Scan(const std::filesystem::path& directory, std::wstring_view prefix);
Snapshot Stamp(const std::vector<Photo>& photos);
std::optional<Photo> FirstChanged(const std::vector<Photo>& photos, const Snapshot& before);

}
