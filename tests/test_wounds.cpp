#include "harness.h"

#include <neoai/wounds.h>

using namespace neoai::wounds;

namespace {

// A suspect with 160 health, down at 80 or under, struck by the first round to hit them.
Hit On(Round round, Area area, float damage, float health = 160, float roll = 1) {
    Hit hit;
    hit.round = round;
    hit.area = area;
    hit.health = health;
    hit.full = 160;
    hit.damage = damage;
    hit.roll = roll;
    return hit;
}

float Left(const Hit& hit, const Rules& rules = {}) { return hit.health - Damage(rules, hit); }

constexpr Area kLimbs[] = {Area::Arm, Area::Leg, Area::Hand, Area::Foot};

}  // namespace

TEST(wounds, rounds_by_row_name) {
    CHECK(RoundOfRow("762x51FMJ") == Round::ArmourPiercing);
    CHECK(RoundOfRow("9x19JHP") == Round::HollowPoint);
    CHECK(RoundOfRow("45JHP_S") == Round::HollowPoint);
    CHECK(RoundOfRow("12gaBuck") == Round::Other);
    CHECK(RoundOfRow(nullptr) == Round::Other);
}

TEST(wounds, the_third_ap_round_kills_whoever_and_wherever) {
    int alive = 0;
    for (const Area area : {Area::Other, Area::Head, Area::Torso, Area::Arm, Area::Leg, Area::Hand, Area::Foot})
    for (const float damage : {1.0f, 12.0f, 48.0f, 160.0f, 1000.0f})
    for (const float health : {100000.0f, 160.0f, 80.0f, 40.0f, 8.0f, 0.5f})  // standing and down
    for (const float roll : {0.0f, 0.5f, 0.999f})
    for (const bool later : {false, true}) {
        Hit hit = On(Round::ArmourPiercing, area, damage, health, roll);
        hit.full = health > 160 ? health : 160;
        hit.rounds = 3;
        hit.later = later;
        hit.limbFirst = true;
        if (Left(hit) > 0) ++alive;
    }
    CHECK(alive == 0);
    Hit hit = On(Round::ArmourPiercing, Area::Arm, 12);
    hit.rounds = 4;
    CHECK(Left(hit) <= 0);
}

TEST(wounds, rounds_to_kill_is_a_setting) {
    Rules rules;
    CHECK(!Kills(rules, 2));
    CHECK(Kills(rules, 3));
    rules.apRoundsToKill = 5;
    CHECK(!Kills(rules, 4));
    CHECK(Kills(rules, 5));
    rules.apRoundsToKill = 0;
    CHECK(!Kills(rules, 100));
    Hit hit = On(Round::ArmourPiercing, Area::Torso, 20);
    hit.rounds = 100;
    CHECK_NEAR(Left(hit, rules), 140, 0.01);
}

TEST(wounds, a_first_or_second_ap_round_in_a_limb_may_put_them_down) {
    for (const Area area : kLimbs) {
        // First: three in ten. Second: three in four.
        CHECK_NEAR(Left(On(Round::ArmourPiercing, area, 36, 160, 0.29f)), 40, 0.01);
        CHECK_NEAR(Left(On(Round::ArmourPiercing, area, 36, 160, 0.31f)), 124, 0.01);
        Hit second = On(Round::ArmourPiercing, area, 36, 124, 0.74f);
        second.rounds = second.limbRounds = 2;
        CHECK_NEAR(Left(second), 40, 0.01);
        second.roll = 0.76f;
        CHECK_NEAR(Left(second), 88, 0.01);
        // A second round that is the first in a limb has the first's chance.
        second.roll = 0.5f;
        second.limbRounds = 1;
        CHECK_NEAR(Left(second), 88, 0.01);
    }
    // The damage already leaves them down: nothing is added.
    CHECK_NEAR(Left(On(Round::ArmourPiercing, Area::Leg, 100, 160, 0.0f)), 60, 0.01);
    CHECK_NEAR(Left(On(Round::ArmourPiercing, Area::Leg, 30, 70, 0.0f)), 40, 0.01);
    // Where the game has people down later than the usual half, they are left lower still.
    Hit late = On(Round::ArmourPiercing, Area::Leg, 36, 160, 0.0f);
    late.downShare = 0.2f;
    CHECK_NEAR(Left(late), 28.8, 0.01);
}

TEST(wounds, somebody_the_game_never_has_down_is_left_to_it_until_the_third) {
    Hit hit = On(Round::ArmourPiercing, Area::Leg, 36, 160, 0.0f);
    hit.downShare = 0;
    CHECK_NEAR(Left(hit), 124, 0.01);
    hit.rounds = 3;
    CHECK(Left(hit) <= 0);
}

TEST(wounds, a_limb_round_that_would_kill_usually_puts_down_instead) {
    for (const Area area : kLimbs) {
        CHECK_NEAR(Left(On(Round::ArmourPiercing, area, 200, 160, 0.74f)), 40, 0.01);
        CHECK(Left(On(Round::ArmourPiercing, area, 200, 160, 0.76f)) <= 0);  // never certain
        CHECK_NEAR(Left(On(Round::ArmourPiercing, area, 200, 30, 0.0f)), 30, 0.01);  // down, lower already
    }
}

TEST(wounds, ap_in_the_torso_and_head_is_the_games_until_the_third) {
    for (const float roll : {0.0f, 1.0f}) {
        CHECK_NEAR(Left(On(Round::ArmourPiercing, Area::Torso, 122, 160, roll)), 38, 0.01);
        CHECK(Left(On(Round::ArmourPiercing, Area::Torso, 160, 160, roll)) <= 0);
        CHECK(Left(On(Round::ArmourPiercing, Area::Head, 900, 160, roll)) <= 0);
        CHECK_NEAR(Left(On(Round::ArmourPiercing, Area::Other, 36, 160, roll)), 124, 0.01);
    }
}

TEST(wounds, a_round_through_two_parts_is_decided_once) {
    // Put down by the arm (36 the game's, 120 taken), then on into the chest for 80: the game
    // would have left 44 of the 160, so they stay as the arm left them.
    Hit chest = On(Round::ArmourPiercing, Area::Torso, 80, 40, 0.0f);
    chest.later = chest.limbFirst = true;
    chest.dealt = 36;
    chest.taken = 120;
    CHECK_NEAR(Left(chest), 40, 0.01);
    // The game's two parts together would have killed: they still do.
    chest.damage = 200;
    CHECK(Left(chest) <= 0);
    // Spared by the arm, the hand behind it does not kill after all.
    Hit hand = On(Round::ArmourPiercing, Area::Hand, 100, 40, 0.0f);
    hand.later = hand.limbFirst = true;
    hand.dealt = 200;
    hand.taken = 120;
    CHECK_NEAR(Left(hand), 40, 0.01);
    // Nothing was changed for the earlier parts: the game's own.
    Hit leg = On(Round::ArmourPiercing, Area::Leg, 36, 124, 0.0f);
    leg.later = leg.limbFirst = true;
    leg.dealt = leg.taken = 36;
    CHECK_NEAR(Left(leg), 88, 0.01);
}

TEST(wounds, armour_stopping_a_round) {
    CHECK(Stopped(0, 1));
    CHECK(Stopped(4.5f, 1));
    CHECK(Stopped(1.5f, 0.3f));  // a limb's share of five
    CHECK(!Stopped(12, 0.1f));   // an assault rifle round in a foot
    CHECK(!Stopped(37, 0.3f));
    CHECK(!Stopped(27, 1));      // a hollow point armour only slows
}

TEST(wounds, ap_in_a_limb_seldom_opens_an_artery) {
    Rules rules;
    for (const Area area : kLimbs) {
        CHECK(OpensArtery(rules, Round::ArmourPiercing, area, 0.19f));
        CHECK(!OpensArtery(rules, Round::ArmourPiercing, area, 0.21f));
    }
    // The neck, and any other round, as the game has it.
    CHECK(OpensArtery(rules, Round::ArmourPiercing, Area::Head, 0.99f));
    CHECK(OpensArtery(rules, Round::ArmourPiercing, Area::Torso, 0.99f));
    CHECK(OpensArtery(rules, Round::HollowPoint, Area::Leg, 0.99f));
    CHECK(OpensArtery(rules, Round::Other, Area::Arm, 0.99f));
}

TEST(wounds, hollow_points_kill_the_badly_hurt_through_the_torso) {
    CHECK_NEAR(Left(On(Round::HollowPoint, Area::Torso, 132)), 0, 0.01);   // 28 would be left
    CHECK_NEAR(Left(On(Round::HollowPoint, Area::Torso, 100)), 60, 0.01);  // down, alive
    CHECK_NEAR(Left(On(Round::HollowPoint, Area::Torso, 45, 80)), 0, 0.01);
    // Limbs, the head and a round stopped by armour are left alone.
    CHECK_NEAR(Left(On(Round::HollowPoint, Area::Leg, 132)), 28, 0.01);
    CHECK_NEAR(Left(On(Round::HollowPoint, Area::Torso, 20)), 140, 0.01);
}

TEST(wounds, a_burst_of_hollow_points_kills_as_one_of_ap_does) {
    Hit hit = On(Round::HollowPoint, Area::Leg, 36);
    hit.rounds = hit.limbRounds = 2;
    CHECK_NEAR(Left(hit), 124, 0.01);
    hit.rounds = hit.limbRounds = 3;
    CHECK_NEAR(Left(hit), 0, 0.01);
    Rules off;
    off.hpRoundsToKill = 0;
    CHECK_NEAR(Left(hit, off), 124, 0.01);
}

TEST(wounds, other_rounds_and_switched_off_rules_are_the_games) {
    CHECK(Left(On(Round::Other, Area::Leg, 320, 160, 0.0f)) <= 0);
    Rules off;
    off.apRoundsToKill = 0;
    off.apFirstLimbDown = off.apSecondLimbDown = off.apLimbSurvives = 0;
    off.hpKillShare = 0;
    CHECK(Left(On(Round::ArmourPiercing, Area::Leg, 320, 160, 0.0f), off) <= 0);
    CHECK_NEAR(Left(On(Round::ArmourPiercing, Area::Leg, 36, 160, 0.0f), off), 124, 0.01);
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
