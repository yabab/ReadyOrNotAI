// Whether to push, hold or give ground, how to take a door, when to throw and whom to stay
// with. docs/design-tactics.md says what each rule is for.
#include <algorithm>
#include <cmath>

#include "math.h"
#include "neoai/tactics.h"

namespace neoai {
namespace {

// Independent draws from one seed.
constexpr std::uint64_t kTemperament = 3, kRound = 7, kThrow = 11, kScatterRadius = 13, kScatterAngle = 17;

// A posture that was committed to but can no longer be carried out.
bool Possible(Posture posture, const PostureInput& input) {
    switch (posture) {
        case Posture::Follow: return input.buddy;
        case Posture::Flank: return input.flankRoute;
        case Posture::FallBack: return input.fartherRoom;
        default: return true;
    }
}

}  // namespace

const char* PostureName(Posture posture) {
    switch (posture) {
        case Posture::Hold: return "hold";
        case Posture::Advance: return "advance";
        case Posture::Flank: return "flank";
        case Posture::FallBack: return "fall back";
        case Posture::Follow: return "follow";
        default: return "stock";
    }
}

float Drive(const PostureInput& input) {
    const auto& m = GetTuning().maneuver;
    const auto skill = detail::Index(input.skill);
    float drive = m.driveBase[skill] +
                  m.driveJitter[skill] * (2.0f * detail::Uniform(input.seed, kTemperament) - 1.0f);
    drive += m.moraleWeight * (detail::Clamp01(input.morale) - 0.5f);
    drive -= m.stressWeight * detail::Clamp01(input.stress);
    drive -= m.suppressionWeight * detail::Clamp01(input.suppression);
    drive -= m.injuryWeight * (1.0f - detail::Clamp01(input.health));
    drive += m.friendWeight * static_cast<float>(std::clamp(input.friendsSeen, 0, 3));
    drive -= m.outnumberedWeight * static_cast<float>(std::max(input.threats - 1 - input.friendsSeen, 0));
    if (input.ammoFraction < m.lowAmmoShare) drive -= m.lowAmmoWeight;
    if (!input.firearm && input.enemyDistance > m.unarmedFarCm) drive -= m.unarmedWeight;
    return drive;
}

PostureDecision DecidePosture(const PostureInput& input, PostureState& state, double now) {
    const auto& m = GetTuning().maneuver;
    const auto skill = detail::Index(input.skill);
    const bool practised = Practised(input.skill);
    PostureDecision out;
    out.drive = Drive(input);
    if (input.interrupted || input.shotThroughCover) state.until = -100;
    if (now < state.until && Possible(state.posture, input)) {
        out.posture = state.posture;
        out.reason = "committed";
        return out;
    }

    Posture next = Posture::Stock;
    const char* why = "nothing known";
    if (input.contactAge < 0 || input.contactAge > m.contactAge[skill]) {
        if (practised && input.buddy) {
            next = Posture::Follow;
            why = "staying together";
        }
    } else if (out.drive >= m.advanceDrive) {
        const bool round = practised && input.flankRoute &&
                           (input.suppression > m.flankSuppression || input.enemyWatchingWay ||
                            detail::Uniform(input.seed, kRound) < m.flankChance);
        next = round ? Posture::Flank : Posture::Advance;
        why = round ? "going round" : "pushing";
    } else if (out.drive >= m.holdDrive) {
        if (practised) {
            next = input.buddy ? Posture::Follow : Posture::Hold;
            why = input.buddy ? "staying together" : "holding";
        } else {
            why = "undecided";
        }
    } else if (input.fartherRoom) {
        next = Posture::FallBack;
        why = "giving ground";
    } else {
        why = "nowhere to go";
    }

    // Hit through cover with nobody in view: the practised do not stay where that was.
    if (input.shotThroughCover && practised &&
        (next == Posture::Stock || next == Posture::Hold || next == Posture::Follow)) {
        if (input.fartherRoom && out.drive < m.advanceDrive) next = Posture::FallBack;
        else if (input.flankRoute) next = Posture::Flank;
        else if (input.fartherRoom) next = Posture::FallBack;
        else next = Posture::Advance;
        why = "shot through cover";
    }

    out.changed = next != state.posture;
    state.posture = next;
    state.until = next == Posture::Stock ? now : now + m.commitSeconds[skill];
    out.posture = next;
    out.reason = why;
    return out;
}

const char* EntryName(Entry entry) {
    switch (entry) {
        case Entry::Peek: return "peek";
        case Entry::Kick: return "kick";
        case Entry::FlashThenEnter: return "flash";
        case Entry::Hold: return "hold";
        case Entry::Shoot: return "shoot-lock";
        default: return "open";
    }
}

Entry DecideEntry(const EntryInput& input) {
    const auto& m = GetTuning().maneuver;
    if (input.canThrow) return Entry::FlashThenEnter;
    if (input.locked) {
        if (input.drive < m.kickDrive) return Entry::Hold;
        if (input.shooter) return Entry::Shoot;
        return input.kicker ? Entry::Kick : Entry::Hold;
    }
    if (input.kicker && !Practised(input.skill) && input.drive >= m.recklessDrive) return Entry::Kick;
    if (static_cast<int>(input.skill) >= static_cast<int>(Skill::Professional) && input.contactAge > m.peekAge) {
        return Entry::Peek;
    }
    return Entry::Open;
}

ThrowDecision DecideThrow(const ThrowInput& input) {
    const auto& m = GetTuning().maneuver;
    const auto skill = detail::Index(input.skill);
    const bool practised = Practised(input.skill);
    auto no = [](const char* why) { return ThrowDecision{false, why}; };

    if (input.now - input.lastThrow < m.throwCooldown) return no("threw lately");
    if (input.contactAge < 0 || input.contactAge > m.throwAge[skill]) return no("no fresh contact");
    const float doubt = input.throughDoor ? m.throwRoomUncertaintyCm : m.throwUncertaintyCm;
    if (input.uncertaintyRadius > doubt) return no("not sure enough where");
    const float nearest = input.launcher ? m.launcherMinCm
                          : input.skill == Skill::Untrained ? m.throwMinUntrainedCm
                                                            : m.throwMinCm;
    const float farthest = input.launcher ? m.launcherMaxCm : m.throwMaxCm;
    // Through a door the wall is between them and the blast, so no distance is too short.
    if (!input.throughDoor && input.distance < nearest) return no("too close");
    if (input.distance > farthest) return no("too far");
    if (!input.arcClear) return no("no clear arc");

    const char* why = nullptr;
    if (input.throughDoor) why = "ahead of going in";
    else if (!input.enemyVisible) why = "out of sight";
    else if (input.clustered) why = "bunched together";
    else if (input.ammoFraction < m.lowAmmoShare) why = "short of rounds";
    else if (input.skill == Skill::Untrained) why = "rather than shoot";
    else return no("in sight: shoot instead");

    if (practised && input.friendNear) return no("a friend near it");
    if (detail::Uniform(input.seed, kThrow) >= m.throwChance[skill]) return no("not this time");
    return {true, why};
}

Vec3 ThrowPoint(const Vec3& believedFloor, float uncertaintyRadius, std::uint64_t seed) {
    const float radius =
        0.5f * std::max(uncertaintyRadius, 0.0f) * std::sqrt(detail::Uniform(seed, kScatterRadius));
    const float angle = 6.28318531f * detail::Uniform(seed, kScatterAngle);
    return {believedFloor.x + radius * std::cos(angle), believedFloor.y + radius * std::sin(angle),
            believedFloor.z};
}

ActorId PickBuddy(Skill skill, ActorId self, const std::vector<BuddyCandidate>& friends, double now) {
    if (!Practised(skill)) return 0;
    const auto& m = GetTuning().maneuver;
    ActorId best = 0;
    float nearest = 0;
    for (const BuddyCandidate& candidate : friends) {
        if (candidate.id == 0 || candidate.id >= self || !candidate.armed || !candidate.active) continue;
        if (now - candidate.lastSeen > m.buddySeconds || candidate.distance > m.buddyCm) continue;
        if (candidate.followers >= static_cast<int>(m.followers)) continue;
        if (best == 0 || candidate.distance < nearest ||
            (candidate.distance == nearest && candidate.id < best)) {
            best = candidate.id;
            nearest = candidate.distance;
        }
    }
    return best;
}

Vec3 FollowPoint(const Vec3& leader, const Vec3& heading, int number) {
    const auto& m = GetTuning().maneuver;
    float x = heading.x, y = heading.y;
    const float length = std::hypot(x, y);
    if (length < 1e-3f) {
        x = 1;
        y = 0;
    } else {
        x /= length;
        y /= length;
    }
    const float side = (number % 2 == 0 ? -1.0f : 1.0f) * m.followSideCm;
    return {leader.x - x * m.followBehindCm - y * side, leader.y - y * m.followBehindCm + x * side, leader.z};
}

}  // namespace neoai
