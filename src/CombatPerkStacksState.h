#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace b21tfa::combatperks {

struct EquippedCards {
    bool available{};
    std::uint8_t bulletStormRank{};
    bool bringingTheBigGuns{};
    bool bearArms{};
    bool lockAndLoad{};
    bool gunslingerExpert{};
    bool gunslingerMaster{};
    bool guerrillaExpert{};
    bool guerrillaMaster{};
};

struct EquippedItemEffects {
    bool available{};
    bool actionHero{};
    bool valkyrie{};
    bool finalWord{};
    bool foundationsVengeance{};
    bool furious{};
    bool eldersMark{};
    bool ticketToRevenge{};
    bool whackerSmacker{};
    bool splinter{};
    bool pounders{};
    bool convertedFuriousDamage{};
    bool convertedSplinterDamage{};
    bool convertedPoundersDamage{};
};

struct WeaponContext {
    std::uint64_t identity{};
    bool heavy{};
    bool pistol{};
    bool ranged{};
    bool automatic{};
    bool coreAmmo{};
};

struct Configuration {
    bool catalogAvailable{};
    EquippedCards cards;
    EquippedItemEffects item;
    WeaponContext weapon;
    float healthRatio{1.0F};
};

struct AttackContext {
    bool ranged{};
    bool weakSpot{};
    bool closeTarget{};
    bool vatsCritical{};
    bool powerAttack{};
    bool bash{};
};

struct AttackReceipt {
    std::uint64_t token{};
    std::uint8_t bulletStormStacks{};
    std::uint8_t onslaughtStacks{};
    bool valid{};
};

struct Modifiers {
    float damagePercent{};
};

class StackState {
public:
    void Configure(const Configuration& next)
    {
        const auto priorWeapon = config_.weapon.identity;
        config_ = next;
        config_.cards.bulletStormRank = std::min<std::uint8_t>(config_.cards.bulletStormRank, 3);
        config_.healthRatio = std::clamp(config_.healthRatio, 0.0F, 1.0F);
        if (priorWeapon && priorWeapon != config_.weapon.identity) WeaponChanged();
        if (!BulletStormActive()) {
            bulletStormStacks_ = 0;
            ammoProgress_ = 0;
        } else {
            bulletStormStacks_ = std::min(bulletStormStacks_, BulletStormMaximum());
        }
        if (!OnslaughtActive()) {
            onslaughtStacks_ = 0;
            onslaughtClock_ = 0;
        } else {
            onslaughtStacks_ = std::min(onslaughtStacks_, OnslaughtMaximum());
        }
    }

    void Reset()
    {
        bulletStormStacks_ = onslaughtStacks_ = 0;
        ammoProgress_ = 0;
        onslaughtClock_ = 0;
        lastShotToken_ = lastHitToken_ = lastAttackToken_ = 0;
    }

    void WeaponChanged()
    {
        Reset();
    }

    void Reloaded()
    {
        if (!BulletStormActive()) return;
        bulletStormStacks_ = config_.cards.lockAndLoad ? bulletStormStacks_ / 2 : 0;
    }

    bool SpendAmmo(std::uint64_t attackToken, std::uint32_t ammoConsumed, std::uint32_t projectileCount)
    {
        if (!BulletStormActive() || !attackToken || attackToken == lastShotToken_) return false;
        lastShotToken_ = attackToken;
        const auto credited = std::max(ammoConsumed, projectileCount);
        if (!credited) return false;
        const auto total = std::uint64_t(ammoProgress_) + credited;
        const auto gained = total / 30;
        ammoProgress_ = static_cast<std::uint32_t>(total % 30);
        if (gained) bulletStormStacks_ = static_cast<std::uint8_t>(std::min<std::uint64_t>(
            BulletStormMaximum(), std::uint64_t(bulletStormStacks_) + gained));
        return true;
    }

    void KilledTarget()
    {
        if (BulletStormActive() && config_.item.finalWord)
            bulletStormStacks_ = std::min<std::uint8_t>(BulletStormMaximum(), bulletStormStacks_ + 1);
    }

    AttackReceipt BeginAttack(std::uint64_t token)
    {
        if (!token || token == lastAttackToken_) return {};
        lastAttackToken_ = token;
        AttackReceipt receipt{token, bulletStormStacks_, onslaughtStacks_, true};
        if (ReverseOnslaught()) {
            onslaughtStacks_ = 0;
            onslaughtClock_ = 0;
        }
        return receipt;
    }

    bool DirectHit(std::uint64_t attackToken)
    {
        if (!OnslaughtActive() || ReverseOnslaught() || !attackToken || attackToken == lastHitToken_) return false;
        lastHitToken_ = attackToken;
        onslaughtStacks_ = std::min<std::uint8_t>(OnslaughtMaximum(), onslaughtStacks_ + 1);
        onslaughtClock_ = 0;
        return true;
    }

    void Advance(float gameplaySeconds)
    {
        if (!OnslaughtActive() || !std::isfinite(gameplaySeconds) || gameplaySeconds <= 0) return;
        onslaughtClock_ += gameplaySeconds;
        const auto whole = static_cast<std::uint32_t>(onslaughtClock_);
        if (!whole) return;
        onslaughtClock_ -= whole;
        if (ReverseOnslaught()) {
            onslaughtStacks_ = static_cast<std::uint8_t>(std::min<std::uint32_t>(
                OnslaughtMaximum(), std::uint32_t(onslaughtStacks_) + whole));
        } else {
            onslaughtStacks_ = static_cast<std::uint8_t>(whole >= onslaughtStacks_ ? 0 : onslaughtStacks_ - whole);
        }
    }

    [[nodiscard]] bool BulletStormActive() const
    {
        return config_.catalogAvailable && config_.cards.available && config_.cards.bulletStormRank && config_.weapon.heavy;
    }

    [[nodiscard]] bool OnslaughtActive() const
    {
        return config_.catalogAvailable && OnslaughtMaximum() != 0;
    }

    [[nodiscard]] bool ReverseOnslaught() const
    {
        return config_.cards.available && config_.cards.gunslingerMaster && config_.weapon.ranged;
    }

    [[nodiscard]] std::uint8_t BulletStormMaximum() const
    {
        if (!BulletStormActive()) return 0;
        return static_cast<std::uint8_t>(10 + (config_.cards.bringingTheBigGuns ? 10 : 0) +
            (config_.item.available && config_.item.foundationsVengeance && config_.healthRatio < 0.25F ? 5 : 0));
    }

    [[nodiscard]] std::uint8_t OnslaughtMaximum() const
    {
        if (!config_.catalogAvailable) return 0;
        unsigned maximum{};
        if (config_.cards.available && config_.weapon.ranged) {
            maximum += config_.cards.gunslingerExpert ? 3 : 0;
            maximum += config_.cards.guerrillaExpert ? 3 : 0;
            maximum += config_.cards.guerrillaMaster ? 5 : 0;
            maximum += config_.cards.gunslingerMaster ? 10 : 0;
        }
        if (config_.item.available) {
            maximum += config_.item.furious ? 9 : 0;
            maximum += config_.item.splinter ? 10 : 0;
        }
        return static_cast<std::uint8_t>(std::min(maximum, 255U));
    }

    [[nodiscard]] Modifiers Effects(const AttackReceipt& receipt, const AttackContext& attack) const
    {
        Modifiers out;
        if (!receipt.valid) return out;
        const float bullet = receipt.bulletStormStacks;
        if (BulletStormActive()) {
            constexpr float damage[] = {0, 3, 6, 9};
            out.damagePercent += damage[config_.cards.bulletStormRank] * bullet;
            if (config_.cards.bearArms && attack.bash) out.damagePercent += 5 * bullet;
        }
        const float onslaught = receipt.onslaughtStacks;
        if (!OnslaughtActive() || onslaught <= 0) return out;
        if (config_.cards.available && attack.ranged) {
            if (config_.cards.gunslingerExpert && attack.weakSpot) out.damagePercent += onslaught;
            if (config_.cards.guerrillaMaster && attack.closeTarget) out.damagePercent += 5 * onslaught;
        }
        if (config_.item.available) {
            if (config_.item.furious && !config_.item.convertedFuriousDamage) out.damagePercent += onslaught;
            if (config_.item.splinter && !config_.item.convertedSplinterDamage) out.damagePercent += onslaught;
        }
        return out;
    }

    [[nodiscard]] std::uint8_t BulletStormStacks() const { return bulletStormStacks_; }
    [[nodiscard]] std::uint32_t AmmoProgress() const { return ammoProgress_; }
    [[nodiscard]] std::uint8_t OnslaughtStacks() const { return onslaughtStacks_; }

private:
    Configuration config_;
    std::uint8_t bulletStormStacks_{};
    std::uint8_t onslaughtStacks_{};
    std::uint32_t ammoProgress_{};
    float onslaughtClock_{};
    std::uint64_t lastShotToken_{};
    std::uint64_t lastHitToken_{};
    std::uint64_t lastAttackToken_{};
};

}
