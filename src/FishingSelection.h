#pragma once

#include "FishingConditions.h"

namespace b21tfa::fishing {

struct Selection {
    const Record* fish{};
    std::uint16_t quantity{};
};

class CatchSelector {
public:
    CatchSelector(const Catalog& catalog, Conditions& conditions, Random& random) :
        catalog_(catalog), conditions_(conditions), random_(random) {}

    Selection Select(std::uint32_t sourceID)
    {
        std::unordered_set<std::uint32_t> active;
        return Select(sourceID, active);
    }

private:
    Selection Select(std::uint32_t sourceID, std::unordered_set<std::uint32_t>& active)
    {
        const auto* record = catalog_.Find(sourceID);
        if (!record) throw std::runtime_error("Missing fishing selection record: " + catalog_.SourceKey(sourceID));
        if (record->signature == "FISH") return {record, 1};
        if (!active.insert(sourceID).second) throw std::runtime_error("Cyclic fishing catch list");
        const auto list = catalog_.List(*record);
        if (list.flags != 0 && list.flags != 3 && list.flags != 64 && list.flags != 65 && list.flags != 512)
            throw std::runtime_error("Unsupported fishing catch list flags: " + record->editorID);
        for (const auto* name : {"LVLD", "ONAM", "LVMV", "LVCV"}) {
            if (const auto* field = record->Find(name)) {
                for (const auto byte : field->bytes)
                    if (byte) throw std::runtime_error("Unsupported fishing list override: " + record->editorID);
            }
        }
        for (const auto& entry : list.entries) {
            if (entry.level != 1.0f || entry.quantity < 0.0f || entry.quantity > 65535.0f ||
                entry.objectValue < 0.0f || entry.objectValue > 65535.0f)
                throw std::runtime_error("Unsupported fishing list entry: " + record->editorID);
        }

        Selection result;
        if (conditions_.Evaluate(list.conditions)) {
            // The level-adjustment roll is drawn even without a level global.
            random_.Integer(0, 100);
            std::vector<const ListEntry*> eligible;
            const bool ordered = (list.flags & (64 | 512)) != 0;
            for (std::size_t i = 0; i < list.entries.size(); ++i) {
                // Equal-level entries go before earlier entries.
                const auto& entry = list.entries[ordered ? i : list.entries.size() - i - 1];
                if (!conditions_.Evaluate(entry.conditions)) continue;
                eligible.push_back(&entry);
                if (list.flags & 64) break;
            }
            const ListEntry* selected{};
            if (!eligible.empty()) {
                if (list.flags & 512) {
                    std::uint32_t total{};
                    for (const auto* entry : eligible) total += static_cast<std::uint16_t>(entry->objectValue);
                    const auto roll = static_cast<std::uint32_t>(random_.Between(0.0f, 1.0f) * static_cast<float>(total));
                    std::uint32_t cumulative{};
                    for (const auto* entry : eligible) {
                        cumulative += static_cast<std::uint16_t>(entry->objectValue);
                        // The upper boundary belongs to the preceding entry's interval.
                        if (roll <= cumulative) { selected = entry; break; }
                    }
                } else {
                    selected = eligible[random_.Integer(0, static_cast<int>(eligible.size()))];
                    const auto chanceNone = std::min(100u, static_cast<unsigned>(selected->objectValue) & 255u);
                    if (chanceNone && static_cast<unsigned>(random_.Integer(0, 100)) <= chanceNone) selected = nullptr;
                }
            }
            if (selected && selected->form) {
                result = Select(selected->form, active);
                // LVIV zero still yields one item, the local-legend branches included.
                const auto quantity = std::max<std::uint16_t>(1, static_cast<std::uint16_t>(selected->quantity));
                result.quantity = static_cast<std::uint16_t>(result.quantity * quantity);
            }
        }
        active.erase(sourceID);
        return result;
    }

    const Catalog& catalog_;
    Conditions& conditions_;
    Random& random_;
};

}
