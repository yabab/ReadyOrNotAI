#include "lean.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>
#include <utility>
#include <vector>

#include "agents.h"
#include "config.h"
#include "crouch.h"
#include "halfup.h"
#include "game.h"
#include "log.h"

namespace mod::lean {
namespace {

constexpr float kSide = 40.0f, kUp = 30.0f, kDown = 40.0f;  // the player's free-lean limits
constexpr double kRadians = 3.14159265358979 / 180.0;
constexpr double kOtherFoot = 10.0;  // cm the other foot has to be further out before it is that one's step

// ---- Small maths, in the engine's own handedness ------------------------------

struct V {
    double x = 0, y = 0, z = 0;
};
struct Q {
    double x = 0, y = 0, z = 0, w = 1;
};

V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V Cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double Length(V a) { return std::sqrt(Dot(a, a)); }
V Unit(V a, V otherwise = {0, 0, 1}) {
    const double length = Length(a);
    return length > 1e-6 ? a * (1.0 / length) : otherwise;
}

// a * b turns by b first, then by a.
Q operator*(Q a, Q b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
V Turn(Q q, V v) {
    const V u{q.x, q.y, q.z};
    const V t = Cross(u, v) * 2.0;
    return v + t * q.w + Cross(u, t);
}
Q Back(Q q) { return {-q.x, -q.y, -q.z, q.w}; }
Q About(V axis, double radians) {
    const double s = std::sin(radians / 2);
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(radians / 2)};
}
// The shortest turn taking direction `from` to direction `to`.
Q Between(V from, V to) {
    const V a = Unit(from), b = Unit(to);
    const double w = 1.0 + Dot(a, b);
    if (w < 1e-6) return {};
    const V c = Cross(a, b);
    const double n = std::sqrt(Dot(c, c) + w * w);
    return {c.x / n, c.y / n, c.z / n, w / n};
}

// A rigid motion, p' = r p + t.
struct Move {
    Q r;
    V t;
    V operator()(V p) const { return Turn(r, p) + t; }
};
Move Then(const Move& outer, const Move& inner) { return {outer.r * inner.r, Turn(outer.r, inner.t) + outer.t}; }
Move Pivot(Q turn, V about) { return {turn, about - Turn(turn, about)}; }

// ---- The mesh's bones ---------------------------------------------------------

// FTransform as it lies in memory, and the two buffers of them every skinned mesh has: the
// animation writes one while the game reads the other. Offsets are from
// USkeletalMeshComponent::PostAnimEvaluation in this build; RigFor checks them against the
// engine's own answers before anything is written.
struct Bone {
    double q[4], t[4], s[4];
};
static_assert(sizeof(Bone) == 96);
struct Bones {
    Bone* data;
    int num, max;
};
constexpr std::ptrdiff_t kBuffers = 0x608;  // USkinnedMeshComponent::ComponentSpaceTransformsArray
constexpr std::ptrdiff_t kEditable = 0x64C;  // ...CurrentEditableComponentTransforms

enum Segment { kPelvis, kSpine1, kSpine2, kSpine3, kNeck, kThighL, kCalfL, kFootL, kThighR, kCalfR, kFootR, kSegments };
static_assert(kSegments == kJoints);
const wchar_t* const kJointNames[kSegments] = {L"pelvis",   L"spine_1", L"spine_2",  L"spine_3", L"neck_1", L"thigh_LE",
                                               L"calf_LE",  L"foot_LE", L"thigh_RI", L"calf_RI", L"foot_RI"};

struct Rig {
    bool good = false;
    std::vector<signed char> segment;  // per bone: the joint it moves with, -1 none
    int joint[kSegments] = {};
};
std::unordered_map<const SDK::UObject*, Rig> g_rigs;  // by skeletal mesh asset
bool g_said = false;
struct {
    int bent, upright, unposed, swapped;
} g_stats{};

Bones* Editable(SDK::USkeletalMeshComponent* mesh) {
    auto* base = reinterpret_cast<std::uint8_t*>(mesh);
    const int index = *reinterpret_cast<const int*>(base + kEditable);
    if (index != 0 && index != 1) return nullptr;
    return reinterpret_cast<Bones*>(base + kBuffers + index * sizeof(Bones));
}

// The other one: the pose being shown while a new one is made.
const Bones* Shown(SDK::USkeletalMeshComponent* mesh) {
    auto* base = reinterpret_cast<std::uint8_t*>(mesh);
    const int index = *reinterpret_cast<const int*>(base + kEditable);
    if (index != 0 && index != 1) return nullptr;
    return reinterpret_cast<const Bones*>(base + kBuffers + (1 - index) * sizeof(Bones));
}

V ToV(const SDK::FVector& v) { return {v.X, v.Y, v.Z}; }
Q ToQ(const SDK::FQuat& q) { return {q.X, q.Y, q.Z, q.W}; }

const Rig* RigFor(SDK::USkeletalMeshComponent* mesh, const Bones& bones) {
    const SDK::UObject* asset = mesh->GetSkinnedAsset();
    if (!asset) return nullptr;
    auto [entry, added] = g_rigs.try_emplace(asset);
    Rig& rig = entry->second;
    if (!added) return rig.good ? &rig : nullptr;

    const std::string name = game::Name(asset);
    const int count = mesh->GetNumBones();
    if (count <= 0 || count > 1000 || bones.num != count || !bones.data) {
        Log("Lean: %s: bone buffer not where expected (%d bones, buffer %d); this mesh will not lean", name.c_str(),
            count, bones.num);
        return nullptr;
    }
    for (int k = 0; k < kSegments; ++k) {
        rig.joint[k] = mesh->GetBoneIndex(game::MakeName(kJointNames[k]));
        if (rig.joint[k] < 0 || rig.joint[k] >= count) {
            Log("Lean: %s has no bone %ls; this mesh will not lean", name.c_str(), kJointNames[k]);
            return nullptr;
        }
    }
    std::vector<int> parent(static_cast<std::size_t>(count), -1);
    for (int i = 0; i < count; ++i) parent[i] = mesh->GetBoneIndex(mesh->GetParentBone(mesh->GetBoneName(i)));
    rig.segment.assign(static_cast<std::size_t>(count), -1);
    for (int i = 0; i < count; ++i) {
        for (int j = i, steps = 0; j >= 0 && j < count && steps < 100; j = parent[j], ++steps) {
            int found = -1;
            for (int k = 0; k < kSegments && found < 0; ++k) {
                if (rig.joint[k] == j) found = k;
            }
            if (found < 0) continue;
            rig.segment[i] = static_cast<signed char>(found);
            break;
        }
    }

    // The buffer must agree with what the engine says of the head.
    const int head = mesh->GetBoneIndex(game::MakeName(L"head"));
    if (head >= 0 && head < count) {
        const SDK::FTransform world = mesh->K2_GetComponentToWorld();
        const V local{bones.data[head].t[0], bones.data[head].t[1], bones.data[head].t[2]};
        const V scale = ToV(world.Scale3D);
        const V mine = ToV(world.Translation) +
                       Turn(ToQ(world.Rotation), {local.x * scale.x, local.y * scale.y, local.z * scale.z});
        const V theirs = ToV(mesh->GetSocketLocation(game::MakeName(L"head")));
        const double off = Length(mine - theirs);
        if (off > 40.0) {
            Log("Lean: %s: bone buffer disagrees with the engine by %.0f cm; this mesh will not lean", name.c_str(), off);
            return nullptr;
        }
        Log("Lean: %s rigged, %d bones (head check %.1f cm)", name.c_str(), count, off);
    }
    rig.good = true;
    return &rig;
}

// How each joint moves in a lean of x, z and a crouch of 0..1, for a skeleton whose joints are
// at `joint`, standing on a floor with `up` above it and aiming along `aim` (unit vectors).
// `kneeling` (0..1) is a crouch the joints are already in. `stepped` is the leg that was out to the
// side last time, -1 none, and is left as the one that now is.
void Solve(const V (&joint)[kSegments], V up, V aim, float x, float z, float crouch, float kneeling, int& stepped,
           Move (&moves)[kSegments]) {
    const V forward = Unit(aim - up * Dot(aim, up), {0, 1, 0});
    const V right = Unit(Cross(up, forward), {-1, 0, 0});

    const Config& cfg = Cfg();
    const double side = std::clamp(x / kSide, -1.0f, 1.0f);
    const double aside = std::abs(side);
    const double down = z < 0 ? std::min(-z / kDown, 1.0f) : 0.0f;
    const double rise = z > 0 ? std::min(z / kUp, 1.0f) : 0.0f;

    // The hips: across and a little lower in a side lean, down in a low one or a crouch, up on
    // the toes. A low lean from a crouch has less far to go.
    const double low = std::clamp(crouch, 0.0f, 1.0f);
    const double already = std::clamp(std::max(crouch, kneeling), 0.0f, 1.0f);
    const double sunk =
        low * cfg.crouchDrop + (1 - 0.4 * already) * (down * cfg.leanDownDrop + aside * cfg.leanSideDrop);
    const V hips = right * (side * cfg.leanSideShift) + up * (rise * cfg.leanUpRise - sunk);

    // Turning about the aim line by a negative angle takes the head to the right; turning
    // about `right` by a positive one takes it forward.
    const double roll = -side * cfg.leanSideDegrees * kRadians;
    const double hunch = (down * cfg.leanDownHunch + low * cfg.crouchHunch - rise * cfg.leanUpStretch) * kRadians;

    moves[kPelvis] = {{}, hips};
    moves[kSpine1] = Then(Pivot(About(aim, roll * 0.4) * About(right, hunch), moves[kPelvis](joint[kSpine1])), moves[kPelvis]);
    moves[kSpine2] = Then(Pivot(About(aim, roll * 0.35), moves[kSpine1](joint[kSpine2])), moves[kSpine1]);
    // The chest takes the hunch back, so that the arms and the gun stay level.
    moves[kSpine3] = Then(Pivot(About(aim, roll * 0.25) * About(right, -hunch), moves[kSpine2](joint[kSpine3])), moves[kSpine2]);
    moves[kNeck] = Then(Pivot(About(aim, -roll * cfg.leanHeadLevel), moves[kSpine3](joint[kNeck])), moves[kSpine3]);

    // The legs follow the hips. As in the player's animation the foot on the side leaned to
    // steps out; otherwise the feet stay where they were.
    // Feet about level go from one to the other as the outer with the least turn of the gun, and
    // the step with them: the one that is out stays out until the other is well past it.
    int leading = -1;
    if (side != 0) {
        const double left = Dot(joint[kFootL] - joint[kFootR], right) * (side < 0 ? -1 : 1);
        leading = left > 0 ? kThighL : kThighR;
        if (aside > 0.1 && stepped >= 0 && std::abs(left) < kOtherFoot) leading = stepped;
        if (aside > 0.1 && stepped >= 0 && leading != stepped) ++g_stats.swapped;
    }
    stepped = leading;
    for (const int thigh : {kThighL, kThighR}) {
        const V hip = joint[thigh], knee = joint[thigh + 1], foot = joint[thigh + 2];
        const V target = thigh == leading ? foot + right * (side * cfg.leanSideStep) : foot;
        const V newHip = moves[kPelvis](hip);
        const double a = Length(knee - hip), b = Length(foot - knee);
        const V to = target - newHip;
        const double c = std::clamp(Length(to), std::abs(a - b) + 0.5, a + b - 0.05);
        const V u = Unit(to, up * -1.0);
        const double along = (a * a - b * b + c * c) / (2 * c);
        const double off = std::sqrt(std::max(a * a - along * along, 0.0));
        const V bent = knee - hip - u * Dot(knee - hip, u);
        const V newKnee = newHip + u * along + Unit(bent, forward) * off;

        const Q upper = Between(knee - hip, newKnee - newHip);
        moves[thigh] = {upper, newHip - Turn(upper, hip)};
        const Q lower = Between(moves[thigh](foot) - newKnee, target - newKnee);
        moves[thigh + 1] = Then(Pivot(lower, newKnee), moves[thigh]);
        // Flat on the floor, or lifted with the leg where it can no longer reach (on the toes).
        moves[thigh + 2] = {{}, moves[thigh + 1](foot) - foot};
    }
}

// The hips against the root in tp_swt_crouch_pis_up_pose, the pose the arms are from when a
// suspect crouches with a pistol (scripts/research/animpose reads it from the game's files).
constexpr Q kPistolHips{0.12378, -0.72930, 0.04663, 0.67128};

// The game lays the pistol's torso on the crouched legs turned with the hips, which the walk has
// 17 to 33 degrees round from where the pistol's pose has them: that far off is where the gun
// would point. Turns the torso back, all of the way at a `share` of 1.
void Square(SDK::USkeletalMeshComponent* mesh, float share) {
    if (share < 0.01f) return;
    Bones* bones = Editable(mesh);
    if (!bones) return;
    const Rig* rig = RigFor(mesh, *bones);
    if (!rig || bones->num != static_cast<int>(rig->segment.size()) || !bones->data) return;
    const auto turned = [&](int bone) {
        const Bone& b = bones->data[bone];
        return Q{b.q[0], b.q[1], b.q[2], b.q[3]};
    };
    Q back = turned(0) * kPistolHips * Back(turned(rig->joint[kPelvis]));
    if (back.w < 0) back = {-back.x, -back.y, -back.z, -back.w};
    const double angle = 2 * std::acos(std::min(back.w, 1.0));
    if (angle < 0.005) return;
    const Q turn = About(Unit({back.x, back.y, back.z}), angle * std::min(share, 1.0f));

    const Bone& waist = bones->data[rig->joint[kSpine1]];
    const Move move = Pivot(turn, {waist.t[0], waist.t[1], waist.t[2]});
    for (int i = 0; i < bones->num; ++i) {
        const int k = rig->segment[i];
        if (k != kSpine1 && k != kSpine2 && k != kSpine3 && k != kNeck) continue;
        Bone& bone = bones->data[i];
        const V p = move({bone.t[0], bone.t[1], bone.t[2]});
        const Q r = move.r * turned(i);
        bone.t[0] = p.x, bone.t[1] = p.y, bone.t[2] = p.z;
        bone.q[0] = r.x, bone.q[1] = r.y, bone.q[2] = r.z, bone.q[3] = r.w;
    }
}

// The line a lean goes about: the gun's, which keeps the muzzle on it, while that is about where
// they face. An idle gun may point anywhere, and the lean then goes to the side of where they face.
V LeanLine(SDK::AReadyOrNotCharacter* character) {
    const neoai::Vec3 gun = game::WeaponDirection(character), ahead = game::Forward(character);
    const V along = Unit({gun.x, gun.y, gun.z}, {1, 0, 0}), facing = Unit({ahead.x, ahead.y, 0}, {1, 0, 0});
    const double off = game::AngleDegrees({gun.x, gun.y, 0}, {ahead.x, ahead.y, 0});
    const double share = std::clamp((35.0 - off) / 20.0, 0.0, 1.0);  // all of it to 15 degrees, none from 35
    V line = Unit(facing * (1.0 - share) + along * share, facing);
    // A gun held low or high is not where the aim is: take no more than a moderate slope from it.
    line.z = std::clamp(line.z, -0.55, 0.55);
    return Unit(line);
}

// Bends the freshly evaluated pose in `mesh`.
void Bend(SDK::AReadyOrNotCharacter* character, SDK::USkeletalMeshComponent* mesh, float x, float z, float crouch,
          float kneeling, int& stepped) {
    if (std::abs(x) < 0.2f && std::abs(z) < 0.2f && crouch < 0.01f) return;
    Bones* bones = Editable(mesh);
    if (!bones) return;
    const Rig* rig = RigFor(mesh, *bones);
    if (!rig || bones->num != static_cast<int>(rig->segment.size()) || !bones->data) return;

    // Up and the line of aim, in the mesh's own space.
    const Q inverse = Back(ToQ(mesh->K2_GetComponentToWorld().Rotation));
    const V aimWorld = LeanLine(character);

    V joint[kSegments];
    for (int k = 0; k < kSegments; ++k) {
        const Bone& b = bones->data[rig->joint[k]];
        joint[k] = {b.t[0], b.t[1], b.t[2]};
    }
    Move moves[kSegments];
    Solve(joint, Unit(Turn(inverse, {0, 0, 1})), Unit(Turn(inverse, aimWorld)), x, z, crouch, kneeling, stepped,
          moves);

    for (int i = 0; i < bones->num; ++i) {
        const int k = rig->segment[i];
        if (k < 0) continue;
        Bone& bone = bones->data[i];
        const V p = moves[k]({bone.t[0], bone.t[1], bone.t[2]});
        const Q r = moves[k].r * Q{bone.q[0], bone.q[1], bone.q[2], bone.q[3]};
        bone.t[0] = p.x, bone.t[1] = p.y, bone.t[2] = p.z;
        bone.q[0] = r.x, bone.q[1] = r.y, bone.q[2] = r.z, bone.q[3] = r.w;
    }
}

// The chest in one of the mesh's poses.
bool Chest(SDK::USkeletalMeshComponent* mesh, const Bones* bones, neoai::Vec3& out) {
    const auto rig = g_rigs.find(mesh->GetSkinnedAsset());
    if (!bones || !bones->data || rig == g_rigs.end() || !rig->second.good ||
        bones->num != static_cast<int>(rig->second.segment.size())) {
        return false;
    }
    const Bone& bone = bones->data[rig->second.joint[kSpine3]];
    out = {static_cast<float>(bone.t[0]), static_cast<float>(bone.t[1]), static_cast<float>(bone.t[2])};
    return true;
}

// For the log. Before they are bent again: whether what has been shown since the last time still had
// that bend in it. Frames in between with no new pose are no harm, the last one stays.
void Compare(SDK::USkeletalMeshComponent* mesh, const State& s, long long frame) {
    const long long gap = frame - s.bentOn;
    if (s.bentOn < 0 || gap < 1 || gap > 12) return;  // a long gap is a pause
    g_stats.unposed += static_cast<int>(gap) - 1;
    neoai::Vec3 shown;
    if (s.taken > 3 && Chest(mesh, Shown(mesh), shown) && game::Distance(shown, s.chest) > s.taken / 2) ++g_stats.upright;
}

// What the player's animation does to a SWAT officer at a full lean, measured in the game
// (eyes, muzzle, chest and hips against standing straight; x forward, y right, z up).
struct Measured {
    neoai::Vec3 eye, muzzle, chest, pelvis;
};
const Measured kMeasured[2][6] = {
    // standing: left, right, up, down, down-left, down-right
    {{{1, -54, -15}, {5, -56, -8}, {-1, -49, -13}, {-4, -38, -12}},
     {{1, 46, -23}, {1, 47, -21}, {-4, 40, -19}, {-11, 30, -14}},
     {{-2, 0, 9}, {0, 1, 18}, {0, 0, 8}, {2, 0, 7}},
     {{2, 2, -24}, {3, 1, -20}, {2, 1, -24}, {1, 1, -24}},
     {{0, -55, -39}, {4, -58, -32}, {-2, -49, -37}, {-4, -38, -36}},
     {{0, 46, -47}, {0, 47, -44}, {-4, 39, -43}, {-11, 30, -38}}},
    // crouched
    {{{-2, -76, -1}, {-5, -78, 3}, {-3, -68, 0}, {-2, -56, -1}},
     {{-3, 51, 7}, {-3, 51, 8}, {-4, 47, 10}, {-6, 42, 11}},
     {{-6, 2, 16}, {-1, 1, 20}, {-3, 2, 15}, {0, 1, 14}},
     {{1, -2, -18}, {1, -2, -17}, {1, -2, -18}, {2, -2, -18}},
     {{-3, -76, -13}, {-4, -78, -9}, {-3, -68, -13}, {-2, -56, -13}},
     {{-3, 51, -17}, {-3, 51, -16}, {-4, 47, -14}, {-6, 42, -13}}},
};

// How much of that it does part of the way, at quarters (sideways) and thirds (up) of a full lean:
// nothing at all for the first quarter to a side. Down goes in proportion. Measured standing, with
// scripts\tests\lean.ps1 -Measure.
constexpr float kLeftShare[] = {0, 0, 0.37f, 0.85f, 1}, kRightShare[] = {0, 0, 0.45f, 0.75f, 1};
constexpr float kUpShare[] = {0, 0.55f, 0.92f, 1};

template <std::size_t N>
float Along(const float (&curve)[N], float share) {
    const float at = std::clamp(share, 0.0f, 1.0f) * (N - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(at), N - 2);
    return curve[i] + (curve[i + 1] - curve[i]) * (at - i);
}

// The same at any lean.
Measured MeasuredAt(bool crouched, const Amount& amount) {
    const bool left = amount.x < 0;
    const float side = Along(left ? kLeftShare : kRightShare, std::abs(amount.x) / kSide);
    const float down = std::clamp(-amount.z / kDown, 0.0f, 1.0f), up = Along(kUpShare, amount.z / kUp);
    const Measured* const all = kMeasured[crouched ? 1 : 0];
    const std::pair<const Measured*, float> parts[] = {
        {&all[left ? 0 : 1], side * (1 - down)}, {&all[3], down * (1 - side)}, {&all[left ? 4 : 5], side * down},
        {&all[2], up}};
    Measured out{};
    for (const auto& [measured, share] : parts) {
        const auto add = [share = share](neoai::Vec3& to, const neoai::Vec3& by) {
            to = {to.x + by.x * share, to.y + by.y * share, to.z + by.z * share};
        };
        add(out.eye, measured->eye);
        add(out.muzzle, measured->muzzle);
        add(out.chest, measured->chest);
        add(out.pelvis, measured->pelvis);
    }
    return out;
}

float Approach(float value, float target, float step) {
    return value < target ? std::min(value + step, target) : std::max(value - step, target);
}

// The game keeps flags beside the two amounts; its own tick derives only the side ones.
void WriteFields(SDK::AReadyOrNotCharacter* c, float x, float z) {
    c->FreeLeanX = x;
    c->FreeLeanZ = z;
    c->bLeaningLeft = x < 0;
    c->bLeaningRight = x > 0;
    c->bLeaningUp = z > 0;
    c->bLeaningDown = z < 0;
}

// How far to the side the game itself has a character leaning that is not NeoAI's to lean.
float StockLean(const Agent& agent) { return agent.actor->FreeLeanX + agent.actor->QuickLeanAmount; }

// A leaning one has to stay posed for the lean to move its eyes, gun and hitboxes (pose.h).
void Take(Agent& agent) {
    agent.lean.held = true;
    agent.lean.stepped = -1;
    agent.lean.bentOn = -1;
    // An officer the game has leaning goes on from there.
    if (GameAnimated(agent)) agent.lean.x = std::clamp(StockLean(agent), -kSide, kSide);
    // While free leaning, the stock quick lean leaves the body alone.
    agent.actor->bFreeLeaning = true;
    agent.actor->bIsLeaning = false;
    agent.actor->QuickLeanAmount = 0;
    pose::Keep(agent.actor, agent.pose, pose::Leaning);
}

// Down in an animation of the game's: the shape to go by is a crouched one of its own.
bool Kneeling(const Agent& agent) {
    return agent.actor->bIsCrouched || (agent.lean.animated && agent.lean.crouch >= 1.0f);
}

void Release(Agent& agent) {
    State& s = agent.lean;
    s.held = s.animated = s.pistol = false;
    s.x = s.z = s.crouch = 0;
    s.thereAt = -1;
    WriteFields(agent.actor, 0, 0);
    agent.actor->bFreeLeaning = false;
    pose::Release(agent.actor, agent.pose, pose::Leaning);
}

}  // namespace

const char* Name(neoai::Lean direction) {
    static const char* const names[] = {"none", "left", "right", "up", "down", "down-left", "down-right"};
    return names[static_cast<int>(direction)];
}

Amount Full(neoai::Lean direction) {
    using neoai::Lean;
    Amount out;
    if (direction == Lean::Left || direction == Lean::DownLeft) out.x = -kSide;
    if (direction == Lean::Right || direction == Lean::DownRight) out.x = kSide;
    if (direction == Lean::Up) out.z = kUp;
    if (direction == Lean::Down || direction == Lean::DownLeft || direction == Lean::DownRight) out.z = -kDown;
    return out;
}

Amount Between(const Amount& from, const Amount& to, float share) {
    return {from.x + (to.x - from.x) * share, from.z + (to.z - from.z) * share};
}

neoai::Lean Direction(const Amount& amount) {
    using neoai::Lean;
    // A tenth of the way is a lean; less is as good as upright.
    const bool left = amount.x < -0.1f * kSide, right = amount.x > 0.1f * kSide;
    const bool down = amount.z < -0.1f * kDown, up = amount.z > 0.1f * kUp;
    if (down && left) return Lean::DownLeft;
    if (down && right) return Lean::DownRight;
    if (left) return Lean::Left;
    if (right) return Lean::Right;
    if (down) return Lean::Down;
    if (up) return Lean::Up;
    return Lean::None;
}

float Share(const Amount& amount) {
    return std::clamp(std::max(std::abs(amount.x) / kSide, std::max(amount.z / kUp, -amount.z / kDown)), 0.0f, 1.0f);
}

neoai::Vec3 ToWorld(const neoai::Vec3& local, const neoai::Vec3& at, float yawRadians) {
    const float c = std::cos(yawRadians), s = std::sin(yawRadians);
    return {at.x + c * local.x - s * local.y, at.y + s * local.x + c * local.y, at.z + local.z};
}

neoai::Vec3 ToLocal(const neoai::Vec3& world, const neoai::Vec3& at, float yawRadians) {
    const float c = std::cos(yawRadians), s = std::sin(yawRadians);
    const float dx = world.x - at.x, dy = world.y - at.y;
    return {c * dx + s * dy, -s * dx + c * dy, world.z - at.z};
}

void Look(Agent& agent, double now, bool fresh) {
    State& state = agent.lean;
    const bool between = state.crouch > 0.01f && !(state.animated && state.crouch >= 1.0f);
    if (state.held && (std::abs(state.x) > 0.5f || std::abs(state.z) > 0.5f || between)) return;  // not straight now
    // Nor is an officer in a lean of the game's own (the first quarter of one does not show).
    if (!state.held && GameAnimated(agent) && std::abs(StockLean(agent)) > kSide / 4) return;
    auto* mesh = agent.actor->Mesh;
    if (!game::IsAlive(mesh)) return;
    Upright& upright = state.upright[Kneeling(agent) ? 1 : 0];
    if (!fresh && upright.valid && now - upright.at < 0.4) return;

    static const SDK::FName kNames[kSegments] = {
        game::MakeName(L"pelvis"),   game::MakeName(L"spine_1"), game::MakeName(L"spine_2"),  game::MakeName(L"spine_3"),
        game::MakeName(L"neck_1"),   game::MakeName(L"thigh_LE"), game::MakeName(L"calf_LE"), game::MakeName(L"foot_LE"),
        game::MakeName(L"thigh_RI"), game::MakeName(L"calf_RI"),  game::MakeName(L"foot_RI")};
    static const SDK::FName kHead = game::MakeName(L"head");

    const neoai::Vec3 origin = agent.location = game::Location(agent.actor);
    const neoai::Vec3 aim = game::WeaponDirection(agent.actor);
    const neoai::Vec3 facing = game::Forward(agent.actor);
    // Only a gun that is up says where the muzzle will be, and none says where the body is turned.
    const bool level = std::abs(aim.z) < 0.35f && game::AngleDegrees(aim, facing) < 20;
    const float yaw = std::atan2(facing.y, facing.x);
    const auto local = [&](const neoai::Vec3& p) { return ToLocal(p, origin, yaw); };

    for (int k = 0; k < kSegments; ++k) upright.joint[k] = local(game::ToCore(mesh->GetSocketLocation(kNames[k])));
    Points& points = upright.points;
    points.head = local(game::ToCore(mesh->GetSocketLocation(kHead)));
    points.eye = local(game::Eyes(agent.actor));
    points.chest = upright.joint[kSpine3];
    points.pelvis = upright.joint[kPelvis];
    points.kneeLeft = upright.joint[kCalfL];
    points.kneeRight = upright.joint[kCalfR];
    points.footLeft = upright.joint[kFootL];
    points.footRight = upright.joint[kFootR];
    // Where the muzzle is when the gun is up: as it is if it is up, else by the eyes.
    const auto* weapon = agent.actor->GetEquippedWeapon();
    if (level && game::IsAlive(weapon) && game::IsAlive(weapon->BulletSpawn)) {
        points.muzzle = local(game::ToCore(weapon->BulletSpawn->K2_GetComponentLocation()));
    } else {
        points.muzzle = {points.eye.x + 30, points.eye.y + 10, points.eye.z - 8};
    }
    upright.valid = true;
    upright.at = now;
}

bool Leaned(const Agent& agent, neoai::Lean direction, Points& out) { return Leaned(agent, Full(direction), out); }

bool Leaned(const Agent& agent, const Amount& amount, Points& out) {
    // On the way down it is where they will be that counts: as last seen down, or for the first
    // time as the bending would have them.
    const bool crouched = Kneeling(agent) || (agent.lean.low && agent.lean.animated && agent.lean.upright[1].valid);
    const Upright& upright = agent.lean.upright[crouched ? 1 : 0];
    if (!upright.valid) return false;
    out = upright.points;
    const float crouch = agent.lean.low && !crouched ? 1.0f : 0.0f;
    if (amount == Amount{} && crouch == 0) return true;

    if (GameAnimated(agent)) {
        const Measured m = MeasuredAt(crouched, amount);
        const auto add = [](neoai::Vec3& p, const neoai::Vec3& by) { p = {p.x + by.x, p.y + by.y, p.z + by.z}; };
        add(out.eye, m.eye);
        add(out.head, m.eye);
        add(out.muzzle, m.muzzle);
        add(out.chest, m.chest);
        add(out.pelvis, m.pelvis);
        return true;
    }

    V joint[kSegments];
    for (int k = 0; k < kSegments; ++k) joint[k] = {upright.joint[k].x, upright.joint[k].y, upright.joint[k].z};
    Move moves[kSegments];
    int stepped = -1;
    Solve(joint, {0, 0, 1}, {1, 0, 0}, amount.x, amount.z, crouch, crouched ? 1.0f : 0.0f, stepped, moves);
    const auto move = [&](neoai::Vec3& p, int k) {
        const V q = moves[k]({p.x, p.y, p.z});
        p = {static_cast<float>(q.x), static_cast<float>(q.y), static_cast<float>(q.z)};
    };
    move(out.eye, kNeck);
    move(out.head, kNeck);
    move(out.muzzle, kSpine3);  // the weapon hangs from the chest
    move(out.chest, kSpine3);
    move(out.pelvis, kPelvis);
    move(out.kneeLeft, kThighL);
    move(out.kneeRight, kThighR);
    move(out.footLeft, kFootL);
    move(out.footRight, kFootR);
    return true;
}

void Reset() {
    g_rigs.clear();
    g_stats = {};
    crouch::Reset();
    halfup::Reset();
}

bool GameAnimated(const Agent& agent) {
    const auto* mesh = agent.actor->Mesh;
    // Every player body blueprint derives from this; the SWAT use one of them.
    return game::IsAlive(mesh) && game::IsA(mesh->AnimScriptInstance, SDK::UReadyOrNotAnimInstance::StaticClass());
}

void Want(Agent& agent, const Amount& amount) {
    agent.lean.want = amount;
}

void Dodge(Agent& agent, const Amount& amount, double until) {
    agent.lean.dodge = amount;
    agent.lean.dodgeUntil = until;
}

void Crouch(Agent& agent, bool down) {
    State& s = agent.lean;
    s.low = down;
    if (!down) return crouch::Off(agent);  // the rest is eased out of (Update)
    const bool animated = crouch::On(agent);
    if (animated != s.animated) s.crouch = 0;  // from one way of being down into the other
    s.animated = animated;
    s.pistol = crouch::Holding(agent) == crouch::Hold::Pistol;
}

bool Needed(const Agent& agent, double now) {
    const State& s = agent.lean;
    return s.held || s.low || s.want != Amount{} || now < s.wakeUntil || now < s.dodgeUntil;
}

bool Settled(const Agent& agent, double now, double seconds) {
    const State& s = agent.lean;
    return s.held && s.thereAt >= 0 && now - s.thereAt >= seconds && Now(agent) == s.want;
}

bool Posed(const Agent& agent, double now) {
    auto* mesh = agent.actor->Mesh;
    if (!game::IsAlive(mesh)) return false;
    if (agent.lean.held) return now - agent.lean.takenAt > 0.25;
    return !mesh->bNoSkeletonUpdate && mesh->IsComponentTickEnabled();
}

void Wake(Agent& agent, double until) {
    agent.lean.wakeUntil = std::max(agent.lean.wakeUntil, until);
}

void Update(Agent& agent, double now) {
    State& s = agent.lean;
    if (!agent.ai) return;
    if (!agent.Active() || agent.rising || !Cfg().lean) {
        s.want = {};
        s.dodgeUntil = -100;
    }
    const Amount want = now < s.dodgeUntil ? s.dodge : s.want;
    if (s.low && (!agent.Active() || agent.rising)) Crouch(agent, false);
    const float seconds = s.at < 0 ? 0.0f : static_cast<float>(std::clamp(now - s.at, 0.0, 0.1));
    s.at = now;

    if (agent.down) {
        s.x = s.z = s.crouch = 0;
    } else {
        const float step = Cfg().leanSpeed * seconds;
        s.x = Approach(s.x, want.x, step);
        s.z = Approach(s.z, want.z, step);
        s.crouch = Approach(s.crouch, s.low ? 1.0f : 0.0f, seconds / std::max(Cfg().crouchSeconds, 0.05f));
        if (!s.low && s.crouch == 0) s.animated = s.pistol = false;
    }

    if (Now(agent) != want) s.thereAt = -1;
    else if (s.thereAt < 0) s.thereAt = now;

    const bool leaning = want != Amount{} || s.x != 0 || s.z != 0 || s.low || s.crouch != 0;
    const bool needed = leaning || (now < s.wakeUntil && !agent.down && Cfg().lean);
    if (needed && !s.held) {
        Take(agent);
        s.takenAt = now;
    }
    if (!s.held) return;
    if (!needed) {
        Release(agent);
        return;
    }
    pose::Keep(agent.actor, agent.pose, pose::Leaning);
    agent.actor->bFreeLeaning = true;
    WriteFields(agent.actor, s.x, s.z);
}


void OnPose(const SDK::UObject* animInstance, Roster& roster, double now) {
    if (!animInstance) return;
    const SDK::UObject* component = animInstance->Outer;
    if (!component) return;
    Agent* agent = roster.Find(component->Outer);
    if (!agent || !agent->ai || !agent->lean.held) return;
    auto* mesh = agent->actor->Mesh;
    if (mesh != component || mesh->AnimScriptInstance != animInstance) return;
    Update(*agent, now);
    State& s = agent->lean;
    if (!s.held || GameAnimated(*agent)) return;
    neoai::Vec3 from;
    const bool noted = Cfg().log && Chest(mesh, Editable(mesh), from);
    const long long frame = noted ? SDK::UKismetSystemLibrary::GetFrameCount() : -1;
    if (noted) Compare(mesh, s, frame);
    if (s.pistol) Square(mesh, s.crouch);
    Bend(agent->actor, mesh, s.x, s.z, s.animated ? 0.0f : s.crouch, s.animated ? s.crouch : 0.0f, s.stepped);
    s.bentOn = noted && Chest(mesh, Editable(mesh), s.chest) ? frame : -1;
    s.taken = noted ? game::Distance(from, s.chest) : 0;
    if (s.bentOn >= 0 && s.taken > 3) ++g_stats.bent;
}

std::string Report() {
    if (!g_stats.bent) return {};
    char text[160];
    std::snprintf(text, sizeof text,
                  "leaning: bodies bent %d times, shown without it %d; %d frames with no new pose, %d changes of foot",
                  g_stats.bent, g_stats.upright, g_stats.unposed, g_stats.swapped);
    g_stats = {};
    return text;
}

Amount Now(const Agent& agent) { return {agent.lean.x, agent.lean.z}; }

neoai::Lean Current(const Agent& agent) { return Direction(Now(agent)); }

}  // namespace mod::lean
