#include "PhotoGalleryFiles.h"

#include <algorithm>
#include <array>
#include <cwctype>
#include <fstream>

namespace b21tfa::photo_gallery::files {
namespace {

std::wstring Lower(std::wstring value)
{
    std::ranges::transform(value, value.begin(), [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return value;
}

bool ReadPngDimensions(const std::filesystem::path& path, std::uint32_t& width, std::uint32_t& height)
{
    std::array<unsigned char, 24> header{};
    std::ifstream stream(path, std::ios::binary);
    if (!stream.read(reinterpret_cast<char*>(header.data()), header.size())) return false;
    constexpr std::array<unsigned char, 8> signature{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (!std::equal(signature.begin(), signature.end(), header.begin()) ||
        std::string_view(reinterpret_cast<const char*>(header.data() + 12), 4) != "IHDR") return false;
    const auto read32 = [&](std::size_t offset) {
        return (static_cast<std::uint32_t>(header[offset]) << 24) |
               (static_cast<std::uint32_t>(header[offset + 1]) << 16) |
               (static_cast<std::uint32_t>(header[offset + 2]) << 8) |
               static_cast<std::uint32_t>(header[offset + 3]);
    };
    width = read32(16);
    height = read32(20);
    if (!width || !height || width > 32768 || height > 32768) return false;
    constexpr std::array<unsigned char, 12> endChunk{0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xAE, 0x42, 0x60, 0x82};
    std::array<unsigned char, 12> tail{};
    stream.clear();
    stream.seekg(-static_cast<std::streamoff>(tail.size()), std::ios::end);
    return stream.read(reinterpret_cast<char*>(tail.data()), tail.size()) && tail == endChunk;
}

}

std::wstring Key(const std::filesystem::path& path)
{
    std::error_code ec;
    auto normalized = std::filesystem::weakly_canonical(path, ec);
    if (ec) normalized = std::filesystem::absolute(path, ec);
    return Lower((ec ? path : normalized).lexically_normal().native());
}

std::vector<Photo> Scan(const std::filesystem::path& directory, std::wstring_view prefixValue)
{
    std::vector<Photo> result;
    std::error_code ec;
    std::filesystem::directory_iterator entries(directory,
        std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec) return result;
    const auto prefix = Lower(std::wstring{prefixValue});
    for (const auto& entry : entries) {
        if (entry.is_symlink(ec) || ec) { ec.clear(); continue; }
        if (!entry.is_regular_file(ec) || ec) { ec.clear(); continue; }
        const auto& path = entry.path();
        const auto name = Lower(path.filename().native());
        if (Lower(path.extension().native()) != L".png") continue;
        if (!prefix.empty() && !name.starts_with(prefix)) continue;
        Photo photo;
        photo.path = path;
        photo.size = entry.file_size(ec);
        if (ec || !photo.size) { ec.clear(); continue; }
        photo.modified = entry.last_write_time(ec);
        if (ec || !ReadPngDimensions(path, photo.width, photo.height)) { ec.clear(); continue; }
        result.push_back(std::move(photo));
    }
    std::ranges::sort(result, [](const Photo& left, const Photo& right) {
        if (left.modified != right.modified) return left.modified > right.modified;
        return left.path.filename().native() > right.path.filename().native();
    });
    return result;
}

Snapshot Stamp(const std::vector<Photo>& photos)
{
    Snapshot result;
    for (const auto& photo : photos) result.emplace(Key(photo.path), std::pair{photo.size, photo.modified});
    return result;
}

std::optional<Photo> FirstChanged(const std::vector<Photo>& photos, const Snapshot& before)
{
    for (const auto& photo : photos) {
        const auto prior = before.find(Key(photo.path));
        if (prior == before.end() || prior->second.first != photo.size || prior->second.second != photo.modified) return photo;
    }
    return std::nullopt;
}

}
