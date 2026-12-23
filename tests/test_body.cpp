// Seeing part of a body: where to point, and the odds from the parts' real sizes.
#include <array>

#include "scenes.h"

using namespace neoai;
using namespace scenes;

namespace {

ShooterState Rifleman(float seconds = 3) { return Shooter(Carbine(), Skill::Trained, true, seconds); }

// An even draw from [-1, 1].
float Even(std::uint64_t& seed) {
    return static_cast<float>(MixSeed(seed++, 6) >> 40) / 8388608.0f - 1.0f;
}

// Share of sampled shots, aimed as SolveAim says, that land on any visible part.
float Simulate(const ShooterState& s, const TargetView& t, int shots) {
    const AimSolution aim = SolveAim(s, t);
    const std::vector<Box> boxes = Boxes(t);
    const int pellets = s.weapon.pelletsPerShot;
    const WeaponHandling& h = s.weapon.handling;
    int hits = 0;
    std::uint64_t seed = 1;
    for (int shot = 0; shot < shots; ++shot) {
        bool hit = false;
        if (pellets == 1) {
            const AimOffset off = SampleStringShot(s, t, 0, MixSeed(seed++, 5));
            hit = AnyHolds(boxes, aim.yawDegrees + off.yawDegrees, aim.pitchDegrees + off.pitchDegrees);
        } else {
            // The game's part: every pellet draws the weapon's and the ammunition's spread.
            const AimOffset off = SampleAddedError(s, t, 0, MixSeed(seed++, 5));
            for (int pellet = 0; pellet < pellets && !hit; ++pellet) {
                const float x = Even(seed) * h.spreadYawDegrees + Even(seed) * h.ammoYawDegrees;
                const float y = Even(seed) * h.spreadPitchDegrees + Even(seed) * h.ammoPitchDegrees;
                hit = AnyHolds(boxes, aim.yawDegrees + off.yawDegrees + x,
                               aim.pitchDegrees + off.pitchDegrees + y);
            }
        }
        hits += hit;
    }
    return static_cast<float>(hits) / static_cast<float>(shots);
}

}  // namespace

TEST(body, a_head_over_cover_is_aimed_at_and_sized_as_a_head) {
    const TargetView head = Parts(10, {BodyPart::Head});
    ShooterState s = Rifleman();
    // Hands only, so that the error is a plain bell curve and the sum can be done here.
    s.weapon.handling.spreadYawDegrees = s.weapon.handling.spreadPitchDegrees = 0;
    const AimSolution aim = SolveAim(s, head);
    CHECK_OP(aim.part, ==, static_cast<int>(BodyPart::Head));
    CHECK_NEAR(aim.up, GetTuning().body.head[2], 0.5);
    CHECK_NEAR(aim.right, 0, 0.5);

    // Exactly the head's [body] rectangle 10 m away, aimed at its middle.
    const double sigma = AimErrorDegrees(s, head);
    auto side = [&](float cm) { return std::erf(std::atan(cm / 2 / 1000.0) * 180 / 3.14159265 / (sigma * std::sqrt(2.0))); };
    CHECK_NEAR(aim.hitChance, side(GetTuning().body.head[0]) * side(GetTuning().body.head[1]), 2e-3);
    CHECK_OP(aim.hitChance, ==, TrueHitChance(s, head));

    CHECK_OP(TrueHitChance(s, head), <, TrueHitChance(s, WholeBody(10)) - 0.2f);
    // The same share of a body-shaped blob would have been an easier, different shot.
    TargetView blob;
    blob.distance = 1000;
    blob.visibleFraction = VisibleShare(head);
    CHECK_OP(blob.visibleFraction, <, 0.1f);
    CHECK(TrueHitChance(s, blob) != TrueHitChance(s, head));
}

TEST(body, every_part_seen_adds_to_the_odds) {
    const ShooterState s = Shooter(Carbine(), Skill::Trained, false, 0.3f);
    constexpr std::array<BodyPart, 7> kParts{BodyPart::Head,    BodyPart::LeftArm, BodyPart::RightArm,
                                             BodyPart::LeftLeg, BodyPart::Pelvis,  BodyPart::RightLeg,
                                             BodyPart::Torso};
    TargetView t = Parts(15, {});
    CHECK_OP(TrueHitChance(s, t), ==, 0.0f);
    float previous = 0;
    float share = 0;
    for (const BodyPart part : kParts) {
        for (int i = 1; i <= 4; ++i) {
            t.body[part].visible = i / 4.0f;
            const float chance = TrueHitChance(s, t);
            CHECK_OP(chance, >=, previous - 1e-4f);
            CHECK_OP(VisibleShare(t), >, share);
            previous = chance;
            share = VisibleShare(t);
        }
    }
    CHECK_NEAR(share, 1.0, 1e-5);
}

TEST(body, odds_fall_with_distance_whatever_is_showing) {
    const std::vector<std::vector<BodyPart>> kViews{
        {BodyPart::Head},
        {BodyPart::Torso},
        {BodyPart::LeftLeg},
        {BodyPart::Head, BodyPart::RightArm},
        {BodyPart::LeftLeg, BodyPart::RightLeg},
        {BodyPart::Head, BodyPart::Torso, BodyPart::LeftArm, BodyPart::RightArm}};
    for (const auto& parts : kViews) {
        for (const float across : {0.0f, 250.0f}) {
            for (const float visible : {0.3f, 1.0f}) {
                float previous = 1, first = 0;
                for (int i = 0; i <= 60; ++i) {
                    TargetView t = Parts(1.0f + i, {}, 0);
                    for (const BodyPart part : parts) t.body[part].visible = visible;
                    t.speedAcross = across;
                    const float chance = TrueHitChance(Shooter(Carbine(), Skill::Trained, false), t);
                    CHECK_OP(chance, <=, previous + 2e-3f);
                    previous = chance;
                    if (i == 0) first = chance;
                }
                CHECK_OP(previous, <, first);
            }
        }
    }
}

TEST(body, the_aim_point_is_always_on_something_visible) {
    for (unsigned mask = 1; mask < 128; ++mask) {
        TargetView t = Parts(12, {});
        for (int i = 0; i < kBodyParts; ++i) t.body.parts[static_cast<std::size_t>(i)].visible = (mask >> i) & 1 ? 0.6f : 0.0f;
        const AimSolution aim = SolveAim(Shooter(Carbine(), Skill::Amateur, false, 0.2f), t);
        CHECK(AnyHolds(Boxes(t), aim.yawDegrees, aim.pitchDegrees));
        CHECK(aim.part >= 0 && t.body.parts[static_cast<std::size_t>(aim.part)].visible > 0);
    }
}

TEST(body, centre_mass_is_preferred_when_it_can_be_had) {
    const AimSolution aim = SolveAim(Rifleman(), WholeBody(20));
    CHECK(aim.part == static_cast<int>(BodyPart::Torso) || aim.part == static_cast<int>(BodyPart::Pelvis));
    CHECK_OP(std::fabs(aim.right), <, 5.0f);
    CHECK_OP(aim.up, <, 10.0f);
}

TEST(body, measured_positions_move_the_aim_point) {
    TargetView t = Parts(10, {BodyPart::Head});
    t.body[BodyPart::Head].placed = true;
    t.body[BodyPart::Head].right = 30;  // peering round a frame
    t.body[BodyPart::Head].up = 12;
    const AimSolution aim = SolveAim(Rifleman(), t);
    CHECK_NEAR(aim.right, 30, 0.2);
    CHECK_NEAR(aim.up, 12, 0.2);
    CHECK_NEAR(aim.yawDegrees, std::atan(30.0 / 1000) * 57.29578, 1e-3);
    CHECK_NEAR(aim.hitChance, TrueHitChance(Rifleman(), Parts(10, {BodyPart::Head})), 2e-3);
}

TEST(body, overlapping_parts_are_not_counted_twice) {
    TargetView one = Parts(15, {BodyPart::Torso});
    TargetView two = Parts(15, {BodyPart::Torso, BodyPart::Pelvis});
    // Put the pelvis wholly inside the torso: nothing more to hit.
    two.body[BodyPart::Pelvis].placed = true;
    two.body[BodyPart::Pelvis].visible = 0.5f;
    const ShooterState s = Shooter(Carbine(), Skill::Trained, false, 0.3f);
    CHECK_NEAR(TrueHitChance(s, two), TrueHitChance(s, one), 2e-3);
}

TEST(body, a_target_side_on_or_crouched_is_smaller) {
    TargetView front = WholeBody(30), side = front;
    side.facingDegrees = 90;
    CHECK_OP(TrueHitChance(Rifleman(), side), <, TrueHitChance(Rifleman(), front) - 0.02f);
    TargetView crouched = front;
    crouched.stance = Stance::Crouched;
    CHECK_OP(TrueHitChance(Rifleman(), crouched), <, TrueHitChance(Rifleman(), front));
}

// The default part sizes against what a bullet can strike on the game's own characters:
// traced grids over wholly visible targets (scripts/tests/silhouette.ps1), with the parts
// where the mod's samples put them.
TEST(body, the_default_sizes_cover_what_the_games_bodies_do) {
    struct Measured {
        Stance stance;
        float facing, area;  // cm2
        float at[kBodyParts][2];
    };
    const Measured kMeasured[] = {
        {Stance::Standing, 0, 5670, {{-3, 34}, {1, -11}, {3, -38}, {4, 10}, {-20, 5}, {14, -83}, {-11, -86}}},
        {Stance::Standing, 90, 5180, {{-6, 30}, {1, -9}, {3, -32}, {-19, -1}, {-4, 2}, {-12, -72}, {1, -74}}},
        {Stance::Crouched, 0, 5080, {{-3, 32}, {1, -10}, {3, -37}, {2, 7}, {-21, 1}, {16, -66}, {-14, -72}}},
        {Stance::Crouched, 90, 5190, {{-11, 33}, {3, -10}, {8, -37}, {-26, 3}, {-2, 3}, {-9, -74}, {9, -79}}},
    };
    for (const Measured& m : kMeasured) {
        TargetView t = WholeBody(10);
        t.stance = m.stance;
        t.facingDegrees = m.facing;
        for (int i = 0; i < kBodyParts; ++i) {
            PartView& part = t.body.parts[static_cast<std::size_t>(i)];
            part.placed = true;
            part.right = m.at[i][0];
            part.up = m.at[i][1];
        }
        // Cells of 2 x 2 cm at 10 m.
        float area = 0;
        for (int x = -60; x <= 60; x += 2) {
            for (int z = -150; z <= 70; z += 2) {
                const AimOffset at{std::atan(x / 1000.0f) * 57.29578f, std::atan(z / 1000.0f) * 57.29578f};
                if (SilhouetteHit(t, at) >= 0) area += 4;
            }
        }
        CHECK_NEAR(area / m.area, 1.0, 0.09);
    }
}

TEST(body, the_formula_matches_sampled_shots) {
    TargetView cover = Parts(8, {BodyPart::Head, BodyPart::RightArm}, 0.7f);
    TargetView low = Parts(14, {BodyPart::LeftLeg, BodyPart::RightLeg, BodyPart::Pelvis});
    for (const TargetView& t : {cover, low, WholeBody(20)}) {
        const ShooterState s = Shooter(Carbine(), Skill::Amateur, false, 0.5f);
        CHECK_NEAR(Simulate(s, t, 40000), TrueHitChance(s, t), 0.012);
    }
}

TEST(body, the_shotgun_formula_matches_sampled_pellets) {
    WeaponData d = Carbine();
    d.projectiles = 9;
    d.fireModes = kSingleFire;
    d.spreadPattern = {0.5f, 0.5f};
    d.ammoSpread = {2.5f, 2.5f};
    const ShooterState s = Shooter(d, Skill::Amateur, false, 0.5f);
    for (const TargetView& t : {Parts(7, {BodyPart::Head, BodyPart::RightArm}), WholeBody(20)}) {
        CHECK_NEAR(Simulate(s, t, 30000), TrueHitChance(s, t), 0.012);
    }
}

TEST(body, a_ray_is_told_which_part_it_passes_through) {
    const TargetView t = Parts(10, {BodyPart::Head, BodyPart::Torso});
    const Tuning::Body& b = GetTuning().body;
    auto angle = [&](float cm) { return std::atan(cm / t.distance) * scenes::kDegrees; };
    const AimOffset head{0, angle(b.head[2])}, torso{0, angle(b.torso[2])};
    CHECK_OP(SilhouetteHit(t, head), ==, static_cast<int>(BodyPart::Head));
    CHECK_OP(SilhouetteHit(t, torso), ==, static_cast<int>(BodyPart::Torso));
    CHECK_OP(SilhouetteHit(t, {angle(80), 0}), ==, -1);
    CHECK_OP(SilhouetteHit(t, {0, angle(-70)}), ==, -1);  // the legs are not in sight
    TargetView plain;
    plain.distance = 1000;
    CHECK_OP(SilhouetteHit(plain, {0, 0}), ==, kBodyParts);
}
