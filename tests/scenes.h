// Weapons, shooters and targets shared by the aim model tests.
#pragma once

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

#include "harness.h"

namespace scenes {

using namespace neoai;

constexpr float kDegrees = 57.29578f;

// The carbine everything is compared to, as the game might describe it.
inline WeaponData Carbine() {
    WeaponData d;
    d.itemWeight = 3.5f;
    d.reachCm = 55;
    d.inertiaDragAimRotation = 1.0f;
    d.inertiaDragStrafeRotation = 0.4f;
    d.secondsPerShot = 0.08f;
    d.magazineCapacity = 30;
    d.spreadPattern = {0.6f, 0.6f};
    d.velocitySpreadMultiplier = 0.01f;  // the game's default
    d.spreadRead = true;
    d.adsSpreadMultiplier = 0.4f;
    d.recoilPattern = {{0.3f, 0.8f}, {-0.3f, 0.8f}, {0.3f, 0.8f}};
    d.fireModes = kSingleFire | kBurstFire | kAutoFire;
    d.burstCount = 3;
    return d;
}

inline WeaponData Pistol() {
    WeaponData d = Carbine();
    d.itemWeight = 0.9f;
    d.reachCm = 18;
    d.inertiaDragAimRotation = 0.6f;
    d.inertiaDragStrafeRotation = 0.4f;
    d.secondsPerShot = 0.12f;
    d.magazineCapacity = 17;
    d.spreadPattern = {1.0f, 1.0f};
    d.recoilPattern = {{0.5f, 1.6f}};
    d.fireModes = kSingleFire;
    return d;
}

inline WeaponData MachineGun() {
    WeaponData d = Carbine();
    d.itemWeight = 8.0f;
    d.reachCm = 75;
    d.inertiaDragAimRotation = 1.6f;
    d.inertiaDragStrafeRotation = 0.8f;
    d.magazineCapacity = 100;
    d.fireModes = kAutoFire;
    return d;
}

inline ShooterState Shooter(const WeaponData& weapon, Skill skill = Skill::Trained, bool ads = true,
                            float seconds = 3.0f) {
    ShooterState s;
    s.weapon = BuildWeaponProfile(weapon, WeaponProfile{});
    s.skill = skill;
    s.aimingDownSights = ads;
    s.secondsOnTarget = seconds;
    s.roundsInMagazine = s.weapon.magazineCapacity;
    return s;
}

// A target shown part by part; `visible` of each listed part is in sight.
inline TargetView Parts(float metres, std::initializer_list<BodyPart> parts, float visible = 1.0f) {
    TargetView t;
    t.distance = metres * 100;
    t.body.measured = true;
    for (const BodyPart part : parts) t.body[part].visible = visible;
    return t;
}

inline TargetView WholeBody(float metres) {
    return Parts(metres, {BodyPart::Head, BodyPart::Torso, BodyPart::Pelvis, BodyPart::LeftArm,
                          BodyPart::RightArm, BodyPart::LeftLeg, BodyPart::RightLeg});
}

// The rectangles of a standing, unmeasured target in degrees, worked out here
// independently of the library so that sampled shots can check its arithmetic.
struct Box {
    float x, y, halfWidth, halfHeight;
    bool Holds(float px, float py) const {
        return std::fabs(px - x) <= halfWidth && std::fabs(py - y) <= halfHeight;
    }
};
inline std::vector<Box> Boxes(const TargetView& t) {
    const Tuning::Body& b = GetTuning().body;
    const PartSpec specs[kBodyParts] = {b.head, b.torso, b.pelvis, b.arm, b.arm, b.leg, b.leg};
    const float side[kBodyParts] = {0, 0, 0, 1, -1, 1, -1};
    auto angle = [&](float cm) { return std::atan(cm / t.distance) * kDegrees; };
    std::vector<Box> out;
    for (int i = 0; i < kBodyParts; ++i) {
        const PartView& view = t.body.parts[static_cast<std::size_t>(i)];
        if (view.visible <= 0) continue;
        const float scale = std::sqrt(view.visible);
        const float right = view.placed ? view.right : side[i] * specs[i][3];
        const float up = view.placed ? view.up : specs[i][2];
        out.push_back({angle(right), angle(up), angle(specs[i][0] * scale / 2), angle(specs[i][1] * scale / 2)});
    }
    return out;
}

inline bool AnyHolds(const std::vector<Box>& boxes, float x, float y) {
    return std::any_of(boxes.begin(), boxes.end(), [&](const Box& box) { return box.Holds(x, y); });
}

}  // namespace scenes
