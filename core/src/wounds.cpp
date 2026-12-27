#include "neoai/wounds.h"

#include "neoai/names.h"

#include <algorithm>

namespace neoai::wounds {

Round RoundOfRow(const char* row) {
    if (!row) return Round::Other;
    if (names::Has(row, "JHP")) return Round::HollowPoint;
    if (names::Has(row, "FMJ")) return Round::ArmourPiercing;  // the game calls these AP
    return Round::Other;
}

bool Stopped(float damage, float partMultiplier) {
    return !(damage > kStoppedDamage * std::max(partMultiplier, 0.0f));
}

float Damage(const Rules& rules, const Hit& hit) {
    if (!(hit.damage > 0) || !(hit.health > 0) || !(hit.full > 0)) return hit.damage;
    const float left = hit.health - hit.damage;
    if (hit.round == Round::ArmourPiercing) {
        if (Kills(rules, hit.rounds)) return std::max(hit.damage, hit.health);
        if (!(hit.downShare > 0)) return hit.damage;  // the game never has this one down
        // What somebody put down is left with: low enough that the game has them down.
        const float floor = hit.full * std::min(std::clamp(rules.sparedShare, 0.01f, 0.5f), hit.downShare * 0.9f);
        const bool saved = hit.roll < rules.apLimbSurvives;
        const float down = std::max(0.0f, hit.health - floor);  // taken to leave them there
        if (hit.later) {
            // The rest of a round: what was taken over the game's own for its earlier parts
            // counts towards this one, and a round that was to leave them alive still does.
            if (hit.limbFirst && IsLimb(hit.area) && left <= 0 && saved) return down;
            return std::max(0.0f, hit.damage - std::max(0.0f, hit.taken - hit.dealt));
        }
        if (!IsLimb(hit.area)) return hit.damage;
        if (left <= 0) return saved ? down : hit.damage;
        const float chance = hit.limbRounds >= 2 ? rules.apSecondLimbDown : rules.apFirstLimbDown;
        const bool up = left > hit.full * hit.downShare;
        return up && hit.roll < chance ? std::max(hit.damage, down) : hit.damage;
    }
    if (hit.round == Round::HollowPoint) {
        const bool burst = rules.hpRoundsToKill > 0 && hit.rounds >= rules.hpRoundsToKill;
        const bool torso = hit.area == Area::Torso && rules.hpKillShare > 0 && left <= hit.full * rules.hpKillShare;
        if (burst || torso) return std::max(hit.damage, hit.health);
    }
    return hit.damage;
}

bool OpensArtery(const Rules& rules, Round round, Area area, float roll) {
    return round != Round::ArmourPiercing || !IsLimb(area) || roll < rules.apArteryShare;
}

float BattleRifleDamage(const Limbs& limbs, Area area, float games, float damage) {
    const float wanted = area == Area::Arm    ? limbs.arm
                         : area == Area::Leg  ? limbs.leg
                         : area == Area::Hand ? limbs.hand
                         : area == Area::Foot ? limbs.foot
                                              : -1.0f;
    if (wanted < 0 || !(games > 0)) return damage;
    return damage * (wanted / games);
}

bool CountsAsArrest(bool incapacitated, bool restrained, bool restrainedLying, bool needsRestraint) {
    return incapacitated && (restrained ? restrainedLying : !needsRestraint);
}

}  // namespace neoai::wounds
