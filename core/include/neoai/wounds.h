// What a round does to whoever it hits: whether an armour-piercing round through flesh puts
// someone down or kills them, whether a hollow point does, and how much of a battle rifle's
// round a limb takes (docs/design.md, "Wounds"). Engine-free.
#pragma once

namespace neoai::wounds {

enum class Round { Other, ArmourPiercing, HollowPoint };
enum class Area { Other, Head, Torso, Arm, Leg, Hand, Foot };

constexpr bool IsLimb(Area area) {
    return area == Area::Arm || area == Area::Leg || area == Area::Hand || area == Area::Foot;
}

// The round, by the name of its row in the game's ammo table: "762x51FMJ", "45JHP_S".
Round RoundOfRow(const char* row);

struct Rules {
    bool apLimbSpares = true;       // an AP round in a limb never kills
    int apLimbHitsToDown = 2;       // that many AP rounds in the limbs put somebody down;
                                    // 0: only as the damage adds up
    bool apTorsoSpares = true;      // an AP round in the torso does not kill somebody still up
    float apFollowThrough = 1.0f;   // seconds after going down in which torso AP cannot kill
    bool apArteries = false;        // an AP round may open an artery, as the game has it
    float hpKillShare = 0.25f;      // a hollow point in the torso leaving no more than this
                                    // share of full health kills; 0: as the game has it
    float sparedShare = 0.25f;      // share of full health somebody spared is left with
};

struct Hit {
    Round round = Round::Other;
    Area area = Area::Other;
    float health = 0;       // before the hit
    float full = 0;         // at most
    float damage = 0;       // what the game would take off
    bool down = false;      // incapacitated already
    float downFor = 1e9f;   // seconds since they went down
    int limbHits = 0;       // AP rounds their limbs have taken, this one counted
};

// How much of `hit.damage` to take off: less when the round spares, all of what is left when
// a hollow point is to kill, and otherwise what the game would.
float Damage(const Rules& rules, const Hit& hit);

// The game also gives each arm and leg a few "tickets", one of which every round in it uses
// up, and kills whoever runs out, whatever their health. How many of `amount` to take from a
// limb that has `tickets`: an armour-piercing round that spares never takes the last.
int TicketsTaken(const Rules& rules, Round round, int tickets, int amount);

// The game also lets a round open an artery (by chance, on the ammunition), which kills some
// seconds later whatever the health. Whether this round may.
bool OpensArtery(const Rules& rules, Round round);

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
