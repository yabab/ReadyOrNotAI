#include <cmath>
#include <limits>

#include "harness.h"

using namespace neoai;

namespace {

MeleeAttacker Holding(SwingKind kind) {
    MeleeAttacker a;
    a.kind = kind;
    a.skill = Skill::Trained;
    return a;
}

MeleeTarget At(float distance, float bearing = 0) {
    MeleeTarget t;
    t.distance = distance;
    t.bearing = bearing;
    return t;
}

float Odds(SwingKind kind, const MeleeTarget& target) { return TrueMeleeHitChance(Holding(kind), target); }

// An attacker that cannot turn.
MeleeAttacker Stiff(SwingKind kind) {
    MeleeAttacker a = Holding(kind);
    a.turnRate = 0;
    return a;
}

}  // namespace

TEST(melee, a_still_target_close_in_front_is_struck) {
    for (SwingKind kind : {SwingKind::Bare, SwingKind::Rifle, SwingKind::Pistol, SwingKind::Knife}) {
        // Less sure bare-handed: one of its two animations steps aside. (In the game it
        // still lands this close; the model takes the step a little too far.)
        CHECK_OP(Odds(kind, At(100)), >, kind == SwingKind::Bare ? 0.8f : 0.98f);
    }
}

TEST(melee, nobody_reaches_across_a_room) {
    for (SwingKind kind : {SwingKind::Bare, SwingKind::Rifle, SwingKind::Pistol, SwingKind::Knife}) {
        CHECK_OP(Odds(kind, At(300)), <, 0.02f);
    }
}

TEST(melee, the_lunge_carries_further_than_a_knife_reaches) {
    CHECK_OP(Odds(SwingKind::Knife, At(190)), <, 0.02f);
    CHECK_OP(Odds(SwingKind::Rifle, At(190)), >, 0.98f);
    // Only the longer of the rifle's two animations gets there.
    const auto& t = GetTuning().melee;
    const float between = t.reachCm + t.front + 0.5f * (t.rifleLungeCm[0] + t.rifleLungeCm[1]);
    CHECK_NEAR(Odds(SwingKind::Rifle, At(between)), 0.5f, 0.15f);
}

TEST(melee, odds_fall_with_distance) {
    for (SwingKind kind : {SwingKind::Rifle, SwingKind::Knife}) {
        float previous = 1.0f;
        for (float d = 80; d <= 300; d += 10) {
            const float p = Odds(kind, At(d));
            CHECK_OP(p, <=, previous + 0.001f);
            previous = p;
        }
    }
}

TEST(melee, a_target_on_the_move_gets_away_or_walks_into_it) {
    MeleeTarget leaving = At(130), coming = At(200);
    leaving.speedAway = 250;
    coming.speedAway = -250;
    CHECK_OP(Odds(SwingKind::Knife, leaving), <, 0.1f);
    CHECK_OP(Odds(SwingKind::Knife, coming), >, Odds(SwingKind::Knife, At(200)) + 0.5f);
}

TEST(melee, the_attacker_turns_after_its_target) {
    CHECK_OP(TrueMeleeHitChance(Stiff(SwingKind::Knife), At(110, 40)), <, 0.05f);
    CHECK_OP(Odds(SwingKind::Knife, At(110, 40)), >, 0.8f);
}

TEST(melee, a_body_that_turns_faster_gets_further_round) {
    const MeleeTarget side = At(120, 75);  // at the edge of what a swing comes round to in time
    MeleeAttacker slow = Holding(SwingKind::Knife), quick = slow;
    slow.turnRate = 3;
    quick.turnRate = 9;
    CHECK_OP(TrueMeleeHitChance(quick, side), >, TrueMeleeHitChance(slow, side) + 0.2f);
}

TEST(melee, off_to_one_side_the_reach_is_shorter) {
    const MeleeAttacker stiff = Stiff(SwingKind::Knife);  // the bearing stays a sideways offset
    const float ahead = TrueMeleeHitChance(stiff, At(170));
    CHECK_OP(ahead, >, 0.6f);
    CHECK_OP(TrueMeleeHitChance(stiff, At(170, 8.5f)), <, ahead - 0.4f);
    CHECK_OP(TrueMeleeHitChance(stiff, At(120, 12.0f)), >, 0.8f);  // the same offset, well in reach
}

TEST(melee, a_bare_hand_step_to_the_side_is_not_turned_after) {
    // One of the two empty-handed animations carries the attacker to the left.
    const SwingPoint aside = PredictSwing(Holding(SwingKind::Bare), At(150), 0);
    CHECK_OP(aside.side, >, 18.0f);
    // A target that is off to one side is turned to all the same.
    CHECK_OP(std::fabs(PredictSwing(Holding(SwingKind::Bare), At(150, 40), 1).side), <, 15.0f);
}

TEST(melee, a_runner_across_is_followed_only_so_far) {
    MeleeTarget across = At(120);
    across.speedAcross = 600;
    CHECK_OP(Odds(SwingKind::Knife, across), <, Odds(SwingKind::Knife, At(120)) - 0.3f);
}

TEST(melee, a_charging_knife_carries_its_own_pace) {
    MeleeAttacker charging = Holding(SwingKind::Knife);
    charging.speedAhead = 300;
    CHECK_OP(TrueMeleeHitChance(charging, At(210)), >, Odds(SwingKind::Knife, At(210)) + 0.5f);
}

TEST(melee, no_swing_at_what_is_behind_or_covered) {
    CHECK_OP(Odds(SwingKind::Rifle, At(100, 120)), ==, 0.0f);
    CHECK_OP(Odds(SwingKind::Rifle, At(100, -95)), ==, 0.0f);
    MeleeTarget covered = At(100);
    covered.blocked = true;
    CHECK_OP(Odds(SwingKind::Rifle, covered), ==, 0.0f);
}

TEST(melee, condition_clouds_the_judgement_not_the_blade) {
    MeleeAttacker well = Holding(SwingKind::Knife), hurt = well;
    hurt.health = 0.2f;
    hurt.stress = 0.5f;
    hurt.impairment = 0.3f;
    MeleeTarget edge = At(150);
    edge.speedAway = 20;
    CHECK_OP(TrueMeleeHitChance(well, edge), ==, TrueMeleeHitChance(hurt, edge));
    float wellError = 0, hurtError = 0;
    for (int i = 0; i < 2000; ++i) {
        wellError += std::fabs(PerceivedMeleeHitChance(0.5f, well, MixSeed(i, 7)) - 0.5f);
        hurtError += std::fabs(PerceivedMeleeHitChance(0.5f, hurt, MixSeed(i, 7)) - 0.5f);
    }
    CHECK_OP(hurtError, >, wellError * 1.2f);
}

TEST(melee, experts_wait_longer_and_panic_swings_sooner) {
    MeleeAttacker green = Holding(SwingKind::Knife), old = green;
    green.skill = Skill::Untrained;
    old.skill = Skill::Elite;
    CHECK_OP(MinMeleeChance(green), <, MinMeleeChance(old));
    MeleeAttacker rattled = green;
    rattled.stress = 1;
    CHECK_OP(MinMeleeChance(rattled), <, MinMeleeChance(green));
}

TEST(melee, garbage_stays_a_probability) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    MeleeAttacker a = Holding(SwingKind::Knife);
    a.speedAhead = nan;
    MeleeTarget t = At(nan, 0);
    t.speedAway = nan;
    const float p = TrueMeleeHitChance(a, t);
    CHECK(p >= 0 && p <= 1);
}
