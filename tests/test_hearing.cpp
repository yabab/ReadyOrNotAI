#include "harness.h"
#include "neoai/hearing.h"
#include "neoai/tuning.h"

using namespace neoai;

namespace {

constexpr SoundKind kAll[] = {SoundKind::Creep, SoundKind::Step,  SoundKind::Run,
                              SoundKind::Door,  SoundKind::Voice, SoundKind::Bang};
constexpr SoundKind kSlight[] = {SoundKind::Creep, SoundKind::Step, SoundKind::Run, SoundKind::Door};

SoundPath Open(float distance) {
    SoundPath path;
    path.distance = distance;
    return path;
}

SoundPath Walled(float distance) {
    SoundPath path = Open(distance);
    path.clear = false;
    return path;
}

SoundPath Upstairs(float distance) {
    SoundPath path = Walled(distance);
    path.otherFloor = true;
    return path;
}

SoundPath FromOutside(float distance) {
    SoundPath path = Walled(distance);
    path.outside = true;
    return path;
}

bool Plain(SoundKind kind, const SoundPath& path) { return HowHeard(kind, path).how == Hearing::Plain; }
bool Nothing(SoundKind kind, const SoundPath& path) { return HowHeard(kind, path).how == Hearing::Nothing; }

}  // namespace

TEST(hearing, steps_in_the_same_room_are_heard_and_fade) {
    const Heard near = HowHeard(SoundKind::Step, Open(700));
    CHECK(near.how == Hearing::Plain);
    CHECK(near.known);
    CHECK(near.placed);
    CHECK_OP(near.distance, ==, 700.0f);
    const Heard far = HowHeard(SoundKind::Step, Open(1000));
    CHECK(far.how == Hearing::Faint);
    CHECK(!far.known);
    CHECK(!far.placed);
    CHECK(Nothing(SoundKind::Step, Open(1300)));
    CHECK(Nothing(SoundKind::Creep, Open(700)));
    CHECK(Plain(SoundKind::Creep, Open(250)));
}

TEST(hearing, running_in_the_next_room_still_counts) {
    const Heard next = HowHeard(SoundKind::Run, Walled(590));
    CHECK(next.how == Hearing::Plain);
    CHECK(next.known);
    CHECK(next.placed);
    CHECK_NEAR(next.distance, 1180, 0.01);
}

TEST(hearing, steps_outside_the_house_are_not_next_door) {
    // Walking past, three metres from the wall.
    CHECK(!HowHeard(SoundKind::Step, FromOutside(400)).known);
    CHECK(Nothing(SoundKind::Step, FromOutside(500)));
    // Running up: heard at the wall, a rumour further off, nothing across the yard.
    CHECK(Plain(SoundKind::Run, FromOutside(390)));
    CHECK(HowHeard(SoundKind::Run, FromOutside(550)).how == Hearing::Faint);
    CHECK(Nothing(SoundKind::Run, FromOutside(700)));
}

TEST(hearing, nobody_can_place_a_step_beyond_a_floor_or_an_outer_wall) {
    for (const SoundKind kind : kSlight) {
        for (float distance = 0; distance < 1500; distance += 50) {
            CHECK(!HowHeard(kind, Upstairs(distance)).placed);
            CHECK(!HowHeard(kind, FromOutside(distance)).placed);
        }
    }
    // Through an open door or a stairwell there is nothing in the way.
    SoundPath seen = Upstairs(300);
    seen.outside = true;
    seen.clear = true;
    CHECK(HowHeard(SoundKind::Run, seen).placed);
}

TEST(hearing, more_in_between_never_brings_it_nearer) {
    for (const SoundKind kind : kAll) {
        for (float distance = 0; distance < 8000; distance += 100) {
            SoundPath both = Upstairs(distance);
            both.outside = true;
            const float open = SoundDistance(kind, Open(distance)), wall = SoundDistance(kind, Walled(distance));
            CHECK_OP(open, <=, wall);
            CHECK_OP(wall, <=, SoundDistance(kind, Upstairs(distance)));
            CHECK_OP(wall, <=, SoundDistance(kind, FromOutside(distance)));
            CHECK_OP(SoundDistance(kind, Upstairs(distance)), <=, SoundDistance(kind, both));
        }
    }
}

TEST(hearing, a_shot_is_known_however_far_and_a_kicked_door_goes_through_walls) {
    const Heard shot = HowHeard(SoundKind::Bang, Walled(5000));
    CHECK(shot.known);
    CHECK(shot.how == Hearing::Faint);
    CHECK_OP(shot.distance, ==, 5000.0f);
    CHECK(Plain(SoundKind::Bang, FromOutside(1900)));
}

TEST(hearing, a_shout_carries_further_than_a_door) {
    CHECK(Plain(SoundKind::Voice, FromOutside(900)));
    CHECK(!HowHeard(SoundKind::Voice, Walled(1200)).known);
    CHECK(Plain(SoundKind::Voice, Open(1900)));
    CHECK(Plain(SoundKind::Door, Walled(450)));
    CHECK(!HowHeard(SoundKind::Door, FromOutside(450)).known);
    CHECK(Nothing(SoundKind::Door, FromOutside(1200)));
}

TEST(hearing, noise_round_them_drowns_it) {
    for (const SoundKind kind : kAll) {
        SoundPath path = Walled(300);
        const float quiet = SoundDistance(kind, path);
        path.background = 2;
        CHECK_NEAR(SoundDistance(kind, path), 2 * quiet, 0.01);
        path.background = 0;  // never better than quiet
        CHECK_NEAR(SoundDistance(kind, path), quiet, 0.01);
    }
}

TEST(hearing, the_ranges_are_settings) {
    harness::DefaultTuningAfter restore;
    Tuning tuning;
    tuning.hearing.wall = 1;
    tuning.hearing.outside = 1;
    tuning.brace.hearCm = 500;
    SetTuning(tuning);
    CHECK(Plain(SoundKind::Step, FromOutside(790)));
    CHECK(!Plain(SoundKind::Run, Open(510)));
}
