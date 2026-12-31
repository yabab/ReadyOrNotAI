#include "harness.h"

#include <neoai/lights.h>

using namespace neoai::lights;

namespace {

// The game's units, in the order it lists what is on them: the PEQ-15 and the MAWL have both
// lasers, the visible one first; the pistol's infrared pointer has that alone.
std::vector<Emitter> Peq(bool visible, bool infrared) {
    return {{Kind::Laser, visible}, {Kind::InfraredLaser, infrared}};
}
std::vector<Emitter> Pointer(bool on) { return {{Kind::Laser, on}}; }
std::vector<Emitter> InfraredPointer(bool on) { return {{Kind::InfraredLaser, on}}; }
std::vector<Emitter> Torch(bool on) { return {{Kind::Light, on}}; }

std::vector<Emitter> After(const std::vector<Emitter>& leader, std::vector<Emitter> officer) {
    for (const Switch& s : Follow(leader, officer)) officer[s.emitter].on = s.on;
    return officer;
}

bool Same(const std::vector<Emitter>& a, const std::vector<Emitter>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].kind != b[i].kind || a[i].on != b[i].on) return false;
    }
    return true;
}

}  // namespace

// The bug: the game asked for a gun's first laser, which here is the visible one, and it is off.
TEST(lights, the_infrared_laser_of_a_unit_with_two_is_followed) {
    CHECK(Same(After(Peq(false, true), Peq(false, false)), Peq(false, true)));
    CHECK(Same(After(Peq(false, false), Peq(false, true)), Peq(false, false)));
}

TEST(lights, going_from_one_laser_to_the_other_leaves_one_on) {
    CHECK(Same(After(Peq(false, true), Peq(true, false)), Peq(false, true)));
    CHECK(Same(After(Peq(true, false), Peq(false, true)), Peq(true, false)));
}

// The other half of it: the first laser of the leader's pistol is infrared, the first of the
// officer's rifle is not, and the game had them light up the visible one.
TEST(lights, an_infrared_laser_never_brings_out_a_visible_one) {
    CHECK(Same(After(InfraredPointer(true), Peq(false, false)), Peq(false, true)));
    CHECK(Same(After(InfraredPointer(true), Pointer(false)), Pointer(false)));
    CHECK(Same(After(InfraredPointer(true), Pointer(true)), Pointer(false)));
    CHECK(Same(After(Peq(false, true), Pointer(true)), Pointer(false)));
}

TEST(lights, visible_lasers_and_lights_go_as_they_did) {
    CHECK(Same(After(Pointer(true), Pointer(false)), Pointer(true)));
    CHECK(Same(After(Pointer(false), Pointer(true)), Pointer(false)));
    CHECK(Same(After(Peq(true, false), Pointer(false)), Pointer(true)));
    CHECK(Same(After(Torch(true), Torch(false)), Torch(true)));
    CHECK(Same(After(Torch(false), Torch(true)), Torch(false)));
}

TEST(lights, a_gun_without_one_says_nothing_about_it) {
    CHECK(Follow(Torch(true), Peq(true, false)).empty());
    CHECK(Follow(Torch(false), Peq(false, true)).empty());
    CHECK(Follow(Peq(false, true), Torch(true)).empty());
    CHECK(Follow({}, {{Kind::Light, true}, {Kind::Laser, true}, {Kind::InfraredLaser, true}}).empty());
    CHECK(Follow(Peq(true, true), {}).empty());
}

TEST(lights, light_and_infrared_laser_together) {
    const std::vector<Emitter> both = {{Kind::Light, true}, {Kind::Laser, false}, {Kind::InfraredLaser, true}};
    const std::vector<Emitter> none = {{Kind::Laser, false}, {Kind::InfraredLaser, false}, {Kind::Light, false}};
    CHECK(Same(After(both, none), {{Kind::Laser, false}, {Kind::InfraredLaser, true}, {Kind::Light, true}}));
}

TEST(lights, of_two_lights_the_officer_uses_one_whichever_the_leader_uses) {
    const std::vector<Emitter> second = {{Kind::Light, false}, {Kind::Light, true}};
    const std::vector<Emitter> off = {{Kind::Light, false}, {Kind::Light, false}};
    const std::vector<Emitter> first = {{Kind::Light, true}, {Kind::Light, false}};
    CHECK(Same(After(second, off), first));
}

TEST(lights, nothing_is_switched_that_is_already_right) {
    CHECK(Follow(Peq(false, true), Peq(false, true)).empty());
    CHECK(Follow(Torch(false), Torch(false)).empty());
}

// Every gun a leader can have against every gun an officer can have, on and off: only what is on
// the officer's gun is ever switched, by the leader's of the same kind, and nothing is added.
TEST(lights, an_officer_is_never_given_what_is_not_on_their_gun) {
    constexpr Kind kKinds[] = {Kind::Light, Kind::Laser, Kind::InfraredLaser};
    // Three bits for which kinds the gun has, three for which of them are on.
    const auto gun = [&](int bits) {
        std::vector<Emitter> out;
        for (int k = 0; k < 3; ++k) {
            if (bits >> k & 1) out.push_back({kKinds[k], (bits >> (3 + k) & 1) != 0});
        }
        return out;
    };
    for (int l = 0; l < 64; ++l) {
        for (int o = 0; o < 64; ++o) {
            const std::vector<Emitter> leader = gun(l), officer = gun(o);
            for (const Switch& s : Follow(leader, officer)) {
                CHECK(s.emitter < officer.size());
                if (s.emitter >= officer.size() || !s.on) continue;
                bool shown = false;
                for (const Emitter& e : leader) shown = shown || (e.kind == officer[s.emitter].kind && e.on);
                CHECK(shown);
            }
        }
    }
}
