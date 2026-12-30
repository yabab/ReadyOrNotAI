#include "doorpull.h"

#include <algorithm>
#include <cmath>
#include <list>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include <neoai/door.h>

#include "agents.h"
#include "config.h"
#include "director.h"
#include "doorforce.h"
#include "doorleaf.h"
#include "doors.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "natives.h"
#include "sdk.h"
#include "traps.h"

namespace mod::doorpull {
namespace {

using Character = SDK::AReadyOrNotCharacter;

// float ADoor::OpenDoor(character, instant, animate handle, no close threshold): every way a door
// is opened ends here, an officer's at the moment their hand reaches it.
constexpr std::uintptr_t kOpenRva = 0x49D64D0;
constexpr const char* kOpenBytes = "4C 8B DC 49 89 5B 20 57 41 56 41 57 48 81 EC A0 00 00 00";
// void USWATManager::GiveOpenDoorCommand(door, team, where).
constexpr std::uintptr_t kGiveOpenRva = 0x4E08C60;
constexpr const char* kGiveOpenBytes =
    "48 85 D2 0F 84 ?? ?? ?? ?? 55 53 56 57 41 54 48 8B EC 48 83 EC 70 4D 8B E1 41 0F B6 D8 48 8B FA";
// ASWATCharacter* USWATManager::..(door, team): whom that order goes to. It only looks.
constexpr std::uintptr_t kPickRva = 0x4DE27E0;
constexpr const char* kPickBytes = "48 89 54 24 10 55 53 56 48 8D 6C 24 B9 48 81 EC E0 00 00 00";
// void UToggleDoorActivity::..(): the officer is at the door and sets about it.
constexpr std::uintptr_t kSetAboutRva = 0x4DDA730;
constexpr const char* kSetAboutBytes = "48 89 5C 24 18 55 56 57 48 8D 6C 24 B9 48 81 EC E0 00 00 00 48 8B F9";
constexpr std::uintptr_t kActivityCharacter = 0x208;  // UBaseActivity: whose it is
constexpr std::uintptr_t kActivityDoor = 0x240;       // UDoorInteractionActivity
constexpr std::uintptr_t kActivityOpens = 0x2B0;      // UToggleDoorActivity: bit 0, to open and not to close

constexpr double kReachSeconds = 4.0;    // from setting about it to the hand on the door, at most
constexpr double kAsideSeconds = 1.2;    // for those in the way to be out of it
constexpr double kStuckSeconds = 0.4;    // of not getting anywhere, before they are moved
constexpr double kSwingSeconds = 1.0;    // the leaf is on its way
constexpr float kFarthestStep = 200.0f;  // cm
constexpr float kSpare = 6.0f;           // cm beyond what the leaf keeps off them
constexpr float kSlideSpeed = 200.0f;    // cm/s, of one moved
constexpr float kLeast = 8.0f;           // degrees: with less room than this it stays shut
constexpr float kStorey = 150.0f;        // cm

using OpenFn = float(__fastcall*)(void* door, void* who, std::uint8_t instant, std::uint8_t handle, std::uint8_t noClose);
using GiveOpenFn = std::uint64_t(__fastcall*)(void* manager, void* door, std::uint8_t team, void* where);
using PickFn = void*(__fastcall*)(void* manager, void* door, std::uint8_t team);
using SetAboutFn = std::uint64_t(__fastcall*)(void* activity);
OpenFn g_open = nullptr;
GiveOpenFn g_giveOpen = nullptr;
PickFn g_pick = nullptr;
SetAboutFn g_setAbout = nullptr;

// Something of the game's kept across frames.
template <class T>
struct Kept {
    T* object = nullptr;
    int index = -1;  // object table slot: tells a recycled pointer from the original

    Kept() = default;
    explicit Kept(T* o) : object(o), index(o->Index) {}
    bool Is(const void* other) const { return object == other && Alive(); }
    bool Alive() const { return object && game::IsAlive(object, index); }
};

// An officer told to pull this door, from the order to their hand on it.
struct Told {
    Kept<Character> who;
    Kept<SDK::ADoor> door;
    Kind kind = Kind::None;
    double reaching = -1;  // set about it then; negative: on their way
};
std::vector<Told> g_told;
Kind g_ordering = Kind::None;

struct Aside {
    neoai::Vec3 from, to;
    double since = 0;
};

// A pull of one leaf. Of a double door there are two, each its own.
struct Job {
    Kept<Character> who;
    Kept<SDK::ADoor> door;
    Kind kind = Kind::None;
    bool instant = false, handle = true, noClose = true;  // the game's own arguments
    neoai::door::Leaf leaf;
    double began = 0, last = 0;
    double opened = -1;  // the leaf was sent on its way then; negative: not yet
    std::unordered_map<neoai::ActorId, Aside> aside;
};
std::list<Job> g_jobs;
bool g_opening = false;  // the game's opening, asked for here

template <class Body>
bool Guarded(Body&& body) {
    using Type = std::remove_reference_t<Body>;
    return Guard(
        [](void* context) {
            (*static_cast<Type*>(context))();
            return true;
        },
        &body);
}

template <class T>
T At(const void* object, std::uintptr_t offset) {
    return *reinterpret_cast<const T*>(static_cast<const std::uint8_t*>(object) + offset);
}

bool On() { return Cfg().aiDoorPull && director::Changing(); }

SDK::ADoor* AsDoor(const SDK::UObject* object) {
    return game::IsAlive(object) && game::IsA(object, SDK::ADoor::StaticClass())
               ? const_cast<SDK::ADoor*>(static_cast<const SDK::ADoor*>(object))
               : nullptr;
}

// Whether the leaf can come towards someone now: what stands in the way of that is for the
// game's own opening to find out.
bool Comes(SDK::ADoor* door, Kind kind) {
    if (door->bOneWay || door->IsLocked() || door->IsDoorBroken() || door->GetAttachedWedge()) return false;
    const float target = std::fabs(doorleaf::Target(door));
    return kind == Kind::Ajar ? target <= doorleaf::kShut : target <= std::fabs(door->IncrementAngle) + 0.5f;
}

float Degrees(const Job& job) {
    return std::fabs(job.kind == Kind::Ajar ? job.door.object->IncrementAngle : job.door.object->MaxOpenClose);
}

bool Start(Character* who, SDK::ADoor* door, Kind kind, bool instant, bool handle, bool noClose) {
    if (std::any_of(g_jobs.begin(), g_jobs.end(), [&](const Job& job) { return job.door.Is(door); })) return true;
    if (!Comes(door, kind) || traps::Refuses(door, who, "pulling")) return false;
    Job job;
    job.who = Kept<Character>(who);
    job.door = Kept<SDK::ADoor>(door);
    job.kind = kind;
    job.instant = instant;
    job.handle = handle;
    job.noClose = noClose;
    job.leaf = doorleaf::LeafOf(door, game::Location(who));
    if (!(job.leaf.width > 0)) return false;
    job.began = job.last = game::Time(game::World());
    g_jobs.push_back(job);
    Log("Doors: %s is pulling %s %s", game::Name(who).c_str(), game::Name(door).c_str(),
        kind == Kind::Ajar ? "ajar" : "open");
    return true;
}

// Where they stand if the leaf could hit them there.
bool InReach(const Job& job, const Agent& agent, neoai::Vec3& at) {
    if (agent.down || !game::IsAlive(agent.actor, agent.index)) return false;
    at = game::Location(agent.actor);
    return std::fabs(at.z - job.leaf.hinge.z) < kStorey &&
           neoai::door::Beside(job.leaf, at, doorleaf::Room(agent.actor));
}

// Those of the puller's side in the leaf's way walk out of it, facing as they were. True when
// nobody has to any more. The player is never moved: the leaf stops short of them.
bool Clear(Job& job, const Agent& puller, const Roster& roster, double now) {
    // Out of the way of both leaves of a pair, or one would send them into the other's.
    std::vector<neoai::door::Leaf> leaves{job.leaf};
    for (const Job& other : g_jobs) {
        if (&other != &job && other.who.object == job.who.object) leaves.push_back(other.leaf);
    }
    const float degrees = Degrees(job);
    const float seconds = std::clamp(static_cast<float>(now - job.last), 0.0f, 0.1f);
    bool clear = true;
    for (const Agent* agent : roster.All()) {
        neoai::Vec3 at;
        if (!agent->ai || agent->role != puller.role || agent->compliant || !InReach(job, *agent, at)) continue;
        const float room = doorleaf::Room(agent->actor);
        if (neoai::door::Clearance(leaves, at, degrees) >= room) continue;
        const auto [found, fresh] = job.aside.try_emplace(agent->id);
        Aside& aside = found->second;
        if (fresh) {
            const neoai::Vec3 step = neoai::door::StepClear(leaves, at, degrees, room + kSpare, kFarthestStep);
            aside = {at, {at.x + step.x, at.y + step.y, at.z}, now};
        }
        const float x = aside.to.x - at.x, y = aside.to.y - at.y;
        const float left = std::hypot(x, y);
        if (left < 3.0f) continue;  // as far as it goes: the leaf stops short of them
        clear = false;
        const float gone = std::hypot(at.x - aside.from.x, at.y - aside.from.y);
        if (now - aside.since > kStuckSeconds && gone < 15.0f + kSlideSpeed * static_cast<float>(now - aside.since - kStuckSeconds)) {
            // Something of the game's keeps them where they are. Swept: walls and people stop it.
            const float by = std::min(left, kSlideSpeed * seconds);
            SDK::FHitResult hit{};
            agent->actor->K2_AddActorWorldOffset(game::ToGame({x / left * by, y / left * by, 0}), true, &hit, false);
        } else {
            agent->actor->AddMovementInput(game::ToGame({x / left, y / left, 0}), 1.0f, true);
        }
    }
    return clear;
}

// The game opens or peeks the door as ever, away from them; the angle it chose is then turned
// about before the leaf has moved, and no wider than leaves everyone on this side clear.
bool Send(Job& job, const Roster& roster) {
    SDK::ADoor* door = job.door.object;
    if (!Comes(door, job.kind)) return false;
    const float degrees = Degrees(job);
    float room = degrees;
    for (const Agent* agent : roster.All()) {
        neoai::Vec3 at;
        if (!InReach(job, *agent, at)) continue;
        room = std::min(room, neoai::door::RoomToSwing({job.leaf}, at, degrees, doorleaf::Room(agent->actor)));
    }
    if (room < std::min(kLeast, degrees)) {
        Log("Doors: %s has no room to come (%.0f degrees)", game::Name(door).c_str(), room);
        return false;
    }
    const float before = doorleaf::Target(door);
    AsTheGame(
        [](void* context) {
            auto* j = static_cast<Job*>(context);
            SDK::ADoor* leaf = j->door.object;
            g_opening = true;
            if (j->kind == Kind::Ajar) leaf->PeekDoor(j->who.object, leaf->IncrementAngle, true);
            else leaf->OpenDoor(j->who.object, j->instant, j->handle, j->noClose);
            g_opening = false;
        },
        &job);
    if (!job.door.Alive()) return false;
    const float after = doorleaf::Target(door);
    if (!doorleaf::TargetKnown(door)) {
        LogAlways("Doors: the door's target angle is not where it is expected; left as the game has it");
        return false;
    }
    float turned = neoai::door::Towards(before, after);
    if (turned == after) return false;  // the game would not move it
    turned = std::copysign(std::max(std::min(std::fabs(turned), room), std::fabs(before)), turned);
    doorleaf::Target(door) = turned;
    if (job.kind == Kind::Ajar) doors::KeepAjar(door, turned);
    Log("Doors: %s pulled %s %s: target %.0f in place of %.0f", game::Name(job.who.object).c_str(),
        game::Name(door).c_str(), job.kind == Kind::Ajar ? "ajar" : "open", turned, after);
    return true;
}

// One frame of a pull. True when it is over.
bool Drive(Job& job, const Roster& roster, double now) {
    if (!job.door.Alive() || !job.who.Alive() || now < job.last) return true;
    const Agent* puller = roster.Find(job.who.object);
    if (!puller || puller->down || puller->compliant) return true;
    if (job.opened >= 0 && now - job.opened > kSwingSeconds) return true;
    const bool clear = Clear(job, *puller, roster, now);
    job.last = now;
    if (job.opened >= 0 || (!clear && now - job.began < kAsideSeconds)) return false;
    if (!Send(job, roster)) return true;
    job.opened = now;
    return false;
}

// The leaf itself or the other of its pair: their hand opens both.
bool Same(const Told& told, SDK::ADoor* door) {
    return told.door.Is(door) || (told.door.Alive() && told.door.object->DriveSubDoor == door) ||
           (told.door.Alive() && door->DriveSubDoor == told.door.object);
}

float __fastcall OpenDetour(void* door, void* who, std::uint8_t instant, std::uint8_t handle, std::uint8_t noClose) {
    if (traps::Refuses(door, who, "opening")) return doorleaf::Target(static_cast<SDK::ADoor*>(door));
    bool ours = false;
    if (door && who && !g_opening && !g_told.empty()) {
        Guarded([&] {
            if (!On()) return;
            auto* leaf = static_cast<SDK::ADoor*>(door);
            const double now = game::Time(game::World());
            for (const Told& told : g_told) {
                if (!told.who.Is(who) || told.reaching < 0 || now - told.reaching > kReachSeconds || !Same(told, leaf)) continue;
                ours = Start(told.who.object, leaf, told.kind, instant != 0, handle != 0, noClose != 0);
                return;
            }
        });
    }
    // Nothing moves yet: they are to step out of its way first, and Frame then opens it.
    if (ours) return doorleaf::Target(static_cast<SDK::ADoor*>(door));
    const float before = door ? doorleaf::Target(static_cast<SDK::ADoor*>(door)) : 0.0f;
    const float result = g_open(door, who, instant, handle, noClose);
    // Pushed at somebody it will not stay open (doorforce.h). A pull is turned about after this.
    if (door && who && !g_opening) {
        doorforce::Opened(static_cast<SDK::ADoor*>(door), static_cast<Character*>(who), before);
    }
    return result;
}

std::uint64_t __fastcall GiveOpenDetour(void* manager, void* door, std::uint8_t team, void* where) {
    Character* who = nullptr;
    if (manager && door) {
        Guarded([&] {
            // A later order for the same door takes the place of the earlier.
            std::erase_if(g_told, [&](const Told& told) { return !told.who.Alive() || told.door.object == door; });
            if (g_ordering != Kind::None && On()) who = static_cast<Character*>(g_pick(manager, door, team));
        });
    }
    const std::uint64_t result = g_giveOpen(manager, door, team, where);
    if (who) {
        Guarded([&] {
            if (!game::IsAlive(who)) return;
            std::erase_if(g_told, [&](const Told& told) { return told.who.object == who; });
            Told told;
            told.who = Kept<Character>(who);
            told.door = Kept<SDK::ADoor>(static_cast<SDK::ADoor*>(door));
            told.kind = g_ordering;
            g_told.push_back(told);
            Log("Doors: %s is told to pull %s %s", game::Name(who).c_str(), game::Name(told.door.object).c_str(),
                told.kind == Kind::Ajar ? "ajar" : "open");
        });
    }
    return result;
}

std::uint64_t __fastcall SetAboutDetour(void* activity) {
    if (activity && !g_told.empty()) {
        Guarded([&] {
            const void* who = At<void*>(activity, kActivityCharacter);
            const void* door = At<void*>(activity, kActivityDoor);
            const bool opens = (At<std::uint8_t>(activity, kActivityOpens) & 1) != 0;
            for (Told& told : g_told) {
                if (opens && told.who.Is(who) && told.door.Is(door)) told.reaching = game::Time(game::World());
            }
        });
    }
    return g_setAbout(activity);
}

}  // namespace

void InstallHooks() {
    // An order needs all of them; a suspect's own pull needs none.
    g_pick = reinterpret_cast<PickFn>(Code(kPickRva, kPickBytes, "whom a door order goes to"));
    if (!g_pick) return;
    if (!Hook(kOpenRva, kOpenBytes, reinterpret_cast<void*>(&OpenDetour), reinterpret_cast<void**>(&g_open),
              "a door's opening") ||
        !Hook(kSetAboutRva, kSetAboutBytes, reinterpret_cast<void*>(&SetAboutDetour),
              reinterpret_cast<void**>(&g_setAbout), "an officer setting about a door")) {
        return;
    }
    Hook(kGiveOpenRva, kGiveOpenBytes, reinterpret_cast<void*>(&GiveOpenDetour), reinterpret_cast<void**>(&g_giveOpen),
         "the order to open a door");
}

void Frame(SDK::UWorld*, const Roster& roster, double now, bool changing) {
    g_opening = false;
    // Switched off with one of them at the door: they open it as the game has it.
    if (!changing || !Cfg().aiDoorPull) {
        std::list<Job> left;
        left.swap(g_jobs);
        g_told.clear();
        for (Job& job : left) {
            if (job.opened >= 0 || !job.door.Alive() || !job.who.Alive()) continue;
            AsTheGame(
                [](void* context) {
                    auto* j = static_cast<Job*>(context);
                    if (j->kind == Kind::Ajar) j->door.object->PeekDoor(j->who.object, j->door.object->IncrementAngle, true);
                    else j->door.object->OpenDoor(j->who.object, j->instant, j->handle, j->noClose);
                },
                &job);
        }
        return;
    }
    std::erase_if(g_told, [&](const Told& told) {
        return !told.who.Alive() || !told.door.Alive() || (told.reaching >= 0 && now - told.reaching > kReachSeconds);
    });
    for (auto job = g_jobs.begin(); job != g_jobs.end();) {
        job = Drive(*job, roster, now) ? g_jobs.erase(job) : std::next(job);
    }
}

void Reset() {
    g_jobs.clear();
    g_told.clear();
    g_opening = false;
}

const char* Words(Kind kind) { return kind == Kind::Ajar ? "Pull Door Ajar" : "Pull Door Open"; }

Kind KindOf(const std::string& words) {
    return words == Words(Kind::Ajar) ? Kind::Ajar : words == Words(Kind::Open) ? Kind::Open : Kind::None;
}

bool Orderable(const SDK::UObject* door) {
    if (!g_giveOpen || !Cfg().aiDoorPull) return false;
    const SDK::ADoor* leaf = AsDoor(door);
    return !leaf || !(leaf->bOneWay || (game::IsAlive(leaf->DriveSubDoor) && leaf->DriveSubDoor->bOneWay));
}

Ordered::Ordered(Kind kind) : last_(g_ordering) { g_ordering = kind; }
Ordered::~Ordered() { g_ordering = last_; }

bool Wanted(const Roster& roster, const Agent& agent, SDK::ADoor* door, bool ajar, double now) {
    const Kind kind = ajar ? Kind::Ajar : Kind::Open;
    if (!On() || !Comes(door, kind)) return false;
    Job job;  // only to ask who is in its way
    job.door = Kept<SDK::ADoor>(door);
    job.kind = kind;
    job.leaf = doorleaf::LeafOf(door, agent.location);
    neoai::door::Choice choice;
    choice.skill = agent.skill;
    choice.ajar = ajar;
    for (const Agent* other : roster.All()) {
        neoai::Vec3 at;
        if (other == &agent || other->role != agent.role || !InReach(job, *other, at)) continue;
        choice.crowded |= neoai::door::Clearance({job.leaf}, at, Degrees(job)) < doorleaf::Room(other->actor);
    }
    choice.seed = neoai::MixSeed(neoai::MixSeed(agent.id, static_cast<std::uint64_t>(door->Index)),
                                 static_cast<std::uint64_t>(now * 10));
    return neoai::door::Pulls(choice);
}

bool Possible(SDK::ADoor* door) { return On() && Comes(door, Kind::Open); }

bool Begin(const Agent& agent, SDK::ADoor* door, Kind kind) {
    return On() && kind != Kind::None && Start(agent.actor, door, kind, false, true, false);
}

bool Busy(const SDK::ADoor* door) {
    return std::any_of(g_jobs.begin(), g_jobs.end(), [door](const Job& job) { return job.door.object == door; });
}

}  // namespace mod::doorpull
