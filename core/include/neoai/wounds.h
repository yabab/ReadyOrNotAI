// What a round does to whoever it hits: when armour-piercing rounds kill and when one or two
// of them in a limb put somebody down instead, whether a hollow point kills, and how much of a
// battle rifle's round a limb takes (docs/design.md, "Wounds"). Engine-free.
#pragma once

namespace neoai::wounds {

enum class Round { Other, ArmourPiercing, HollowPoint };
enum class Area { Other, Head, Torso, Arm, Leg, Hand, Foot };

constexpr bool IsLimb(Area area) {
    return area == Area::Arm || area == Area::Leg || area == Area::Hand || area == Area::Foot;
}

// The round, by the name of its row in the game's ammo table: "762x51FMJ", "45JHP_S".
Round RoundOfRow(const char* row);

// Chances are from 0 to 1. Torso, head and neck are the game's own for an armour-piercing
// round, until the one that kills.
struct Rules {
    int apRoundsToKill = 3;         // this armour-piercing round to hit somebody kills them at
                                    // once, wherever it strikes; 0: none does
    // The rounds before it, when they strike a limb:
    float apFirstLimbDown = 0.3f;   // chance the first of those puts somebody down
    float apSecondLimbDown = 0.75f; // and the second
    float apLimbSurvives = 0.75f;   // chance one that would have killed leaves them down instead
    float apArteryShare = 0.2f;     // how much is left of the ammunition's chance of an artery
    float hpKillShare = 0.25f;      // a hollow point in the torso leaving no more than this
                                    // share of full health kills; 0: as the game has it
    int hpRoundsToKill = 3;         // this hollow point to get through to flesh kills too, so it is
                                    // never harder to kill with than armour-piercing; 0: none does
    float sparedShare = 0.25f;      // share of full health somebody put down is left with
};

// Whether the armour-piercing round that makes it `rounds` to have hit somebody kills them.
constexpr bool Kills(const Rules& rules, int rounds) {
    return rules.apRoundsToKill > 0 && rounds >= rules.apRoundsToKill;
}

// Whether armour has stopped a round: what is left of one it stops is a few points at most,
// before the game's multiplier for the part of the body, which is what `damage` has on it.
// A stopped round is the game's own and is not counted.
constexpr float kStoppedDamage = 5.0f;
bool Stopped(float damage, float partMultiplier);

// One part of somebody struck by one round: a round can pass through several.
struct Hit {
    Round round = Round::Other;
    Area area = Area::Other;
    float health = 0;       // before the hit
    float full = 0;         // at most
    float damage = 0;       // what the game would take off
    float downShare = 0.5f; // share of full health at or under which the game has them down;
                            // 0: never
    // For an armour-piercing round, with this one counted:
    int rounds = 1;         // that have hit them
    int limbRounds = 1;     // of those, that struck a limb first
    float roll = 1;         // from 0 up to 1, drawn once for the round
    // A later part struck by a round already dealt with:
    bool later = false;
    bool limbFirst = false;     // the first part it struck was a limb
    float dealt = 0, taken = 0; // what the game gave for its earlier parts, and what they took
};

// How much of `hit.damage` to take off: all of what is left when the round is to kill, other
// than the game has it when a limb is to put somebody down, and otherwise what the game would.
float Damage(const Rules& rules, const Hit& hit);

// The game also lets a round open an artery (by chance, on the ammunition), which kills some
// seconds later whatever the health. Whether this round may; `roll` as above.
bool OpensArtery(const Rules& rules, Round round, Area area, float roll);

// The share of a battle rifle's round each limb takes; the torso takes all of it.
struct Limbs {
    float arm = 1.0f, leg = 1.0f, hand = 0.2f, foot = 0.2f;
};

// `damage`, which the game worked out with its multiplier `games` for this area, as it is
// with NeoAI's in its place. Unchanged outside the limbs.
float BattleRifleDamage(const Limbs& limbs, Area area, float games, float damage);

// Whether NeoAI is to count somebody incapacitated as arrested: they were restrained where
// they lay (the game gives nothing for that), or restraint is not asked for. Somebody
// restrained while still up is left to the game, which has given their arrest already, or has
// none to give (those the mission starts with tied up).
bool CountsAsArrest(bool incapacitated, bool restrained, bool restrainedLying, bool needsRestraint);

}  // namespace neoai::wounds
