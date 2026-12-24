#pragma once
// A locked stack is named by its ExtraUniqueID (owner form ID, base form ID, unique ID), which follows the stack between
// containers (UniqueIDChange moves the key). Saved in Fusion HUD's co-save as record 'ILCK' version 1: the keys' words,
// three uint32 per key.
#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace fusionhud::itemlocks {
    struct Key {
        std::uint32_t owner{}, object{};
        std::uint16_t uid{};
        bool operator==(const Key&) const = default;
    };

    class Locks {
    public:
        bool Contains(Key key) const { return key.uid && std::ranges::find(keys, key) != keys.end(); }
        bool Toggle(Key key) {
            if (!key.uid || !key.owner || !key.object) return false;
            if (Contains(key)) {
                std::erase(keys, key);
                return false;
            }
            keys.push_back(key);
            return true;
        }
        void Add(Key key) {
            if (key.uid && key.owner && key.object && !Contains(key)) keys.push_back(key);
        }
        void Move(Key from, Key to) {
            if (!Contains(from)) return;
            std::erase(keys, from);
            Add(to);
        }
        std::vector<std::uint32_t> Encode() const {
            std::vector<std::uint32_t> words;
            for (const auto key : keys) words.insert(words.end(), {key.owner, key.object, key.uid});
            return words;
        }
        static std::optional<Locks> Decode(std::span<const std::uint32_t> words) {
            if (words.size() % 3 || words.size() / 3 > 65535) return {};
            Locks result;
            for (std::size_t i = 0; i < words.size(); i += 3) {
                if (!words[i] || !words[i + 1] || !words[i + 2] || words[i + 2] > 65535) return {};
                result.Add({words[i], words[i + 1], static_cast<std::uint16_t>(words[i + 2])});
            }
            return result;
        }
        std::vector<Key> keys;
    };

    // ITEM_REMOVE_REASON's values. Using, firing and script RemoveItem send None; a script RemoveItem with a destination
    // sends StoreContainer, and RemoveAllItems(dest, keepOwnership) sends Stealing, so a store or steal is the player's
    // own only while the container menu is up.
    enum class RemoveReason : std::int32_t { None, Stealing, Selling, Dropping, StoreContainer, StoreTeammate };

    constexpr bool Refuses(RemoveReason reason, bool containerMenuOpen) {
        switch (reason) {
            case RemoveReason::Selling:
            case RemoveReason::Dropping: return true;
            case RemoveReason::Stealing:
            case RemoveReason::StoreContainer:
            case RemoveReason::StoreTeammate: return containerMenuOpen;
            default: return false;
        }
    }
}
