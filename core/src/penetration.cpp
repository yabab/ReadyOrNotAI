// What a bullet gets through, and whether to send one there on the strength of a memory.
// docs/design-tactics.md says what each rule is for.
#include <algorithm>
#include <cmath>

#include "math.h"
#include "neoai/tactics.h"

namespace neoai {
namespace {

// The game's own numbers (docs/stock-ai/tactics.md).
constexpr float kCapacityPerDistance = 0.1f;    // of the ammunition's PenetrationDistance
constexpr float kLeastFactor = 0.1f;            // a round left with less than this is dropped
constexpr float kCapDamage = 5.0f;              // a suspect's round through cover...
constexpr float kCapUpToFactor = 0.9f;          // ...once it has lost this much

float Length(const Vec3& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }

Vec3 Minus(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

// The age of the newest sighting or, for those who trust their ears, sound.
double SinceContact(const CoverFireInput& input) {
    double newest = input.lastSeen;
    if (!input.officer && Practised(FiringSkill(input.shooter))) newest = std::max(newest, input.lastHeard);
    return newest < 0 ? -1.0 : input.now - newest;
}

// The odds of one round at the believed place: the ordinary model against a standing
// silhouette, with the doubt about where they are added to the aim.
float ChanceThrough(const CoverFireInput& input, float distance) {
    ShooterState shooter = input.shooter;
    shooter.extraErrorDegrees = UncertaintyDegrees(input.uncertaintyRadius, distance);
    TargetView target;
    target.distance = distance;
    return TrueHitChance(shooter, target);
}

bool FriendNearLine(const CoverFireInput& input, float distance) {
    const auto& c = GetTuning().cover;
    TargetView target;
    target.distance = distance;
    const float spread = AimErrorDegrees(input.shooter, target) / detail::kDegreesPerRadian;
    const float margin = (input.officer ? c.officerMarginCm : c.friendMarginCm) + distance * std::tan(std::min(spread, 1.0f));
    for (const Vec3& friendAt : input.friends) {
        if (input.officer) {
            if (TooNearForOfficer(input.muzzle, input.aim, c.pastTargetCm, friendAt, margin)) return true;
            continue;
        }
        if (DistanceToLine(input.muzzle, input.aim, c.pastTargetCm, friendAt) <= margin) return true;
    }
    return false;
}

}  // namespace

bool Practised(Skill skill) { return static_cast<int>(skill) >= static_cast<int>(Skill::Trained); }

CoverPath MeasureCover(const Solid* solids, int count, int ammoLevel) {
    CoverPath path;
    for (int i = 0; i < count; ++i) {
        const Solid& solid = solids[i];
        ++path.solids;
        if (!solid.penetrable || ammoLevel < solid.armourLevel) {
            path.stopped = true;
            continue;
        }
        const float density = 0.5f * (std::max(solid.densityIn, 0.0f) + std::max(solid.densityOut, 0.0f));
        path.depth += density * std::max(solid.thicknessCm, 0.0f);
    }
    return path;
}

float CoverFactor(float ammoPenetrationDistance, const CoverPath& path) {
    if (path.stopped) return 0.0f;
    if (path.solids == 0) return 1.0f;
    const float capacity = std::max(kCapacityPerDistance * ammoPenetrationDistance, 1.0f);
    const float factor = detail::Clamp(capacity - path.depth, 0.0f, capacity) / capacity;
    return factor < kLeastFactor ? 0.0f : factor;
}

float CoverDamage(float damage, float factor, bool suspectCap) {
    if (factor <= 0) return 0.0f;
    if (suspectCap && factor <= kCapUpToFactor) damage = std::min(damage, kCapDamage);
    return std::max(damage, 0.0f) * std::min(factor, 1.0f);
}

const char* CoverFireName(CoverFire kind) {
    switch (kind) {
        case CoverFire::Aimed: return "aimed";
        case CoverFire::Suppress: return "suppress";
        case CoverFire::Spray: return "spray";
        default: return "none";
    }
}

CoverSpot WhereToFire(const Contact& contact, bool otherFloor, bool seenOtherFloor, double now) {
    const auto& m = GetTuning().memory;
    CoverSpot spot;
    const bool worth = !contact.byEar || (contact.placed && !otherFloor &&
                                          contact.uncertaintyRadius <= GetTuning().cover.followUncertaintyCm);
    if (worth || contact.lastSeen < 0) {
        spot.at = contact.believedLocation;
        spot.uncertaintyRadius = contact.uncertaintyRadius;
        spot.lastHeard = contact.lastPlaced;
        spot.byEar = contact.byEar;
        spot.placed = contact.placed;
        spot.otherFloor = otherFloor;
        return spot;
    }
    spot.at = contact.seenLocation;
    spot.uncertaintyRadius =
        std::min(m.sightRadius + m.uncertaintyGrowth * static_cast<float>(std::max(now - contact.lastSeen, 0.0)),
                 std::max(m.maxUncertainty, m.sightRadius));
    spot.otherFloor = seenOtherFloor;
    return spot;
}

float CoverAimHeight(bool byEar, float at, std::optional<float> floor, float shooterFloor) {
    if (!byEar) return at + kChestAboveMiddle;
    return floor.value_or(shooterFloor) + kChestAboveFloor;
}

bool CoverFireDue(const CoverFireInput& input) {
    const auto& c = GetTuning().cover;
    const Skill skill = FiringSkill(input.shooter);
    if (input.visibleNow || input.shooter.roundsInMagazine <= 0) return false;
    if (input.now - input.lastString < c.gapSeconds) return false;
    const float window = c.window[detail::Index(skill)];
    // Seen a moment ago is reason enough to shoot at where that was. Once a sound has moved them
    // from there it has to be a near one: anywhere else it is a floor, a ceiling or a far wall
    // that gets the rounds.
    const bool near = !input.byEar || (input.placed && !input.otherFloor);
    const bool followed = near && (!input.byEar || input.uncertaintyRadius <= c.followUncertaintyCm);
    const bool seen = followed && input.lastSeen >= 0 && input.now - input.lastSeen <= window;
    // It takes judgement, and an officer answers for every round.
    if (input.officer) return seen && Practised(skill);
    const bool heard = Practised(skill) && input.lastHeard >= 0 && input.now - input.lastHeard <= window &&
                       input.uncertaintyRadius <= c.heardUncertaintyCm && near;
    if (!seen && !heard) return false;
    // The untrained only do this when they have lost their head.
    return skill != Skill::Untrained || FiringStress(input.shooter) > c.sprayStress;
}

bool MayFireAtDoor(const Heard& kick, double age) {
    return kick.placed && age >= 0 && age <= GetTuning().cover.kickedDoorSeconds;
}

bool MayFireThroughWalls(bool bySound, Skill skill, int walls, int floors) {
    return floors <= 0 && (walls <= 1 || (!bySound && skill != Skill::Untrained));
}

CoverFireDecision DecideCoverFire(const CoverFireInput& input) {
    const auto& c = GetTuning().cover;
    const Skill skill = FiringSkill(input.shooter);
    const bool practised = Practised(skill);
    CoverFireDecision out;
    auto no = [&](const char* why) {
        out.reason = why;
        return out;
    };
    if (!CoverFireDue(input)) return no("no fresh contact");
    if (input.floorsBetween > 0) return no("a floor or a ceiling in between");
    if (!MayFireThroughWalls(input.byEar, skill, input.wallsBetween, input.floorsBetween)) {
        return no(input.byEar ? "too many walls to shoot at a sound" : "too many walls to shoot in a panic");
    }
    // Nothing between and nobody to be seen there: they have gone.
    if (input.path.solids == 0 && !input.path.stopped) return no("nothing in the way");

    const float distance = std::max(Length(Minus(input.aim, input.muzzle)), 50.0f);
    out.factor = practised ? CoverFactor(input.ammoPenetrationDistance, input.path) : 1.0f;
    if (out.factor <= 0) return no("cannot get through");
    if (practised && FriendNearLine(input, distance)) return no("a friend near the line");

    const int loaded = input.shooter.roundsInMagazine;
    if (skill == Skill::Untrained) {
        out.kind = CoverFire::Spray;
        out.rounds = std::min(static_cast<int>(c.sprayRounds), loaded);
        out.reason = "panicking";
        if (out.rounds <= 0) out.kind = CoverFire::None;
        return out;
    }
    const int reserve = static_cast<int>(std::ceil(c.reserveShare * input.shooter.weapon.magazineCapacity));
    const int spare = loaded - reserve;
    if (spare <= 0) return no("keeping rounds back");

    out.chance = ChanceThrough(input, distance);
    const float through = CoverDamage(input.damage, out.factor, input.suspectCap);
    out.value = input.damage > 0 ? out.chance * through / input.damage : 0.0f;
    if (out.value >= c.killValue) {
        out.rounds = std::min(static_cast<int>(c.killRounds), spare);
        out.kind = out.rounds > 0 ? CoverFire::Aimed : CoverFire::None;
        out.reason = "worth a hit";
        return out;
    }
    if (input.officer) return no("not worth the rounds");  // never to keep heads down
    const double age = SinceContact(input);
    if (practised && age >= 0 && age <= c.suppressAge && input.shooter.spareMagazines >= 1 &&
        input.now - input.lastString >= c.suppressInterval) {
        out.rounds = std::min(static_cast<int>(c.suppressRounds), spare);
        out.kind = out.rounds > 0 ? CoverFire::Suppress : CoverFire::None;
        out.reason = "keeping their head down";
        return out;
    }
    return no("not worth the rounds");
}

bool BreaksOffToFire(Skill skill, bool givingGround, std::uint64_t seed) {
    const float chance = GetTuning().cover.breakOff[detail::Index(skill)] * (givingGround ? 0.5f : 1.0f);
    return detail::Uniform(seed, 11) < chance;
}

Vec3 CoverAimPoint(const Vec3& believed, float uncertaintyRadius, std::uint64_t seed) {
    const float radius = std::max(uncertaintyRadius, 0.0f) * std::sqrt(detail::Uniform(seed, 1));
    const float angle = 6.28318531f * detail::Uniform(seed, 2);
    return {believed.x + radius * std::cos(angle), believed.y + radius * std::sin(angle), believed.z};
}

float UncertaintyDegrees(float uncertaintyRadius, float distance) {
    return std::atan(std::max(uncertaintyRadius, 0.0f) / (2.0f * std::max(distance, 1.0f))) *
           detail::kDegreesPerRadian;
}

float DistanceToLine(const Vec3& from, const Vec3& to, float past, const Vec3& point) {
    const Vec3 along = Minus(to, from);
    const float length = Length(along);
    if (length < 1.0f) return Length(Minus(point, from));
    const Vec3 unit{along.x / length, along.y / length, along.z / length};
    const Vec3 offset = Minus(point, from);
    const float t = detail::Clamp(offset.x * unit.x + offset.y * unit.y + offset.z * unit.z, 0.0f,
                                  length + std::max(past, 0.0f));
    return Length({offset.x - unit.x * t, offset.y - unit.y * t, offset.z - unit.z * t});
}

bool TooNearForOfficer(const Vec3& from, const Vec3& to, float past, const Vec3& point, float margin) {
    constexpr float kFullAt = 200.0f, kLeastShare = 0.4f;
    const Vec3 along = Minus(to, from), offset = Minus(point, from);
    const float length = Length(along);
    if (length < 1.0f) return Length(offset) < margin;
    const float ahead = (offset.x * along.x + offset.y * along.y + offset.z * along.z) / length;
    if (ahead <= 0) return false;
    return DistanceToLine(from, to, past, point) < margin * detail::Clamp(ahead / kFullAt, kLeastShare, 1.0f);
}

}  // namespace neoai
