#include "harness.h"
#include "neoai/tactics.h"
#include "neoai/tuning.h"

using namespace neoai;

namespace {

// Material densities and ammunition numbers as the game has them (docs/stock-ai/tactics.md).
Solid Of(float cm, float density, int armour = 0, bool penetrable = true) {
    Solid solid;
    solid.thicknessCm = cm;
    solid.densityIn = solid.densityOut = density;
    solid.armourLevel = armour;
    solid.penetrable = penetrable;
    return solid;
}
const Solid kDrywall = Of(2.5f, 0.6f);
const Solid kConcrete = Of(15, 4.25f, 2);
const Solid kStrongConcrete = Of(15, 5.5f, 3);
constexpr float k556 = 700, k9mm = 250, k762x51 = 1250;

float Factor(const Solid& solid, float ammo, int level) {
    return CoverFactor(ammo, MeasureCover(&solid, 1, level));
}

// A trained rifleman five metres from where someone was, a second ago, behind drywall.
CoverFireInput BehindDrywall(Skill skill = Skill::Trained) {
    CoverFireInput in;
    in.shooter.skill = skill;
    in.shooter.aimingDownSights = true;
    in.shooter.secondsOnTarget = 1;
    in.shooter.roundsInMagazine = 30;
    in.shooter.spareMagazines = 2;
    in.shooter.weapon.magazineCapacity = 30;
    in.seed = 5;
    in.now = 10;
    in.lastSeen = 9;
    in.uncertaintyRadius = 50;
    in.muzzle = {0, 0, 150};
    in.aim = {500, 0, 150};
    in.path = MeasureCover(&kDrywall, 1, 4);
    in.ammoPenetrationDistance = k556;
    in.ammoLevel = 4;
    in.damage = 30;
    return in;
}

CoverFireInput Behind(const Solid& solid, Skill skill) {
    CoverFireInput in = BehindDrywall(skill);
    in.path = MeasureCover(&solid, 1, in.ammoLevel);
    return in;
}

}  // namespace

TEST(penetration, drywall_barely_slows_a_rifle_round) {
    CHECK_NEAR(Factor(kDrywall, k556, 4), 0.979, 0.002);
    CHECK_NEAR(Factor(kDrywall, k9mm, 2), 0.94, 0.002);
}

TEST(penetration, soft_concrete_stops_all_but_the_heaviest) {
    CHECK_NEAR(Factor(kConcrete, k556, 4), 0, 1e-6);  // under a tenth left: dropped
    CHECK_NEAR(Factor(kConcrete, k762x51, 4), 0.49, 0.002);
    CHECK_NEAR(Factor(kConcrete, k9mm, 2), 0, 1e-6);
}

TEST(penetration, armour_level_blocks_outright) {
    const CoverPath nine = MeasureCover(&kStrongConcrete, 1, 2);
    CHECK(nine.stopped);
    CHECK_NEAR(CoverFactor(k762x51, nine), 0, 1e-6);
    CHECK(!MeasureCover(&kDrywall, 1, 0).stopped);
    const Solid dirt = Of(1, 1, 0, false);
    CHECK(MeasureCover(&dirt, 1, 5).stopped);
}

TEST(penetration, solids_add_up) {
    const Solid walls[] = {kDrywall, kDrywall, Of(4, 1)};
    const CoverPath path = MeasureCover(walls, 3, 2);
    CHECK_NEAR(path.depth, 1.5 + 1.5 + 4, 1e-4);
    CHECK_OP(path.solids, ==, 3);
    CHECK_NEAR(CoverFactor(k9mm, path), (25.0 - 7) / 25, 1e-4);
    CHECK_NEAR(CoverFactor(k9mm, CoverPath{}), 1, 1e-6);
}

TEST(penetration, the_cap_holds_only_a_suspects_round_that_lost_enough) {
    CHECK_NEAR(CoverDamage(30, 0.9f, true), 4.5, 1e-4);
    CHECK_NEAR(CoverDamage(30, 0.94f, true), 28.2, 1e-3);  // lost too little to be capped
    CHECK_NEAR(CoverDamage(30, 0.9f, false), 27, 1e-3);
    CHECK_NEAR(CoverDamage(3, 0.5f, true), 1.5, 1e-4);
    CHECK_NEAR(CoverDamage(30, 0, false), 0, 1e-6);
}

TEST(penetration, fires_at_a_fresh_memory_behind_thin_cover) {
    const CoverFireDecision d = DecideCoverFire(BehindDrywall());
    CHECK(d.kind == CoverFire::Aimed);
    CHECK_OP(d.rounds, ==, 3);
    CHECK_OP(d.chance, >, 0.02f);
    CHECK_NEAR(d.factor, 0.979, 0.002);
}

TEST(penetration, never_without_a_fresh_contact) {
    for (int s = 0; s < 5; ++s) {
        CoverFireInput in = BehindDrywall(static_cast<Skill>(s));
        in.shooter.stress = 1;
        in.lastSeen = -1;
        CHECK(DecideCoverFire(in).kind == CoverFire::None);
        in.lastSeen = in.now - 30;
        CHECK(DecideCoverFire(in).kind == CoverFire::None);
        in.lastSeen = in.now - 0.5;
        in.visibleNow = true;  // ordinary fire's business
        CHECK(DecideCoverFire(in).kind == CoverFire::None);
    }
}

TEST(penetration, nothing_in_the_way_means_they_have_gone) {
    CoverFireInput in = BehindDrywall();
    in.path = {};
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
}

TEST(penetration, the_practised_hold_when_a_friend_is_by_the_line) {
    CoverFireInput in = BehindDrywall();
    in.friends = {{650, 60, 150}};  // just beyond the target
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
    in.friends = {{650, 600, 150}};
    CHECK(DecideCoverFire(in).kind == CoverFire::Aimed);
    CoverFireInput green = BehindDrywall(Skill::Untrained);
    green.shooter.stress = 0.8f;
    green.friends = {{650, 60, 150}};
    CHECK(DecideCoverFire(green).kind == CoverFire::Spray);
}

TEST(penetration, only_the_frightened_untrained_spray_at_concrete) {
    CHECK(DecideCoverFire(Behind(kConcrete, Skill::Trained)).kind == CoverFire::None);
    CoverFireInput green = Behind(kConcrete, Skill::Untrained);
    CHECK(DecideCoverFire(green).kind == CoverFire::None);  // calm
    green.shooter.stress = 0.8f;
    const CoverFireDecision d = DecideCoverFire(green);
    CHECK(d.kind == CoverFire::Spray);
    CHECK_OP(d.rounds, ==, 8);
}

TEST(penetration, an_officer_fires_only_at_whom_they_saw_and_only_to_hit) {
    CoverFireInput in = BehindDrywall();
    in.officer = true;
    CHECK(DecideCoverFire(in).kind == CoverFire::Aimed);
    in.lastSeen = -1;  // heard only
    in.lastHeard = 9;
    CHECK(!CoverFireDue(in));
    in.lastSeen = 9;
    in.shooter.skill = Skill::Amateur;
    CHECK(!CoverFireDue(in));
    in.shooter.skill = Skill::Untrained;
    in.shooter.stress = 1;
    CHECK(DecideCoverFire(in).kind == CoverFire::None);

    harness::DefaultTuningAfter restore;
    Tuning tuning;
    tuning.cover.killValue = 0.99f;
    SetTuning(tuning);
    in = BehindDrywall();
    CHECK(DecideCoverFire(in).kind == CoverFire::Suppress);
    in.officer = true;
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
}

TEST(penetration, an_officer_gives_others_more_room) {
    CoverFireInput in = BehindDrywall();
    in.friends = {{650, 190, 150}};
    CHECK(DecideCoverFire(in).kind == CoverFire::Aimed);
    in.officer = true;
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
    in.friends = {{-50, 60, 150}, {-5, -90, 150}};  // abreast of them, behind the muzzle
    CHECK(DecideCoverFire(in).kind == CoverFire::Aimed);
    in.friends = {{75, 60, 150}};  // a step ahead
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
    in.friends = {{250, 150, 150}};
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
    in.friends = {{1200, 0, 150}};  // well beyond where a round is watched to
    CHECK(DecideCoverFire(in).kind == CoverFire::Aimed);
}

TEST(penetration, the_practised_stop_for_it_more_often_and_nobody_always) {
    int stops[5] = {}, giving = 0;
    constexpr int kDraws = 4000;
    for (int s = 0; s < 5; ++s) {
        for (int i = 0; i < kDraws; ++i) {
            const std::uint64_t seed = MixSeed(17, static_cast<std::uint64_t>(i));
            stops[s] += BreaksOffToFire(static_cast<Skill>(s), false, seed);
            if (s == 4) giving += BreaksOffToFire(Skill::Elite, true, seed);
        }
        CHECK_NEAR(stops[s] / static_cast<float>(kDraws), GetTuning().cover.breakOff[static_cast<std::size_t>(s)], 0.03);
        if (s) CHECK_OP(stops[s], >, stops[s - 1]);
    }
    CHECK_OP(stops[4], <, kDraws);
    CHECK_NEAR(giving / static_cast<float>(kDraws), 0.325, 0.03);
}

TEST(penetration, keeps_two_fifths_of_a_magazine_back) {
    CoverFireInput in = BehindDrywall();
    in.shooter.roundsInMagazine = 12;
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
    in.shooter.roundsInMagazine = 13;
    CHECK_OP(DecideCoverFire(in).rounds, ==, 1);
}

TEST(penetration, the_practised_trust_their_ears_when_sure_of_the_place) {
    CoverFireInput in = BehindDrywall();
    in.lastSeen = -1;
    in.lastHeard = 9;
    in.uncertaintyRadius = 100;
    CHECK(DecideCoverFire(in).kind == CoverFire::Aimed);
    in.uncertaintyRadius = 200;
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
    in.uncertaintyRadius = 100;
    in.shooter.skill = Skill::Amateur;
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
}

TEST(penetration, a_sound_since_they_were_seen_has_to_be_a_near_one) {
    CoverFireInput in = BehindDrywall();
    in.lastHeard = in.now;
    in.uncertaintyRadius = 200;
    CHECK(CoverFireDue(in));  // still where they were seen
    in.byEar = true;
    CHECK(CoverFireDue(in));  // followed by ear in the next room
    in.uncertaintyRadius = 300;
    CHECK(!CoverFireDue(in));
    in.officer = true;
    CHECK(!CoverFireDue(in));
}

TEST(penetration, nobody_shoots_through_a_floor_at_a_sound) {
    for (int s = 0; s < 5; ++s) {
        CoverFireInput in = BehindDrywall();
        in.shooter.skill = static_cast<Skill>(s);
        in.shooter.stress = 1;
        in.lastHeard = in.now;
        in.uncertaintyRadius = 50;
        in.byEar = in.otherFloor = true;
        CHECK(!CoverFireDue(in));
        in.lastSeen = -1;
        CHECK(!CoverFireDue(in));
        in.lastSeen = in.now - 0.5;
        in.byEar = false;  // seen up there a moment ago
        CHECK(CoverFireDue(in));
    }
}

TEST(penetration, nobody_shoots_at_a_sound_they_could_not_place) {
    for (int s = 0; s < 5; ++s) {
        CoverFireInput in = BehindDrywall(static_cast<Skill>(s));
        in.shooter.stress = 1;
        in.lastHeard = in.now;
        in.byEar = true;
        in.uncertaintyRadius = 50;
        CHECK(CoverFireDue(in));
        in.placed = false;
        CHECK(!CoverFireDue(in));
        CHECK(DecideCoverFire(in).kind == CoverFire::None);
        in.lastSeen = -1;
        CHECK(!CoverFireDue(in));
    }
}

TEST(penetration, no_floor_and_no_second_wall_for_a_sound) {
    CoverFireInput in = BehindDrywall();
    in.lastHeard = in.now;
    in.uncertaintyRadius = 100;
    in.wallsBetween = 3;  // seen going behind them: as long as the round gets through
    CHECK(DecideCoverFire(in).kind == CoverFire::Aimed);
    in.byEar = true;
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
    in.wallsBetween = 1;
    CHECK(DecideCoverFire(in).kind == CoverFire::Aimed);
    for (const bool byEar : {false, true}) {
        in.byEar = byEar;
        in.floorsBetween = 1;
        CHECK(DecideCoverFire(in).kind == CoverFire::None);
    }
}

TEST(penetration, in_a_panic_no_more_than_one_wall_even_at_somebody_just_seen) {
    for (const Skill skill : {Skill::Untrained, Skill::Amateur, Skill::Trained, Skill::Elite}) {
        CoverFireInput in = BehindDrywall(skill);
        in.shooter.stress = 1;
        in.wallsBetween = 1;
        CHECK(DecideCoverFire(in).rounds > 0);
        in.wallsBetween = 3;
        CHECK((DecideCoverFire(in).rounds > 0) == (skill != Skill::Untrained));
        // Whoever it is, out of their mind.
        in.shooter.reckless = true;
        CHECK(DecideCoverFire(in).kind == CoverFire::None);
        for (const bool bySound : {false, true}) {
            CHECK(MayFireThroughWalls(bySound, skill, 0, 0));
            CHECK(MayFireThroughWalls(bySound, skill, 1, 0));
            CHECK(!MayFireThroughWalls(bySound, skill, 0, 1));
            CHECK(MayFireThroughWalls(bySound, skill, 2, 0) == (!bySound && skill != Skill::Untrained));
        }
    }
}

TEST(penetration, a_sound_elsewhere_leaves_the_place_they_were_seen) {
    Contact contact;
    contact.believedLocation = {0, 900, 0};
    contact.seenLocation = {500, 0, 0};
    contact.lastSeen = 9;
    contact.lastHeard = contact.lastPlaced = 10;
    contact.uncertaintyRadius = 200;
    contact.byEar = true;
    // Steps right behind the wall: they have gone there.
    CoverSpot spot = WhereToFire(contact, false, false, 10);
    CHECK(spot.byEar && spot.placed);
    CHECK_OP(spot.at.y, ==, 900.0f);
    CHECK_NEAR(spot.lastHeard, 10, 1e-9);
    // From upstairs, from beyond two walls, or from who knows where: the last place in view.
    for (int which = 0; which < 3; ++which) {
        Contact other = contact;
        if (which == 1) other.placed = false;
        if (which == 2) other.uncertaintyRadius = 400;
        spot = WhereToFire(other, which == 0, false, 10);
        CHECK(!spot.byEar && !spot.otherFloor);
        CHECK_OP(spot.at.x, ==, 500.0f);
        CHECK_OP(spot.lastHeard, <, 0);
        CHECK_NEAR(spot.uncertaintyRadius, 25 + 100, 0.01);  // a second out of sight
        CoverFireInput in = BehindDrywall();
        in.lastHeard = spot.lastHeard;
        in.uncertaintyRadius = spot.uncertaintyRadius;
        in.byEar = spot.byEar;
        in.placed = spot.placed;
        CHECK(CoverFireDue(in));  // somebody who has just stepped out of view is still shot at
        in.lastSeen = 1;
        CHECK(!CoverFireDue(in));  // not a while later, whatever is heard elsewhere
    }
    // Never seen: there is only the sound, and it is not enough.
    contact.lastSeen = -1;
    contact.placed = false;
    spot = WhereToFire(contact, false, false, 10);
    CHECK(spot.byEar && !spot.placed);
}

TEST(penetration, shots_go_at_the_chest_and_not_at_what_made_the_noise) {
    CHECK_NEAR(CoverAimHeight(false, 96, 0.0f, 0), 116, 1e-3);  // seen: their middle, and a little up
    CHECK_NEAR(CoverAimHeight(false, 60, 0.0f, 0), 80, 1e-3);   // crouched
    for (const float noise : {0.0f, 96.0f, 186.0f}) {           // a foot, a gun, the top of a door
        CHECK_NEAR(CoverAimHeight(true, noise, 0.0f, 0), 115, 1e-3);
        CHECK_NEAR(CoverAimHeight(true, noise, 40.0f, 0), 155, 1e-3);          // a few steps up
        CHECK_NEAR(CoverAimHeight(true, noise, std::nullopt, 300), 415, 1e-3);  // their own floor
    }
}

TEST(penetration, only_a_door_just_kicked_and_in_the_same_room_is_fired_at) {
    SoundPath path;
    path.distance = 700;
    const Heard here = HowHeard(SoundKind::Break, path);
    CHECK(MayFireAtDoor(here, 0));
    CHECK(MayFireAtDoor(here, 2));
    CHECK(!MayFireAtDoor(here, 30));
    CHECK(!MayFireAtDoor(here, -1));
    CHECK(!MayFireAtDoor(Heard{}, 1));
    path.clear = false;
    CHECK(MayFireAtDoor(HowHeard(SoundKind::Break, path), 1));  // a table in the way
    path.walls = 1;
    CHECK(!MayFireAtDoor(HowHeard(SoundKind::Break, path), 1));
    path.walls = 0;
    path.floors = 1;
    CHECK(!MayFireAtDoor(HowHeard(SoundKind::Break, path), 1));
}

TEST(penetration, suppresses_when_a_hit_is_unlikely) {
    harness::DefaultTuningAfter restore;
    Tuning tuning;
    tuning.cover.killValue = 0.99f;
    SetTuning(tuning);
    CoverFireInput in = BehindDrywall();
    CoverFireDecision d = DecideCoverFire(in);
    CHECK(d.kind == CoverFire::Suppress);
    CHECK_OP(d.rounds, ==, 4);
    in.lastString = in.now - 2;  // one string per four seconds
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
    in.lastString = -100;
    in.shooter.spareMagazines = 0;
    CHECK(DecideCoverFire(in).kind == CoverFire::None);
}

TEST(penetration, doubt_about_the_place_lowers_the_odds) {
    CoverFireInput sure = BehindDrywall(), unsure = BehindDrywall();
    sure.uncertaintyRadius = 0;
    unsure.uncertaintyRadius = 150;
    CHECK_OP(DecideCoverFire(sure).chance, >, DecideCoverFire(unsure).chance);
    CHECK_NEAR(UncertaintyDegrees(100, 500), 5.71, 0.02);
}

TEST(penetration, the_aim_point_stays_inside_the_doubt_and_repeats) {
    const Vec3 believed{100, 200, 130};
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
        const Vec3 p = CoverAimPoint(believed, 80, seed);
        CHECK_OP(std::hypot(p.x - believed.x, p.y - believed.y), <=, 80.01f);
        CHECK_NEAR(p.z, believed.z, 1e-4);
        const Vec3 again = CoverAimPoint(believed, 80, seed);
        CHECK_NEAR(p.x, again.x, 1e-6);
    }
}

TEST(penetration, distance_to_a_line_runs_past_the_target) {
    const Vec3 from{0, 0, 0}, to{100, 0, 0};
    CHECK_NEAR(DistanceToLine(from, to, 0, {200, 0, 0}), 100, 1e-3);
    CHECK_NEAR(DistanceToLine(from, to, 300, {200, 30, 0}), 30, 1e-3);
    CHECK_NEAR(DistanceToLine(from, to, 300, {-40, 30, 0}), 50, 1e-3);
}
