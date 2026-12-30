#include "neoai/door.h"

#include <algorithm>
#include <cmath>

#include "math.h"
#include "neoai/tuning.h"

namespace neoai::door {
namespace {

using detail::kDegreesPerRadian;

// A leaf's own view of a point: along the closed leaf, and out towards the player's side.
struct Flat {
    float u, v;
    float Reach() const { return std::hypot(u, v); }
    float Degrees() const { return std::atan2(v, u) * kDegreesPerRadian; }
};

Flat Seen(const Leaf& leaf, const Vec3& at) {
    const float x = at.x - leaf.hinge.x, y = at.y - leaf.hinge.y;
    return {x * leaf.along.x + y * leaf.along.y, x * leaf.toward.x + y * leaf.toward.y};
}

// To the leaf standing open at `degrees`.
float FromPanel(const Flat& p, float width, float degrees) {
    const float c = std::cos(degrees / kDegreesPerRadian), s = std::sin(degrees / kDegreesPerRadian);
    const float reach = detail::Clamp(p.u * c + p.v * s, 0.0f, width);
    return std::hypot(p.u - reach * c, p.v - reach * s);
}

bool Within(const Flat& p, float degrees) {
    const float at = p.Degrees();
    return at >= 0 && at <= degrees;
}

float FromSweep(const Leaf& leaf, const Vec3& at, float degrees) {
    const Flat p = Seen(leaf, at);
    if (Within(p, degrees)) return std::max(0.0f, p.Reach() - leaf.width);
    return std::min(FromPanel(p, leaf.width, 0), FromPanel(p, leaf.width, degrees));
}

// Whether the step ends on the other side of where a leaf will stand open, and not well past
// its reach: behind the door, which is a place to be shut in.
bool Crosses(const std::vector<Leaf>& leaves, const Vec3& from, const Vec3& to, float degrees, float room) {
    for (const Leaf& leaf : leaves) {
        const Flat a = Seen(leaf, from), b = Seen(leaf, to);
        if (b.Reach() < leaf.width + room && (a.Degrees() <= degrees) != (b.Degrees() <= degrees)) return true;
    }
    return false;
}

}  // namespace

bool Offered(const Offering& o) {
    // Closing needs no side the door can swing to, pulling does.
    return o.enabled && !o.bandageDue && (o.pushedAjar || ((o.pressOpens || o.pulledAjar) && !o.oneWay));
}

Use StrokeStep(Stroke& stroke, bool keyDown, bool stillThere, float heldSeconds, double now, const StrokeTimes& times) {
    // The second press is the rest of the double tap, however long it stays down.
    if (stroke.again) return keyDown && heldSeconds < times.hold ? Use::Waiting : Use::DoubleTap;
    if (stroke.released) {
        if (keyDown) {
            // Pressed again at something else: the first press stands on its own.
            if (!stillThere) return Use::Press;
            stroke.again = true;
            return Use::Waiting;
        }
        return now - stroke.since >= times.gap ? Use::Press : Use::Waiting;
    }
    if (!keyDown) {
        // A press is done wherever the player has looked since: the game acts on the way down.
        if (times.gap <= 0) return Use::Press;
        stroke.released = true;
        stroke.since = now;
        return Use::Waiting;
    }
    if (!stillThere) return Use::Dropped;
    return heldSeconds >= times.hold ? Use::Hold : Use::Waiting;
}

float Towards(float before, float after) {
    return after == before || after == 0 ? after : -after;
}

float Onward(float ajar, float full, float room) {
    if (ajar == 0) return 0;
    return std::copysign(std::max(std::fabs(ajar), std::min(std::fabs(full), room)), ajar);
}

Leaf MakeLeaf(const Vec3& hinge, const Vec3& middle, const Vec3& player) {
    Leaf leaf;
    leaf.hinge = hinge;
    const float x = middle.x - hinge.x, y = middle.y - hinge.y;
    const float half = std::hypot(x, y);
    if (!(half > 1.0f)) return leaf;  // no width: sweeps nothing
    leaf.width = 2 * half;
    leaf.along = {x / half, y / half, 0};
    leaf.toward = {-leaf.along.y, leaf.along.x, 0};
    if ((player.x - hinge.x) * leaf.toward.x + (player.y - hinge.y) * leaf.toward.y < 0) {
        leaf.toward = {-leaf.toward.x, -leaf.toward.y, 0};
    }
    return leaf;
}

float Clearance(const std::vector<Leaf>& leaves, const Vec3& at, float degrees) {
    float least = 1e9f;
    for (const Leaf& leaf : leaves) {
        if (leaf.width > 0) least = std::min(least, FromSweep(leaf, at, degrees));
    }
    return least;
}

Vec3 StepClear(const std::vector<Leaf>& leaves, const Vec3& at, float degrees, float room, float most) {
    if (Clearance(leaves, at, degrees) >= room || leaves.empty()) return {};
    constexpr float kStep = 2.0f, kFan = 15.0f;
    const Leaf& leaf = leaves.front();
    Vec3 best{}, furthest{};
    float shortest = most + 1, clearest = Clearance(leaves, at, degrees);
    // A fan round the player's side, straight back first so that it wins a tie.
    for (int i = 0; i <= static_cast<int>(180 / kFan); ++i) {
        const float degreesOff = (i % 2 ? 1 : -1) * ((i + 1) / 2) * kFan;
        const float angle = (90 + degreesOff) / kDegreesPerRadian;
        const Vec3 way{std::cos(angle) * leaf.along.x + std::sin(angle) * leaf.toward.x,
                       std::cos(angle) * leaf.along.y + std::sin(angle) * leaf.toward.y, 0};
        for (float far = kStep; far <= most && far < shortest; far += kStep) {
            const Vec3 to{at.x + way.x * far, at.y + way.y * far, at.z};
            if (Crosses(leaves, at, to, degrees, room)) continue;
            const float clear = Clearance(leaves, to, degrees);
            const Vec3 step{way.x * far, way.y * far, 0};
            if (clear > clearest) {
                clearest = clear;
                furthest = step;
            }
            if (clear >= room) {
                shortest = far;
                best = step;
            }
        }
    }
    return shortest <= most ? best : furthest;
}

float RoomToSwing(const std::vector<Leaf>& leaves, const Vec3& at, float degrees, float room) {
    if (Clearance(leaves, at, degrees) >= room) return degrees;
    // The sweep only grows with the angle, so what keeps clear is all below one figure.
    float low = 0, high = degrees;
    for (int i = 0; i < 16; ++i) {
        const float middle = (low + high) / 2;
        (Clearance(leaves, at, middle) >= room ? low : high) = middle;
    }
    return low;
}

bool Beside(const Leaf& leaf, const Vec3& at, float room) {
    if (!(leaf.width > 0)) return false;
    const Flat p = Seen(leaf, at);
    return p.v > 0 && p.Reach() < leaf.width + room;
}

Answer AnswerTo(const Blocked& b) {
    if (!b.canPull && !b.canKick) return Answer::Push;
    if (b.canPull != b.canKick) return b.canPull ? Answer::Pull : Answer::Kick;
    // `seed` is the same for all the answers to one door, so that they take turns.
    const bool kicksFirst = detail::Uniform(b.seed, 1) < GetTuning().maneuver.kickBlocked[detail::Index(b.skill)];
    return kicksFirst == (b.tries % 2 == 0) ? Answer::Kick : Answer::Pull;
}

float AnswerSeconds(Skill skill, std::uint64_t seed) {
    return GetTuning().maneuver.blockedSeconds[detail::Index(skill)] * (0.6f + 0.8f * detail::Uniform(seed, 2));
}

Blow Struck(const Leaf& leaf, const Vec3& at, float radius, float degrees, std::uint64_t seed) {
    Blow blow;
    if (!Beside(leaf, at, radius) || FromSweep(leaf, at, degrees) >= radius) return blow;
    const auto& t = GetTuning().maneuver;
    const float arm = detail::Clamp(Seen(leaf, at).Reach() / leaf.width, 0.0f, 1.0f);
    const float force = 0.6f + 0.4f * arm;
    blow.hit = true;
    blow.seconds = (t.kickStunLow + (t.kickStunHigh - t.kickStunLow) * detail::Uniform(seed, 3)) * force;
    blow.shove = t.kickShove * force * (0.8f + 0.4f * detail::Uniform(seed, 4));
    return blow;
}

Leaf Reversed(Leaf leaf) {
    leaf.toward = {-leaf.toward.x, -leaf.toward.y, 0};
    return leaf;
}

bool Pulls(const Choice& c) {
    if (c.oneWay) return false;
    const auto& t = GetTuning().maneuver;
    const std::size_t skill = detail::Index(c.skill);
    if (c.crowded && detail::Uniform(c.seed, 1) < t.pullLook[skill]) return false;
    return detail::Uniform(c.seed, 2) < (c.ajar ? t.pullAjar : t.pullOpen)[skill];
}

float TrapToll(const Trapped& trapped) {
    if (!trapped.pressing || trapped.locked) return -1;
    const auto& t = GetTuning().maneuver;
    const float drive = detail::Clamp(trapped.drive, 0.0f, 1.0f);
    const float chance = t.disarmLow + (t.disarmHigh - t.disarmLow) * drive;
    if (detail::Uniform(trapped.seed, 4) >= chance) return -1;
    return t.disarmDetourCm[detail::Index(trapped.skill)] * (0.7f + 0.6f * detail::Uniform(trapped.seed, 5));
}

float DisarmPace(Skill skill, std::uint64_t seed) {
    return GetTuning().maneuver.disarmPace[detail::Index(skill)] * (0.88f + 0.24f * detail::Uniform(seed, 6));
}

}  // namespace neoai::door
