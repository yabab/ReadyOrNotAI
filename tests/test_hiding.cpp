#include <algorithm>

#include "harness.h"
#include "neoai/hiding.h"
#include "neoai/tuning.h"

using namespace neoai;

namespace {

// In a spot for half a minute, with an officer heard a moment ago.
HidingInput Hidden(bool door) {
    HidingInput in;
    in.door = door;
    in.hidden = 30;
    in.sinceNoise = 1;
    in.times = {90, 20};
    return in;
}

}  // namespace

TEST(hiding, behind_a_closed_door_nothing_but_time_brings_them_out) {
    HidingInput closet = Hidden(true);
    CHECK(Leaves(closet) == ComesOut::No);
    closet.gunOnThem = true;  // at the door they are behind
    CHECK(Leaves(closet) == ComesOut::No);
}

TEST(hiding, looked_at_with_the_door_open_they_always_come_out) {
    HidingInput closet = Hidden(true);
    closet.seen = true;
    CHECK(Leaves(closet) == ComesOut::Found);
    closet.hidden = 0.1f;
    CHECK(Leaves(closet) == ComesOut::Found);
}

TEST(hiding, with_no_door_a_look_or_a_gun_will_do) {
    HidingInput bed = Hidden(false);
    CHECK(Leaves(bed) == ComesOut::No);
    bed.seen = true;
    CHECK(Leaves(bed) == ComesOut::Found);
    bed.seen = false;
    bed.gunOnThem = true;
    CHECK(Leaves(bed) == ComesOut::Found);
}

TEST(hiding, it_does_not_last_for_ever) {
    for (const bool door : {true, false}) {
        HidingInput in = Hidden(door);
        in.hidden = 90;
        CHECK(Leaves(in) == ComesOut::HadEnough);
        in = Hidden(door);
        in.sinceNoise = 19;
        CHECK(Leaves(in) == ComesOut::No);
        in.sinceNoise = 20;
        CHECK(Leaves(in) == ComesOut::Quiet);
    }
}

TEST(hiding, everyone_draws_their_own_times) {
    const auto& h = GetTuning().hiding;
    float least = 1e9f, most = 0;
    for (std::uint64_t seed = 0; seed < 2000; ++seed) {
        const HidingTimes t = DrawHiding(seed), again = DrawHiding(seed);
        CHECK(t.stay == again.stay && t.quiet == again.quiet);
        CHECK_OP(t.stay, >=, h.staySeconds[0]);
        CHECK_OP(t.stay, <=, h.staySeconds[1]);
        CHECK_OP(t.quiet, >=, h.quietSeconds[0]);
        CHECK_OP(t.quiet, <=, h.quietSeconds[1]);
        least = std::min(least, t.stay);
        most = std::max(most, t.stay);
    }
    CHECK_OP(most - least, >, 0.9f * (h.staySeconds[1] - h.staySeconds[0]));
}

TEST(hiding, the_nearest_spot_out_of_sight_is_taken) {
    SpotInput near;
    near.walk = 400;
    near.toDanger = near.closest = 1500;
    SpotInput far = near;
    far.walk = 2400;
    CHECK_OP(SpotWorth(near), >, SpotWorth(far));
    CHECK_OP(SpotWorth(far), >=, 0.0f);
    far.walk = 2600;  // further than they will go
    CHECK_OP(SpotWorth(far), <, 0.0f);
    SpotInput seen = near;
    seen.inSight = true;
    CHECK_OP(SpotWorth(seen), <, 0.0f);
    SpotInput past = near;
    past.closest = 300;  // right by whoever yelled
    CHECK_OP(SpotWorth(past), <, 0.0f);
    SpotInput none = near;
    none.walk = -1;
    CHECK_OP(SpotWorth(none), <, 0.0f);
}
