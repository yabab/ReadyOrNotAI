// Grenades officers throw through a door: which go deeper, on what knowledge, and to where.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "harness.h"
#include "neoai/throwing.h"
#include "neoai/tuning.h"

using namespace neoai;
using namespace neoai::throwing;

namespace {

struct Box {
    float left, right, near, far, low = 0, high = 270;  // y, x and z
    bool Holds(const Vec3& at) const {
        return at.y > left && at.y < right && at.x > near && at.x < far && at.z > low && at.z < high;
    }
};

// A room beyond a door at 0,0 that is entered along +x: open floor in `floors`, less `things`.
struct Place {
    std::vector<Box> floors;
    std::vector<Box> things;

    bool Inside(const Vec3& at) const {
        const auto holds = [&](const Box& box) { return box.Holds(at); };
        return std::any_of(floors.begin(), floors.end(), holds) && std::none_of(things.begin(), things.end(), holds);
    }
    World Ask() const {
        World world;
        world.floor = [this](const Vec3& at) -> std::optional<Vec3> {
            if (!Inside({at.x, at.y, 1})) return std::nullopt;
            return Vec3{at.x, at.y, 0};
        };
        world.clear = [this](const Vec3& a, const Vec3& b) {
            for (int i = 1; i <= 50; ++i) {
                const float s = static_cast<float>(i) / 50.0f;
                if (!Inside({a.x + (b.x - a.x) * s, a.y + (b.y - a.y) * s, a.z + (b.z - a.z) * s})) return false;
            }
            return true;
        };
        return world;
    }
    std::vector<Vec3> Spots() const {
        std::vector<Vec3> spots;
        for (float x = 50; x < 3000; x += 150) {
            for (float y = -2000; y < 2000; y += 150) {
                if (Inside({x, y, 1})) spots.push_back({x, y, 0});
            }
        }
        return spots;
    }
};

const Place kRoom{{{-300, 300, 0, 800}}, {}};

Throw Of(Grenade grenade, const Place& place) {
    Throw t;
    t.grenade = grenade;
    t.doorway = {0, 0, 110};
    t.inward = {1, 0, 0};
    t.room = place.Spots();
    t.looks.assign(8, -1.0f);
    t.hand = 120;
    t.fuse = 2;
    return t;
}

Known Seen(float x, float y, float age) {
    Known one;
    one.at = {x, y, 90};
    one.age = age;
    one.doubt = age * 100;
    one.seen = true;
    return one;
}

Known Heard(float x, float y, float age) {
    Known one = Seen(x, y, age);
    one.doubt += 300;
    one.seen = false;
    return one;
}

float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Everything that holds for any throw of ours: on open floor, reached through free air, past the
// door by enough, and let fall rather than thrown on at the end.
void CheckSound(const Throw& t, const Place& place, const Plan& plan) {
    CHECK(plan.ours);
    if (!plan.ours) return;
    const auto& n = GetTuning().throwing;
    CHECK(place.Inside({plan.spot.x, plan.spot.y, 1}));
    CHECK_OP(Flat(plan.spot, t.doorway), >=, n.nearestCm);
    CHECK_OP(Flat(plan.spot, t.doorway), <=, n.farthestCm);
    CHECK_OP(plan.spot.x, >=, 100.0f);
    CHECK_OP(plan.heading.x, >, 0.0f);
    CHECK_NEAR(std::sqrt(plan.heading.x * plan.heading.x + plan.heading.y * plan.heading.y +
                         plan.heading.z * plan.heading.z), 1.0f, 1e-3f);
    // The game's own path takes 12 of the 30 places there are for points; one more is ours, to stop it.
    CHECK_OP(plan.flight.size(), <=, std::size_t{17});
    CHECK(!plan.flight.empty());
    if (plan.flight.empty()) return;
    CHECK_NEAR(Flat(plan.flight.back(), plan.spot), 0.0f, 1.0f);
    CHECK_NEAR(plan.flight.back().z - plan.spot.z, 25.0f, 1.0f);
    const World world = place.Ask();
    Vec3 last = t.doorway;
    for (const Vec3& next : plan.flight) {
        CHECK(world.clear(last, next));
        CHECK_OP(next.x, >=, last.x);  // never back towards the door
        last = next;
    }
    CHECK_OP(FlightSeconds(t.hand, t.doorway, plan.flight), <, t.fuse);
}

}  // namespace

TEST(throwing, stinger_and_gas_go_to_the_middle_when_nobody_is_known) {
    for (const Grenade grenade : {Grenade::Stinger, Grenade::Gas}) {
        const Throw t = Of(grenade, kRoom);
        const Plan plan = Choose(t, kRoom.Ask());
        CheckSound(t, kRoom, plan);
        CHECK(!plan.atSuspects);
        CHECK_NEAR(plan.spot.x, 400.0f, 80.0f);
        CHECK_NEAR(plan.spot.y, 0.0f, 80.0f);
    }
}

TEST(throwing, stinger_and_gas_go_to_the_suspects) {
    for (const Grenade grenade : {Grenade::Stinger, Grenade::Gas}) {
        Throw t = Of(grenade, kRoom);
        t.known = {Seen(650, 200, 3)};
        Plan plan = Choose(t, kRoom.Ask());
        CheckSound(t, kRoom, plan);
        CHECK(plan.atSuspects);
        CHECK_OP(Flat(plan.spot, {650, 200, 0}), <, 60.0f);
        // Only heard: good enough too, for as long as it says anything.
        t.known = {Heard(650, -200, 5)};
        plan = Choose(t, kRoom.Ask());
        CHECK(plan.atSuspects);
        CHECK_OP(Flat(plan.spot, {650, -200, 0}), <, 60.0f);
    }
}

TEST(throwing, too_old_or_in_another_room_is_not_aimed_at) {
    Throw t = Of(Grenade::Stinger, kRoom);
    t.known = {Seen(650, 200, 16)};
    Plan plan = Choose(t, kRoom.Ask());
    CHECK(plan.ours && !plan.atSuspects);
    t.known = {Heard(650, 200, 13)};
    plan = Choose(t, kRoom.Ask());
    CHECK(plan.ours && !plan.atSuspects);
    t.known = {Seen(650, 200, 1)};
    t.known[0].behind = false;
    plan = Choose(t, kRoom.Ask());
    CHECK(plan.ours && !plan.atSuspects);
}

TEST(throwing, goes_where_most_of_them_are) {
    Throw t = Of(Grenade::Gas, kRoom);
    t.known = {Seen(250, -250, 1), Seen(650, 200, 1), Seen(700, 100, 1), Seen(600, 150, 1)};
    const Plan plan = Choose(t, kRoom.Ask());
    CheckSound(t, kRoom, plan);
    CHECK_OP(Flat(plan.spot, {650, 150, 0}), <, 60.0f);
}

TEST(throwing, suspects_right_by_the_door_get_the_games_own) {
    Throw t = Of(Grenade::Stinger, kRoom);
    t.known = {Seen(120, 80, 1)};
    const Plan plan = Choose(t, kRoom.Ask());
    CHECK(!plan.ours);
    CHECK(plan.flight.empty());
}

TEST(throwing, flash_and_ninebang_stay_by_the_door_without_a_look) {
    for (const Grenade grenade : {Grenade::Flash, Grenade::NineBang}) {
        Throw t = Of(grenade, kRoom);
        CHECK(!Choose(t, kRoom.Ask()).ours);
        // Knowing where one suspect is does not say that nobody else is by the door.
        t.known = {Seen(700, 0, 1)};
        Plan plan = Choose(t, kRoom.Ask());
        CHECK(!plan.ours);
        CHECK(plan.door.door == Door::Unknown);
        // Half of it seen is not enough, nor all of it long ago.
        t.known.clear();
        t.looks = {1, 1, 1, 1, -1, -1, -1, -1};
        CHECK(!Choose(t, kRoom.Ask()).ours);
        t.looks.assign(8, 20.0f);
        CHECK(!Choose(t, kRoom.Ask()).ours);
        t.looks.clear();
        CHECK(!Choose(t, kRoom.Ask()).ours);
    }
}

TEST(throwing, flash_and_ninebang_go_deeper_past_a_door_nobody_holds) {
    for (const Grenade grenade : {Grenade::Flash, Grenade::NineBang}) {
        Throw t = Of(grenade, kRoom);
        t.looks.assign(8, 5.0f);
        Plan plan = Choose(t, kRoom.Ask());
        CheckSound(t, kRoom, plan);
        CHECK(plan.door.door == Door::Free);
        CHECK_NEAR(plan.spot.x, 400.0f, 80.0f);
        t.known = {Seen(700, 200, 4)};
        plan = Choose(t, kRoom.Ask());
        CheckSound(t, kRoom, plan);
        CHECK(plan.atSuspects);
    }
}

TEST(throwing, a_held_door_keeps_the_flash_by_it) {
    Throw t = Of(Grenade::Flash, kRoom);
    t.looks.assign(8, 1.0f);
    t.known = {Seen(300, 100, 2)};
    Plan plan = Choose(t, kRoom.Ask());
    CHECK(!plan.ours);
    CHECK(plan.door.door == Door::Held);
    // Far in, but turned to the door; and then turned away from it.
    t.known = {Seen(700, 0, 2)};
    t.known[0].facing = Vec3{-1, 0.2f, 0};
    plan = Choose(t, kRoom.Ask());
    CHECK(!plan.ours);
    CHECK(plan.door.door == Door::Held);
    t.known[0].facing = Vec3{0.2f, 1, 0};
    CHECK(Choose(t, kRoom.Ask()).ours);
    // The one who holds it is no reason to keep a stinger from them.
    t.grenade = Grenade::Stinger;
    t.known[0].facing = Vec3{-1, 0, 0};
    CHECK(Choose(t, kRoom.Ask()).atSuspects);
}

TEST(throwing, one_who_may_have_come_to_the_door_makes_it_doubtful) {
    const Vec3 doorway{0, 0, 110};
    const std::vector<float> seen(8, 5.0f);
    // Heard 7 m in after the last look: they can be by it now. Heard before it: they were not there.
    std::vector<Known> known{Heard(700, 0, 3)};
    CHECK(JudgeDoor(doorway, seen, known).door == Door::Unknown);
    known = {Heard(700, 0, 9)};
    CHECK(JudgeDoor(doorway, seen, known).door == Door::Free);
    // Heard far off just now: cannot be.
    known = {Heard(1500, 0, 1)};
    CHECK(JudgeDoor(doorway, seen, known).door == Door::Free);
    // On this side of the wall, seen: no matter of this door's.
    known = {Seen(100, 400, 1)};
    known[0].behind = false;
    CHECK(JudgeDoor(doorway, seen, known).door == Door::Free);
}

TEST(throwing, tiny_rooms_keep_the_games_own) {
    const Place closet{{{-90, 90, 0, 180}}, {}};
    const Throw t = Of(Grenade::Stinger, closet);
    CHECK(!Choose(t, closet.Ask()).ours);
}

TEST(throwing, long_rooms_only_as_far_as_a_throw_goes) {
    const Place hall{{{-120, 120, 0, 2900}}, {}};
    Throw t = Of(Grenade::Gas, hall);
    CheckSound(t, hall, Choose(t, hall.Ask()));
    CHECK_OP(Choose(t, hall.Ask()).spot.x, >, 800.0f);
    // The suspect at its far end is out of reach: nothing near them, so along the hall.
    t.known = {Seen(2700, 0, 1)};
    const Plan plan = Choose(t, hall.Ask());
    CheckSound(t, hall, plan);
    CHECK(!plan.atSuspects);
}

TEST(throwing, round_the_corner_of_an_l_shaped_room) {
    // Straight in for 4 m, and then a long wing off to one side, where the middle is out of sight.
    const Place bent{{{-150, 150, 0, 400}, {-150, 1500, 380, 800}}, {}};
    Throw t = Of(Grenade::Gas, bent);
    CheckSound(t, bent, Choose(t, bent.Ask()));
    t.known = {Seen(600, 1300, 1)};
    const Plan plan = Choose(t, bent.Ask());
    CheckSound(t, bent, plan);
    CHECK(!plan.atSuspects);
}

TEST(throwing, over_a_table_and_beside_a_cupboard) {
    Place room = kRoom;
    room.things = {{-100, 100, 200, 300, 0, 80}};
    Throw t = Of(Grenade::Stinger, room);
    CheckSound(t, room, Choose(t, room.Ask()));
    // A cupboard right where the middle is, up to the ceiling.
    room.things = {{-100, 100, 330, 480}};
    t = Of(Grenade::Stinger, room);
    const Plan plan = Choose(t, room.Ask());
    CheckSound(t, room, plan);
    CHECK_OP(Flat(plan.spot, {400, 0, 0}), <, 350.0f);
}

TEST(throwing, a_low_ceiling_leaves_the_flat_throw) {
    Place room = kRoom;
    room.floors[0].high = 150;
    const Throw t = Of(Grenade::Stinger, room);
    CheckSound(t, room, Choose(t, room.Ask()));
}

TEST(throwing, nothing_free_beyond_the_door_leaves_it_to_the_game) {
    Place room = kRoom;
    room.things = {{-300, 300, 40, 60}};  // a door leaf, a shelf: whatever stands right there
    const Throw t = Of(Grenade::Stinger, room);
    CHECK(!Choose(t, room.Ask()).ours);
    Throw unknown = Of(Grenade::Stinger, kRoom);
    unknown.room.clear();
    CHECK(!Choose(unknown, kRoom.Ask()).ours);
}

TEST(throwing, not_onto_those_who_are_in_already) {
    Throw t = Of(Grenade::Stinger, kRoom);
    t.friends = {{400, 0, 90}};
    const Plan plan = Choose(t, kRoom.Ask());
    if (plan.ours) CHECK_OP(Flat(plan.spot, {400, 0, 0}), >=, 700.0f);
    // Those stacked up on the thrower's side do not count: deeper is further from them.
    t.friends = {{-60, 80, 90}, {-60, -80, 90}};
    CHECK(Choose(t, kRoom.Ask()).ours);
}

TEST(throwing, lands_before_it_goes_off) {
    Throw t = Of(Grenade::NineBang, kRoom);
    t.looks.assign(8, 1.0f);
    t.fuse = 1;
    CheckSound(t, kRoom, Choose(t, kRoom.Ask()));
    t.fuse = 0.1f;
    CHECK(!Choose(t, kRoom.Ask()).ours);
}

TEST(throwing, other_kinds_are_left_alone) {
    Throw t = Of(Grenade::Other, kRoom);
    t.looks.assign(8, 1.0f);
    t.known = {Seen(650, 200, 1)};
    CHECK(!Choose(t, kRoom.Ask()).ours);
}
