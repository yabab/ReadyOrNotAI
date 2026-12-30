#include "traps.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include <neoai/door.h>

#include "agents.h"
#include "config.h"
#include "director.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "natives.h"
#include "parts.h"
#include "rooms.h"

namespace mod::traps {
namespace {

using neoai::Vec3;
using parts::Part;
using Trap = SDK::ATrapActorAttachedToDoor;

// bool ATrapActorAttachedToDoor::..(character): whether somebody in its wire sets it off. The game
// has let its AI officers off before it asks, and nobody else.
constexpr std::uintptr_t kWireRva = 0x4A4F7E0;
constexpr const char* kWireBytes =
    "48 89 5C 24 08 57 48 83 EC 70 48 8B DA 48 8B F9 48 85 D2 0F 84 1A 01 00 00 48 8B 89 78 03 00 00";
// void ATrapActor::OnTrapDisarmed(by) and ::OnTrapTriggered(by), as the game raises them: a
// Blueprint's version of either too, which the SDK's call would pass over. Each is the same code but
// for the event it names, so that is among the bytes.
constexpr std::uintptr_t kDisarmedRva = 0x496DB10;
constexpr const char* kDisarmedBytes =
    "48 89 5C 24 10 57 48 83 EC 20 48 8B 01 48 8B F9 48 89 54 24 30 48 8B 15 7C 1E 4D 04 48 8B 98 68 02 00 00";
constexpr std::uintptr_t kTriggeredRva = 0x496DB90;
constexpr const char* kTriggeredBytes =
    "48 89 5C 24 10 57 48 83 EC 20 48 8B 01 48 8B F9 48 89 54 24 30 48 8B 15 14 1E 4D 04 48 8B 98 68 02 00 00";
// void UScoringComponent::..(only enabled, tell the player, words, .., ..): gives its points.
constexpr std::uintptr_t kPointsRva = 0x4C050E0;
constexpr const char* kPointsBytes =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 40 49 8B F9 41 0F B6 F0 0F B6 EA 48 8B D9";
// TSubclassOf<UNavigationQueryFilter> UFlankingCombatMove::..(): its route rules. Of the stock
// suspects' moves only this one's let a trapped door be taken. A few bytes long, so all of them.
constexpr std::uintptr_t kFlankRulesRva = 0x4D06B30;
constexpr const char* kFlankRulesBytes =
    "40 53 48 83 EC 20 48 8B DA E8 22 F9 BF FF 48 89 03 48 8B C3 48 83 C4 20 5B C3";

constexpr double kLookEvery = 0.5;
constexpr double kSayEvery = 10.0;     // s: the same of the same suspect
constexpr float kWayThrough = 80.0f;   // cm: a path this near a trap goes through its door
constexpr float kStorey = 150.0f;      // cm
// As the game has its officers do it.
constexpr float kStandOff = 25.0f;     // cm from the trap, on their own side
constexpr float kLookPast = 30.0f;     // cm beyond it
constexpr float kCrack = 15.0f;        // degrees: the door, to reach a trap on its far side
constexpr double kWorkSeconds = 8.77;  // the animation, at an officer's pace
// ...and what is allowed for on the way.
constexpr float kNear = 30.0f, kReach = 110.0f;  // cm from there: near enough, and still in reach
constexpr double kStepSeconds = 1.5;
constexpr double kForgotten = 3.0;     // s with nobody driving it: over
constexpr double kBlend = 0.25;        // s before its end the animation begins to let go

using WireFn = std::uint64_t(__fastcall*)(void* trap, void* who);
using EventFn = void(__fastcall*)(void* trap, void* who);
using PointsFn = void(__fastcall*)(void* scoring, std::uint8_t onlyEnabled, std::uint8_t tell, void* words, float a, int b);
using RulesFn = SDK::UClass**(__fastcall*)(void* move, SDK::UClass** out);
WireFn g_wire = nullptr;
EventFn g_disarmed = nullptr;
EventFn g_triggered = nullptr;
PointsFn g_points = nullptr;
RulesFn g_flankRules = nullptr;
bool g_quietly = false;  // a suspect is taking a trap off: no message to the player

template <class T>
struct Kept {
    T* object = nullptr;
    int index = -1;  // object table slot: tells a recycled pointer from the original

    Kept() = default;
    explicit Kept(T* o) : object(o), index(o->Index) {}
    bool Alive() const { return object && game::IsAlive(object, index); }
};

struct Trapped {
    Kept<SDK::ADoor> door;
    Vec3 at;  // of the trap
};
std::vector<Kept<SDK::ADoor>> g_doors;  // of the level
std::vector<Trapped> g_live;
double g_nextLook = -1, g_lastFrame = -1;

struct Job {
    Kept<SDK::ADoor> door;
    Kept<Trap> trap;
    Vec3 stand, look;
    float pace = 1;
    double since = 0, last = 0;
    Kept<SDK::UAnimMontage> work;  // none yet: stepping up to it
    double ends = 0;
};
std::unordered_map<neoai::ActorId, Job> g_jobs;
std::unordered_map<const void*, double> g_said;

bool Active() { return Cfg().ownTraps && director::Changing(); }

float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

bool IsSuspect(const void* who) {
    const auto* object = static_cast<const SDK::UObject*>(who);
    return game::IsAlive(object) && game::IsA(object, SDK::ASuspectCharacter::StaticClass());
}

bool Live(const Trap* trap) { return game::IsAlive(trap) && trap->TrapStatus == SDK::ETrapState::TS_Live; }

// Once in a while for each of them: the hooks are asked every frame.
bool SayNow(const void* who) {
    const double now = game::Time(game::World());
    const auto [found, fresh] = g_said.try_emplace(who, now);
    if (!fresh && now >= found->second && now - found->second < kSayEvery) return false;
    found->second = now;
    return true;
}

SDK::ACyberneticCharacter* CharacterOf(const Agent& agent) { return static_cast<SDK::ACyberneticCharacter*>(agent.actor); }

SDK::UAnimInstance* AnimOf(const Agent& agent) {
    auto* mesh = static_cast<SDK::ACharacter*>(agent.actor)->Mesh;
    SDK::UAnimInstance* anim = game::IsAlive(mesh) ? mesh->GetAnimInstance() : nullptr;
    return game::IsAlive(anim) ? anim : nullptr;
}

// How near the straight walk from `a` to `b` comes to `at`, on its floor.
bool Passes(const Vec3& a, const Vec3& b, const Vec3& at) {
    const float x = b.x - a.x, y = b.y - a.y;
    const float length = x * x + y * y;
    const float share = length > 1 ? std::clamp(((at.x - a.x) * x + (at.y - a.y) * y) / length, 0.0f, 1.0f) : 0.0f;
    const Vec3 near_{a.x + x * share, a.y + y * share, a.z + (b.z - a.z) * share};
    return Flat(near_, at) < kWayThrough && std::fabs(near_.z - at.z) < kStorey;
}

// ---- Hooks ---------------------------------------------------------------------------------------

// Whatever led them there, they step over their own wire: it is the police it is meant for.
std::uint64_t __fastcall WireDetour(void* trap, void* who) {
    const std::uint64_t answer = g_wire(trap, who);
    if (!(answer & 0xFF) || !who || !Active()) return answer;
    bool theirs = false;
    parts::Run(Part::Doors, "a suspect in a trap's wire", [&] {
        if (!IsSuspect(who) || !Live(static_cast<const Trap*>(trap))) return;
        theirs = true;
        if (SayNow(who)) {
            Log("Traps: %s steps over the wire of %s, their own side's", game::Name(static_cast<SDK::UObject*>(who)).c_str(),
                game::Name(static_cast<SDK::UObject*>(trap)).c_str());
        }
    });
    return theirs ? 0 : answer;
}

// Only told of: what sets one off is the game's to say.
void __fastcall TriggeredDetour(void* trap, void* who) {
    parts::Run(Part::Doors, "a trap going off", [&] {
        const auto* by = static_cast<const SDK::UObject*>(who);
        Log("Traps: %s goes off, by %s%s", game::Name(static_cast<SDK::UObject*>(trap)).c_str(),
            game::IsAlive(by) ? game::Name(by).c_str() : "nobody", IsSuspect(who) ? ", A SUSPECT" : "");
    });
    g_triggered(trap, who);
}

void __fastcall PointsDetour(void* scoring, std::uint8_t onlyEnabled, std::uint8_t tell, void* words, float a, int b) {
    g_points(scoring, onlyEnabled, g_quietly ? std::uint8_t{0} : tell, words, a, b);
}

SDK::UClass** __fastcall FlankRulesDetour(void* move, SDK::UClass** out) {
    SDK::UClass** const answer = g_flankRules(move, out);
    if (!g_live.empty() && Active()) {
        parts::Run(Part::Doors, "a flanking suspect's route rules",
                   [&] { *out = SDK::UNavQuery_Suspect::StaticClass(); });
    }
    return answer;
}

// ---- Taking one off --------------------------------------------------------------------------------

bool StartWork(const Agent& agent, Job& job, double now) {
    static const SDK::FName row = game::MakeName(L"tp_swt_disarmtrap");
    SDK::UAnimMontage* work = CharacterOf(agent)->PlayMontageFromTableWithFocalPoint(row, game::ToGame(job.look));
    if (!game::IsAlive(work)) return false;
    if (auto* anim = AnimOf(agent)) anim->Montage_SetPlayRate(work, job.pace);
    job.work = Kept<SDK::UAnimMontage>(work);
    const double seconds = work->GetPlayLength() > 1 ? work->GetPlayLength() : kWorkSeconds;
    job.ends = now + seconds / job.pace - kBlend;
    Log("Traps: %s sets about the trap on %s, %.1f s", game::Name(agent.actor).c_str(),
        game::Name(job.door.object).c_str(), job.ends - now);
    return true;
}

Work Step(const Agent& agent, Job& job, double now) {
    if (!job.door.Alive() || !job.trap.Alive()) return Work::Failed;
    if (!Live(job.trap.object)) return Work::Done;
    if (!job.work.object) {
        const Vec3 at = game::Location(agent.actor);
        const float left = Flat(at, job.stand);
        if (left > kNear && now - job.since < kStepSeconds) {
            agent.actor->AddMovementInput(
                game::ToGame({(job.stand.x - at.x) / left, (job.stand.y - at.y) / left, 0}), 1.0f, true);
            return Work::Going;
        }
        return left <= kReach && StartWork(agent, job, now) ? Work::Going : Work::Failed;
    }
    if (now < job.ends) {
        // Hit, or something else played over it: not done.
        auto* anim = AnimOf(agent);
        return job.work.Alive() && anim && anim->Montage_IsPlaying(job.work.object) ? Work::Going : Work::Failed;
    }
    // The points for it are the player's, who could not have them otherwise, but not the message:
    // that would tell them what goes on behind the door.
    g_quietly = true;
    g_disarmed(job.trap.object, agent.actor);
    g_quietly = false;
    const bool off = !Live(job.trap.object);
    Log("Traps: %s %s the trap on %s", game::Name(agent.actor).c_str(), off ? "has taken off" : "cannot take off",
        game::Name(job.door.object).c_str());
    return off ? Work::Done : Work::Failed;
}

}  // namespace

void InstallHooks() {
    Hook(kWireRva, kWireBytes, reinterpret_cast<void*>(&WireDetour), reinterpret_cast<void**>(&g_wire),
         "who sets off a trap's wire");
    Hook(kTriggeredRva, kTriggeredBytes, reinterpret_cast<void*>(&TriggeredDetour),
         reinterpret_cast<void**>(&g_triggered), "a trap going off");
    Hook(kFlankRulesRva, kFlankRulesBytes, reinterpret_cast<void*>(&FlankRulesDetour),
         reinterpret_cast<void**>(&g_flankRules), "a flanking suspect's route rules");
    // Without this hook the player would be told whenever a suspect does it: they then never do.
    if (Hook(kPointsRva, kPointsBytes, reinterpret_cast<void*>(&PointsDetour), reinterpret_cast<void**>(&g_points),
             "the points for a trap")) {
        g_disarmed = reinterpret_cast<EventFn>(Code(kDisarmedRva, kDisarmedBytes, "a trap taken off"));
    }
}

void Frame(SDK::UWorld* world, double now, bool changing) {
    g_quietly = false;
    if (now < g_lastFrame) g_nextLook = -1;  // the clock was set back
    g_lastFrame = now;
    std::erase_if(g_jobs, [now](const auto& entry) { return std::fabs(now - entry.second.last) > kForgotten; });
    if (now < g_nextLook) return;
    g_nextLook = now + kLookEvery;
    if (g_doors.empty()) {
        SDK::TArray<SDK::AActor*> found;
        SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::ADoor::StaticClass(), &found);
        for (int i = 0; i < found.Num(); ++i) {
            if (game::IsAlive(found[i])) g_doors.emplace_back(static_cast<SDK::ADoor*>(found[i]));
        }
        if (g_doors.empty()) g_nextLook = now + 30.0;  // none, by the look of it
    }
    const std::size_t before = g_live.size();
    g_live.clear();
    for (const Kept<SDK::ADoor>& door : g_doors) {
        const Trap* trap = door.Alive() ? On(door.object) : nullptr;
        if (!trap) continue;
        g_live.push_back({door, game::Location(trap)});
        if (!changing || !Cfg().ownTraps || door.object->DoesSuspectKnowTrapState()) continue;
        // The game forgets it whenever a trap is set; with it known, its own suspects leave the door be.
        door.object->SetDoorTrapKnowledge(true, true);
        if (Cfg().trace || Cfg().stage) Log("Traps: the suspects know of the one on %s", game::Name(door.object).c_str());
    }
    if (g_live.size() != before) Log("Traps: %zu doors with a live one", g_live.size());
}

void Reset() {
    g_doors.clear();
    g_live.clear();
    g_jobs.clear();
    g_said.clear();
    g_nextLook = g_lastFrame = -1;
    g_quietly = false;
}

SDK::ATrapActorAttachedToDoor* On(const SDK::ADoor* door) {
    Trap* trap = door ? door->AttachedTrap : nullptr;
    return Live(trap) ? trap : nullptr;
}

bool Bars(const Agent& agent, const SDK::ADoor* door) {
    return (agent.role == neoai::Role::Suspect || agent.role == neoai::Role::Civilian) && Active() && On(door);
}

bool Refuses(const void* door, const void* who, const char* doing) {
    if (!door || !who || !Active()) return false;
    bool refused = false;
    parts::Run(Part::Doors, "a suspect at a trapped door", [&] {
        if (!On(static_cast<const SDK::ADoor*>(door)) || !IsSuspect(who)) return;
        refused = true;
        if (SayNow(who)) {
            Log("Traps: %s is kept from %s %s, which has their own side's trap on it",
                game::Name(static_cast<const SDK::UObject*>(who)).c_str(), doing,
                game::Name(static_cast<const SDK::UObject*>(door)).c_str());
        }
    });
    return refused;
}

float Toll(const Agent& agent, SDK::ADoor* door, bool pressing, float drive) {
    if (!Bars(agent, door)) return 0;
    neoai::door::Trapped trapped;
    trapped.skill = agent.skill;
    trapped.drive = drive;
    trapped.pressing = pressing && g_disarmed && agent.role == neoai::Role::Suspect;
    trapped.locked = door->IsLocked();
    trapped.seed = neoai::MixSeed(neoai::MixSeed(agent.id, 0x74726170ull), static_cast<std::uint64_t>(door->Index));
    return neoai::door::TrapToll(trapped);
}

std::vector<float> Tolls(const Agent& agent, const rooms::Building& building, bool pressing, float drive) {
    std::vector<float> tolls;
    if (g_live.empty() || !Active()) return tolls;
    for (std::size_t i = 0; i < building.ways.size(); ++i) {
        const rooms::Way& way = building.ways[i];
        if (!way.door || !game::IsAlive(way.door, way.doorIndex) || !Bars(agent, way.door)) continue;
        tolls.resize(building.ways.size(), 0.0f);
        tolls[i] = Toll(agent, way.door, pressing, drive);
    }
    return tolls;
}

SDK::TSubclassOf<SDK::UNavigationQueryFilter> Rules(const Agent& agent, const Vec3& goal) {
    if (g_live.empty() || !Active()) return {};
    SDK::UClass* rules = agent.role == neoai::Role::Suspect    ? SDK::UNavQuery_Suspect::StaticClass()
                         : agent.role == neoai::Role::Civilian ? SDK::UNavQuery_Civilian::StaticClass()
                                                               : nullptr;
    SDK::UWorld* world = game::World();
    if (!rules || !world) return {};
    const SDK::UNavigationPath* path = SDK::UNavigationSystemV1::FindPathToLocationSynchronously(
        world, agent.actor->K2_GetActorLocation(), game::ToGame(goal), agent.actor, {});
    if (!game::IsAlive(path)) return {};
    for (int i = 0; i + 1 < path->PathPoints.Num(); ++i) {
        const Vec3 a = game::ToCore(path->PathPoints[i]), b = game::ToCore(path->PathPoints[i + 1]);
        for (const Trapped& trapped : g_live) {
            if (!trapped.door.Alive() || !On(trapped.door.object) || !Passes(a, b, trapped.at)) continue;
            if (Cfg().trace || Cfg().stage) {
                Log("Traps: %s goes round %s", game::Name(agent.actor).c_str(), game::Name(trapped.door.object).c_str());
            }
            return rules;
        }
    }
    return {};
}

bool Begin(const Agent& agent, SDK::ADoor* door, double now) {
    Trap* trap = On(door);
    if (!g_disarmed || !trap) return false;
    for (const auto& [who, job] : g_jobs) {
        if (who != agent.id && job.trap.object == trap) return false;
    }
    const Vec3 at = game::Location(trap), ahead = game::Forward(trap);
    const float flat = std::hypot(ahead.x, ahead.y);
    if (flat < 0.5f) return false;
    // The trap faces the side it is on. From the other the door has to come open a little: less far
    // than sets it off.
    const bool near_ = door->IsActorSameSideAsTrap(agent.actor);
    if (!near_ && !door->IsOpen()) {
        if (door->IsLocked()) return false;
        const float most = 0.9f * std::fabs(door->IncrementAngle);
        door->PeekDoor(agent.actor, most > 1 ? std::min(kCrack, most) : kCrack, true);
        if (!Live(trap)) return false;
    }
    const float x = ahead.x / flat * (near_ ? 1.0f : -1.0f), y = ahead.y / flat * (near_ ? 1.0f : -1.0f);
    Job job;
    job.door = Kept<SDK::ADoor>(door);
    job.trap = Kept<Trap>(trap);
    job.stand = {at.x + x * kStandOff, at.y + y * kStandOff, at.z};
    job.look = {at.x - x * kLookPast, at.y - y * kLookPast, at.z};
    job.pace = std::max(neoai::door::DisarmPace(agent.skill, neoai::MixSeed(agent.id, static_cast<std::uint64_t>(now * 10))), 0.1f);
    job.since = job.last = now;
    g_jobs[agent.id] = job;
    return true;
}

Work Drive(const Agent& agent, double now) {
    const auto found = g_jobs.find(agent.id);
    if (found == g_jobs.end()) return Work::Failed;
    Job& job = found->second;
    job.last = now;
    const Work work = Step(agent, job, now);
    if (work == Work::Failed) Stop(agent);
    else if (work == Work::Done) g_jobs.erase(agent.id);
    return work;
}

bool LookAt(const Agent& agent, Vec3& at) {
    const auto found = g_jobs.find(agent.id);
    if (found == g_jobs.end()) return false;
    at = found->second.look;
    return true;
}

void Stop(const Agent& agent) {
    const auto found = g_jobs.find(agent.id);
    if (found == g_jobs.end()) return;
    const Job job = found->second;
    g_jobs.erase(found);
    if (!job.work.Alive() || !game::IsAlive(agent.actor, agent.index)) return;
    auto* anim = AnimOf(agent);
    if (anim && anim->Montage_IsPlaying(job.work.object)) agent.actor->StopAnimMontage(job.work.object);
    Log("Traps: %s leaves the trap on %s as it is", game::Name(agent.actor).c_str(),
        job.door.Alive() ? game::Name(job.door.object).c_str() : "a door");
}

}  // namespace mod::traps
