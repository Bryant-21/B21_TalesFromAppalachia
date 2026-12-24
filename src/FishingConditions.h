#pragma once

#include "FishingCatalog.h"
#include <functional>
#include <unordered_set>

namespace b21tfa::fishing {

class Conditions {
public:
    using EngineValue = std::function<std::optional<float>(const Condition&)>;
    using GlobalValue = std::function<std::optional<float>(std::uint32_t)>;

    Conditions(const Catalog& catalog, Random& random, std::uint32_t bait,
               EngineValue engineValue, GlobalValue globalValue) :
        catalog_(catalog), random_(random), bait_(bait),
        engineValue_(std::move(engineValue)), globalValue_(std::move(globalValue)) {}

    bool Evaluate(std::span<const Condition> conditions)
    {
        bool group{};
        for (const auto& condition : conditions) {
            if (!group) group = Test(condition);
            if ((condition.flags & 1) == 0) {
                if (!group) return false;
                group = false;
            }
        }
        return conditions.empty() || (conditions.back().flags & 1) == 0 || group;
    }

private:
    bool Test(const Condition& condition)
    {
        if (condition.runOn != 0 || (condition.flags & 0x1A))
            throw std::runtime_error("Unsupported fishing condition context");
        const auto left = Value(condition);
        const auto right = (condition.flags & 4) ? Global(condition.comparison) : std::bit_cast<float>(condition.comparison);
        if (!std::isfinite(left) || !std::isfinite(right)) throw std::runtime_error("Nonfinite fishing condition operand");
        switch (condition.flags >> 5) {
        case 0: return left == right;
        case 1: return left != right;
        case 2: return left > right;
        case 3: return left >= right;
        case 4: return left < right;
        case 5: return left <= right;
        default: throw std::runtime_error("Unsupported fishing comparison operator");
        }
    }

    float Value(const Condition& condition)
    {
        switch (condition.function) {
        case 74: return Global(condition.parameter1);
        case 77: return static_cast<float>(random_.Integer(0, 100));
        case 875: {
            const auto* record = catalog_.Find(condition.parameter1);
            if (!record || record->signature != "CNDF") throw std::runtime_error("Missing fishing condition form");
            if (!active_.insert(record->sourceID).second) throw std::runtime_error("Cyclic fishing condition form");
            std::vector<Condition> conditions;
            for (const auto& field : record->fields) if (field.signature == "CTDA") conditions.push_back(ReadCondition(field));
            const auto result = Evaluate(conditions);
            active_.erase(record->sourceID);
            return result ? 1.0f : 0.0f;
        }
        case 8005: {
            if (condition.parameter1 == bait_) return 1.0f;
            const auto* list = catalog_.Find(condition.parameter1);
            if (list && list->signature == "FLST") {
                for (const auto& field : list->fields)
                    if (field.signature == "LNAM" && field.Unsigned() == bait_) return 1.0f;
            }
            return 0.0f;
        }
        default:
            if (const auto value = engineValue_(condition)) return *value;
            throw std::runtime_error("Unsupported fishing condition function: " + std::to_string(condition.function));
        }
    }

    float Global(std::uint32_t id) const
    {
        if (const auto value = globalValue_(id)) return *value;
        throw std::runtime_error("Missing fishing condition global: " + catalog_.SourceKey(id));
    }

    const Catalog& catalog_;
    Random& random_;
    std::uint32_t bait_;
    EngineValue engineValue_;
    GlobalValue globalValue_;
    std::unordered_set<std::uint32_t> active_;
};

}
