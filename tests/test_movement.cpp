// Speed by the player's rules, running and shooting, getting down, and room for others.
#include "harness.h"
#include "neoai/movement.h"

using namespace neoai;

namespace {

Going Of(Role role, bool engaged, bool crouched, Urgency urgency = Urgency::None) {
    Going going;
    going.role = role;
    going.engaged = engaged;
    going.crouched = crouched;
    going.urgency = urgency;
    return going;
}

}  // namespace

TEST(movement, caps_are_the_players_own_figures) {
    const PlayerPace pace;
    CHECK_NEAR(SpeedCap(Of(Role::Suspect, true, false), pace), 240, 0.01);
    CHECK_NEAR(SpeedCap(Of(Role::Suspect, false, false), pace), 416, 0.01);
    CHECK_NEAR(SpeedCap(Of(Role::Swat, true, true), pace), 120, 0.01);
    CHECK_NEAR(SpeedCap(Of(Role::Suspect, false, true), pace), 208, 0.01);

    Going civilian = Of(Role::Civilian, false, false);
    civilian.calm = true;
    CHECK_NEAR(SpeedCap(civilian, pace), 170, 0.01);
    civilian.urgency = Urgency::Run;  // asked to run, calm or not
    CHECK_NEAR(SpeedCap(civilian, pace), 416, 0.01);
    civilian.urgency = Urgency::Hurry;
    CHECK_NEAR(SpeedCap(civilian, pace), 320, 0.01);

    Going escort = Of(Role::Swat, false, false);
    escort.escorting = true;
    CHECK_NEAR(SpeedCap(escort, pace), 416, 0.01);  // no slower for having somebody along
}

TEST(movement, urgency_and_getting_away) {
    const PlayerPace pace;
    CHECK_NEAR(SpeedCap(Of(Role::Suspect, false, false, Urgency::Walk), pace), 170, 0.01);
    CHECK_NEAR(SpeedCap(Of(Role::Suspect, true, false, Urgency::Hurry), pace), 240, 0.01);
    // Running to get away is running, a gun up or not (they cannot fire while at it).
    CHECK_NEAR(SpeedCap(Of(Role::Suspect, true, false, Urgency::Run), pace), 416, 0.01);
}

TEST(movement, caps_never_exceed_the_player) {
    const PlayerPace pace;
    for (const Role role : {Role::Suspect, Role::Civilian, Role::Swat}) {
        for (int bits = 0; bits < 16; ++bits) {
            for (const Urgency urgency : {Urgency::None, Urgency::Walk, Urgency::Hurry, Urgency::Run}) {
                Going going = Of(role, bits & 1, bits & 2, urgency);
                going.escorting = bits & 4;
                going.calm = bits & 8;
                const float cap = SpeedCap(going, pace);
                CHECK_OP(cap, <=, pace.runSpeed * pace.sprint + 0.01f);
                CHECK_OP(cap, >, 0.0f);
                if (going.crouched) CHECK_OP(cap, <=, pace.runSpeed * pace.sprint * pace.crouch + 0.01f);
            }
        }
    }
}

TEST(movement, the_multiplier_never_raises_a_speed) {
    CHECK_NEAR(SpeedMultiplier(1, 240, 300), 0.8, 0.001);
    CHECK_NEAR(SpeedMultiplier(1, 416, 300), 1, 0.001);
    CHECK_NEAR(SpeedMultiplier(1, 416, 150), 1, 0.001);
    // The game's own reduction stays on top.
    CHECK_NEAR(SpeedMultiplier(0.85f, 240, 300), 0.68, 0.001);
    CHECK_NEAR(SpeedMultiplier(0.5f, 416, 300), 0.5, 0.001);
    CHECK_OP(SpeedMultiplier(0, 240, 300), ==, 0.0f);
    CHECK_OP(SpeedMultiplier(1, 240, 0), ==, 1.0f);  // no gait to speak of
    for (float base = 0.2f; base <= 1.2f; base += 0.2f) {
        for (float gait = 50; gait <= 500; gait += 50) {
            const float out = SpeedMultiplier(base, 240, gait);
            CHECK_OP(out, <=, base + 1e-5f);
            CHECK_OP(out * gait, <=, 240 * base + 0.01f);
        }
    }
}

TEST(movement, odd_player_figures_are_not_believed) {
    const PlayerPace sane = Sane({0, 5, 9});
    CHECK_OP(sane.runSpeed, ==, 320.0f);
    CHECK_OP(sane.crouch, ==, 0.5f);
    CHECK_OP(sane.sprint, ==, 1.3f);
    CHECK_OP(Sane({300, 0.6f, 1.2f}).runSpeed, ==, 300.0f);
}

TEST(movement, no_shooting_while_running_or_just_after) {
    CHECK(MayFireAtSpeed(240, 10));
    CHECK(MayFireAtSpeed(260, 10));
    CHECK(!MayFireAtSpeed(261, 10));
    CHECK(!MayFireAtSpeed(100, 0.2f));
    CHECK(MayFireAtSpeed(100, 0.25f));
}

TEST(movement, under_fire_they_get_down_and_stay) {
    CHECK(!CrouchUnderFire(0.44f, false, 10, 10));
    CHECK(CrouchUnderFire(0.45f, false, 10, 0));
    CHECK(!CrouchUnderFire(0.9f, false, 0.4f, 0));  // only just got up
    CHECK(CrouchUnderFire(0, true, 1, 5));          // not down long enough
    CHECK(CrouchUnderFire(0, true, 5, 1.4f));       // not calm long enough
    CHECK(!CrouchUnderFire(0, true, 5, 1.5f));
}

TEST(movement, crouching_does_not_flap) {
    // Suppression swinging round the thresholds every tenth of a second.
    bool down = false;
    float pose = 10, calm = 10, last = 0;
    int changes = 0;
    for (int i = 0; i < 600; ++i) {
        const float time = i * 0.1f;
        const float suppression = (i % 2) ? 0.5f : 0.1f;
        if (suppression >= 0.2f) calm = 0;
        const bool want = CrouchUnderFire(suppression, down, pose, calm);
        if (want != down) {
            ++changes;
            if (changes > 1) CHECK_OP(time - last, >=, 0.45f);
            down = want;
            pose = 0;
            last = time;
        }
        pose += 0.1f;
        calm += 0.1f;
    }
    CHECK_OP(changes, ==, 1);  // down, and there they stay
}

TEST(movement, doorway_edges) {
    const Vec3 middle{0, 0, 0}, across{1, 0, 0};
    CHECK(InDoorway({0, 0, 90}, middle, across, 100));
    CHECK(InDoorway({49, 44, 90}, middle, across, 100));
    CHECK(!InDoorway({51, 0, 90}, middle, across, 100));   // past the depth
    CHECK(!InDoorway({0, 46, 90}, middle, across, 100));   // against the frame
    CHECK(!InDoorway({0, 0, 400}, middle, across, 100));   // the floor above
    CHECK(!InDoorway({0, 0, 90}, middle, {0, 0, 0}, 100));
}

TEST(movement, stopped_at_the_frame_short_of_getting_through) {
    const Vec3 middle{0, 0, 0}, across{1, 0, 0}, sent{300, 0, 90};
    // Just short of the doorway's line and beside its opening: the next one cannot get by.
    CHECK(!InDoorway({-20, 62, 90}, middle, across, 120));
    CHECK(HeldAtJamb({-20, 62, 90}, middle, across, 120, sent));
    CHECK(!HeldAtJamb({-20, 95, 90}, middle, across, 120, sent));   // well clear of the frame
    CHECK(!HeldAtJamb({-60, 62, 90}, middle, across, 120, sent));   // still on their way up to it
    CHECK(!HeldAtJamb({30, 62, 90}, middle, across, 120, sent));    // through it
    CHECK(!HeldAtJamb({-20, 62, 90}, middle, across, 120, {-300, 0, 90}));  // sent nowhere beyond
    CHECK(!HeldAtJamb({-20, 62, 90}, middle, across, 120, {20, 300, 90}));  // sent to the doorway itself
    CHECK(!HeldAtJamb({-20, 62, 400}, middle, across, 120, sent));  // the floor above
    CHECK(!HeldAtJamb({-20, 62, 90}, middle, {0, 0, 0}, 120, sent));
}

TEST(movement, the_way_ahead) {
    const Vec3 from{0, 0, 90}, heading{1, 0, 0};
    CHECK(AheadInCorridor(from, heading, {100, 0, 90}));
    CHECK(AheadInCorridor(from, heading, {250, 60, 90}));
    CHECK(!AheadInCorridor(from, heading, {251, 0, 90}));
    CHECK(!AheadInCorridor(from, heading, {100, 61, 90}));
    CHECK(!AheadInCorridor(from, heading, {-10, 0, 90}));
    CHECK(!AheadInCorridor(from, heading, {100, 0, 400}));
    CHECK(!AheadInCorridor(from, {0, 0, 0}, {100, 0, 90}));
}

TEST(movement, lines_of_fire) {
    const Vec3 shooter{0, 0, 150}, target{1000, 0, 150};
    CHECK(CrossesLine({500, -100, 90}, {500, 100, 90}, shooter, target));
    CHECK(CrossesLine({500, 45, 90}, {500, 45, 90}, shooter, target));   // standing in it
    CHECK(!CrossesLine({500, 46, 90}, {500, 46, 90}, shooter, target));
    CHECK(!CrossesLine({500, -200, 90}, {500, -60, 90}, shooter, target));
    CHECK(CrossesLine({500, -100, 90}, {500, -40, 90}, shooter, target));
    CHECK(!CrossesLine({-200, -100, 90}, {-200, 100, 90}, shooter, target));  // behind the gun
    CHECK(!CrossesLine({500, -100, 600}, {500, 100, 600}, shooter, target));  // another floor
    CHECK_NEAR(LineClearance({500, 100, 90}, {500, 100, 90}, shooter, target), 100, 0.01);
}

TEST(movement, steps_out_of_the_way) {
    const Vec3 from{0, 0, 90}, heading{1, 0, 0};
    const Vec3 at{150, 20, 90};
    const std::vector<Vec3> steps = SidestepCandidates(at, from, heading);
    CHECK_OP(steps.size(), ==, std::size_t{5});
    // Their own side first, clear of the corridor; then further; then the other side.
    CHECK_NEAR(steps[0].x, 150, 0.01);
    CHECK_NEAR(steps[0].y, 100, 0.01);
    CHECK_NEAR(steps[1].y, 180, 0.01);
    CHECK_NEAR(steps[2].y, -100, 0.01);
    CHECK_OP(steps[3].x, >, at.x);  // on ahead
    for (int i = 0; i < 3; ++i) CHECK(!AheadInCorridor(from, heading, steps[i]));
    CHECK(SidestepCandidates(at, from, {0, 0, 0}).empty());
}

TEST(movement, out_of_a_doorway_towards_where_they_were_going) {
    const Vec3 middle{0, 0, 0}, across{1, 0, 0};
    const std::vector<Vec3> out = DoorwayCandidates({10, 0, 90}, middle, across, {-500, 0, 90});
    CHECK_OP(out.size(), ==, std::size_t{6});
    CHECK_OP(out[0].x, <, 0.0f);  // the goal's side
    for (const Vec3& spot : out) CHECK(!InDoorway(spot, middle, across, 100));
    // Nowhere to go: the side they are on.
    const std::vector<Vec3> own = DoorwayCandidates({10, 0, 90}, middle, across, {10, 0, 90});
    CHECK_OP(own[0].x, >, 0.0f);
    // Ordered to a side: never back to the other, further in when the near places are taken.
    const std::vector<Vec3> ordered = DoorwayCandidates({10, 0, 90}, middle, across, {-500, 0, 90}, true);
    CHECK_OP(ordered.size(), ==, std::size_t{9});
    for (const Vec3& spot : ordered) CHECK_OP(spot.x, <, 0.0f);
    CHECK_OP(ordered[5].x, <, ordered[2].x);
    CHECK_OP(ordered[8].x, <, ordered[5].x);
}

TEST(movement, behind_the_shooter) {
    const Vec3 spot = Behind({0, 0, 90}, {500, 0, 90});
    CHECK_NEAR(spot.x, -100, 0.01);
    CHECK_NEAR(spot.y, 0, 0.01);
}
