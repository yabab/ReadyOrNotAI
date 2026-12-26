#include "neoai/wounds.h"

#include <algorithm>
#include <cstring>

namespace neoai::wounds {

Round RoundOfRow(const char* row) {
    if (!row) return Round::Other;
    if (std::strstr(row, "JHP")) return Round::HollowPoint;
    if (std::strstr(row, "FMJ")) return Round::ArmourPiercing;  // the game calls these AP
    return Round::Other;
}

float Damage(const Rules& rules, const Hit& hit) {
    if (!(hit.damage > 0) || !(hit.health > 0) || !(hit.full > 0)) return hit.damage;
    const float left = hit.health - hit.damage;
    if (hit.round == Round::ArmourPiercing) {
        const bool spares = IsLimb(hit.area) ? rules.apLimbSpares
                            : hit.area == Area::Torso
                                ? rules.apTorsoSpares && (!hit.down || hit.downFor < rules.apFollowThrough)
                                : false;
        if (!spares) return hit.damage;
        // Somebody already under the floor keeps what they have.
        const float floor = std::min(hit.health, hit.full * std::clamp(rules.sparedShare, 0.01f, 0.5f));
        const bool enough = IsLimb(hit.area) && !hit.down && rules.apLimbHitsToDown > 0 &&
                            hit.limbHits >= rules.apLimbHitsToDown;
        return enough || left < floor ? hit.health - floor : hit.damage;
    }
    if (hit.round == Round::HollowPoint && hit.area == Area::Torso && rules.hpKillShare > 0 &&
        left <= hit.full * rules.hpKillShare) {
        return std::max(hit.damage, hit.health);
    }
    return hit.damage;
}

int TicketsTaken(const Rules& rules, Round round, int tickets, int amount) {
    if (round != Round::ArmourPiercing || !rules.apLimbSpares || amount <= 0) return amount;
    return std::min(amount, std::max(tickets - 1, 0));
}

bool OpensArtery(const Rules& rules, Round round) {
    return round != Round::ArmourPiercing || rules.apArteries;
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
