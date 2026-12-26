#include "harness.h"

#include <neoai/wounds.h>

using namespace neoai::wounds;

namespace {

// A suspect as the game has them: 160 health, down at 80 or under.
Hit On(Round round, Area area, float damage, float health = 160, bool down = false, float downFor = 1e9f) {
    Hit hit;
    hit.round = round;
    hit.area = area;
    hit.health = health;
    hit.full = 160;
    hit.damage = damage;
    hit.down = down;
    hit.downFor = downFor;
    return hit;
}

float Left(const Hit& hit, const Rules& rules = {}) { return hit.health - Damage(rules, hit); }

}  // namespace

TEST(wounds, rounds_by_row_name) {
    CHECK(RoundOfRow("762x51FMJ") == Round::ArmourPiercing);
    CHECK(RoundOfRow("9x19JHP") == Round::HollowPoint);
    CHECK(RoundOfRow("45JHP_S") == Round::HollowPoint);
    CHECK(RoundOfRow("12gaBuck") == Round::Other);
    CHECK(RoundOfRow(nullptr) == Round::Other);
}

TEST(wounds, ap_in_a_limb_never_kills) {
    for (const Area area : {Area::Arm, Area::Leg, Area::Hand, Area::Foot}) {
        CHECK_NEAR(Left(On(Round::ArmourPiercing, area, 500)), 40, 0.01);
        CHECK_NEAR(Left(On(Round::ArmourPiercing, area, 500, 60, true)), 40, 0.01);
        // Nearly gone: the round takes nothing more.
        CHECK_NEAR(Left(On(Round::ArmourPiercing, area, 500, 10, true)), 10, 0.01);
    }
    // A hit that does not get near is the game's own.
    CHECK_NEAR(Left(On(Round::ArmourPiercing, Area::Leg, 48)), 112, 0.01);
    CHECK_NEAR(Left(On(Round::ArmourPiercing, Area::Leg, 100)), 60, 0.01);
}

TEST(wounds, ap_rounds_in_the_limbs_add_up_to_down) {
    Hit hit = On(Round::ArmourPiercing, Area::Leg, 36);
    hit.limbHits = 1;
    CHECK_NEAR(Left(hit), 124, 0.01);  // one: the game's own
    hit = On(Round::ArmourPiercing, Area::Arm, 36, 124);
    hit.limbHits = 2;
    CHECK_NEAR(Left(hit), 40, 0.01);  // two: down
    Rules damageAlone;
    damageAlone.apLimbHitsToDown = 0;
    CHECK_NEAR(Left(hit, damageAlone), 88, 0.01);
    // Somebody already down, the torso and other rounds are not counted this way.
    hit.down = true;
    CHECK_NEAR(Left(hit), 88, 0.01);
    hit = On(Round::HollowPoint, Area::Leg, 36, 124);
    hit.limbHits = 2;
    CHECK_NEAR(Left(hit), 88, 0.01);
}

TEST(wounds, ap_never_takes_a_limbs_last_ticket) {
    const Rules rules;
    CHECK_OP(TicketsTaken(rules, Round::ArmourPiercing, 4, 1), ==, 1);
    CHECK_OP(TicketsTaken(rules, Round::ArmourPiercing, 2, 1), ==, 1);
    CHECK_OP(TicketsTaken(rules, Round::ArmourPiercing, 1, 1), ==, 0);
    CHECK_OP(TicketsTaken(rules, Round::ArmourPiercing, 0, 1), ==, 0);
    CHECK_OP(TicketsTaken(rules, Round::HollowPoint, 1, 1), ==, 1);
    CHECK_OP(TicketsTaken(rules, Round::Other, 1, 1), ==, 1);
    Rules off;
    off.apLimbSpares = false;
    CHECK_OP(TicketsTaken(off, Round::ArmourPiercing, 1, 1), ==, 1);
}

TEST(wounds, ap_in_the_torso_downs_before_it_kills) {
    CHECK_NEAR(Left(On(Round::ArmourPiercing, Area::Torso, 160)), 40, 0.01);
    // Still up and hurt: the same.
    CHECK_NEAR(Left(On(Round::ArmourPiercing, Area::Torso, 122, 90)), 40, 0.01);
    // The rest of the burst that downed them does not kill; a later round does.
    CHECK_NEAR(Left(On(Round::ArmourPiercing, Area::Torso, 122, 40, true, 0.2f)), 40, 0.01);
    CHECK(Left(On(Round::ArmourPiercing, Area::Torso, 122, 40, true, 3.0f)) <= 0);
}

TEST(wounds, ap_in_the_head_is_the_games) {
    CHECK(Left(On(Round::ArmourPiercing, Area::Head, 900)) <= 0);
}

TEST(wounds, ap_opens_no_artery) {
    Rules rules;
    CHECK(!OpensArtery(rules, Round::ArmourPiercing));
    CHECK(OpensArtery(rules, Round::HollowPoint));
    CHECK(OpensArtery(rules, Round::Other));
    rules.apArteries = true;
    CHECK(OpensArtery(rules, Round::ArmourPiercing));
}

TEST(wounds, hollow_points_kill_the_badly_hurt_through_the_torso) {
    CHECK_NEAR(Left(On(Round::HollowPoint, Area::Torso, 132)), 0, 0.01);   // 28 would be left
    CHECK_NEAR(Left(On(Round::HollowPoint, Area::Torso, 100)), 60, 0.01);  // down, alive
    CHECK_NEAR(Left(On(Round::HollowPoint, Area::Torso, 45, 80, true)), 0, 0.01);
    // Limbs, the head and a round stopped by armour are left alone.
    CHECK_NEAR(Left(On(Round::HollowPoint, Area::Leg, 132)), 28, 0.01);
    CHECK_NEAR(Left(On(Round::HollowPoint, Area::Torso, 20)), 140, 0.01);
}

TEST(wounds, other_rounds_and_switched_off_rules_are_the_games) {
    CHECK(Left(On(Round::Other, Area::Leg, 320)) <= 0);
    Rules off;
    off.apLimbSpares = off.apTorsoSpares = false;
    off.hpKillShare = 0;
    CHECK(Left(On(Round::ArmourPiercing, Area::Leg, 320), off) <= 0);
    CHECK(Left(On(Round::ArmourPiercing, Area::Torso, 320), off) <= 0);
    CHECK_NEAR(Left(On(Round::HollowPoint, Area::Torso, 132), off), 28, 0.01);
}

TEST(wounds, battle_rifle_limbs) {
    const Limbs limbs;
    CHECK_NEAR(BattleRifleDamage(limbs, Area::Leg, 0.3f, 48), 160, 0.01);
    CHECK_NEAR(BattleRifleDamage(limbs, Area::Arm, 0.7f, 126), 180, 0.01);
    CHECK_NEAR(BattleRifleDamage(limbs, Area::Hand, 0.1f, 16), 32, 0.01);
    CHECK_NEAR(BattleRifleDamage(limbs, Area::Torso, 1.0f, 160), 160, 0.01);
    CHECK_NEAR(BattleRifleDamage(limbs, Area::Head, 6.0f, 960), 960, 0.01);
    CHECK_NEAR(BattleRifleDamage(limbs, Area::Leg, 0.0f, 48), 48, 0.01);
}

TEST(wounds, what_counts_as_an_arrest) {
    CHECK(CountsAsArrest(true, true, true, true));
    CHECK(!CountsAsArrest(true, false, false, true));
    CHECK(CountsAsArrest(true, false, false, false));
    // Tied up before they were hurt: the game's business, with or without restraint asked for.
    CHECK(!CountsAsArrest(true, true, false, true));
    CHECK(!CountsAsArrest(true, true, false, false));
    CHECK(!CountsAsArrest(false, true, true, false));
}
