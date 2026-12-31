#include "vip.h"

#include <intrin.h>
#include <windows.h>

#include <algorithm>
#include <optional>

#include <neoai/names.h>

#include "agents.h"
#include "config.h"
#include "director.h"
#include "game.h"
#include "log.h"
#include "natives.h"

namespace mod::vip {
namespace {

constexpr double kEverySeconds = 0.2;
constexpr float kNoLimit = 100000.0f;  // cm/s

std::vector<Vip> g_vips;
std::vector<neoai::Vec3> g_exits;
bool g_exitsRead = false;
double g_next = 0;

// bool AReadyOrNotCharacter::IsEscorting().
constexpr std::uintptr_t kEscortingRva = 0x4E9AD70;
constexpr const char* kEscortingBytes = "48 8B 81 88 12 00 00 48 85 C0 74 ?? 8B 40 08 A9 00 00 00 60";
// Where the player's tick asks that, to take x0.6 of the speed they walk at if so. Everything else
// that asks (what they may hold, how they look round, their hands) is to have the truth.
constexpr std::uintptr_t kPaceAskedRva = 0x4B677F4;
constexpr const char* kPaceAskedBytes =
    "E8 ?? ?? ?? ?? 84 C0 74 09 F3 44 0F 10 0D ?? ?? ?? ?? F3 45 0F 59 86 74 29 00 00";
constexpr std::uintptr_t kPaceAnswered = 5;  // the length of that call
// bool AReadyOrNotCharacter::CanBePickedUp(): what the prompt to carry somebody goes by.
constexpr std::uintptr_t kPickedUpRva = 0x4E83680;
constexpr const char* kPickedUpBytes = "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 84 C0 0F 85 ?? ?? ?? ?? 48 8B 03";
// bool AReadyOrNotCharacter::CanCarryCharacter(whom): asked again as they are picked up, by whoever.
constexpr std::uintptr_t kCarryRva = 0x4E84E30;
constexpr const char* kCarryBytes =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B DA 48 8B F9 48 85 D2 0F 84 ?? ?? ?? ?? 8B 42 08";

using AskFn = bool(__fastcall*)(const SDK::UObject* character);
using CarryFn = bool(__fastcall*)(const SDK::UObject* who, const SDK::UObject* whom);
AskFn g_escorting = nullptr, g_pickedUp = nullptr;
CarryFn g_carry = nullptr;
std::uintptr_t g_paceAnswer = 0;  // where that question of the player's tick returns to

// What the game does to the speed of whoever escorts somebody, as it was.
struct Burden {
    float most, share;
};
std::optional<Burden> g_burden;

bool __fastcall EscortingDetour(const SDK::UObject* character) {
    const auto from = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    if (g_burden && from == g_paceAnswer) return false;
    return g_escorting(character);
}

// VIPs walk out: over a shoulder nobody has them by the arm, and none of what escorting them sets off
// would happen.
bool OnFootOnly(const SDK::UObject* character) {
    return Cfg().vipHunt && director::Changing() &&
           std::any_of(g_vips.begin(), g_vips.end(), [&](const Vip& vip) { return vip.actor == character; });
}

bool __fastcall PickedUpDetour(const SDK::UObject* character) {
    return !OnFootOnly(character) && g_pickedUp(character);
}

bool __fastcall CarryDetour(const SDK::UObject* who, const SDK::UObject* whom) {
    return !OnFootOnly(whom) && g_carry(who, whom);
}

// The game takes its toll of the speed twice: by one number of its settings and a cap, for everyone,
// and once more for the player, in their tick.
void Unburden(bool lift) {
    if (lift == g_burden.has_value()) return;
    SDK::UEscortSetup* setup = SDK::UEscortSetup::GetDefaultObj();
    if (!setup) return;
    if (lift) {
        g_burden = Burden{setup->MaxEscortSpeed, setup->SpeedModificator};
        Log("escort: the game's x%.2f and %.0f cm/s at most are lifted, %s", g_burden->share, g_burden->most,
            g_paceAnswer ? "and the player's x0.60" : "but not the player's x0.60");
        setup->SpeedModificator = 1.0f;
        setup->MaxEscortSpeed = kNoLimit;
    } else {
        setup->SpeedModificator = g_burden->share;
        setup->MaxEscortSpeed = g_burden->most;
        g_burden.reset();
    }
}

// The game's own VIPs are safe once the objective of bringing them out is ticked.
bool BroughtOut(SDK::UWorld* world) {
    const SDK::AReadyOrNotGameState* state = game::GameState(world);
    if (!state) return false;
    for (int i = 0; i < std::min(state->MissionObjectives.Num(), 64); ++i) {
        const SDK::AObjective* objective = state->MissionObjectives[i];
        if (game::IsAlive(objective) && neoai::names::Has(game::ClassName(objective), "VIP_Escort") &&
            objective->ObjectiveStatus == SDK::EObjectiveStatus::Objective_Complete) {
            return true;
        }
    }
    return false;
}

Vip* Entry(neoai::ActorId id) {
    const auto it = std::find_if(g_vips.begin(), g_vips.end(), [&](const Vip& vip) { return vip.id == id; });
    return it == g_vips.end() ? nullptr : &*it;
}

void Add(const Agent& agent, bool stock) {
    Vip vip;
    vip.stock = stock;
    vip.id = agent.id;
    vip.actor = agent.actor;
    vip.index = agent.index;
    vip.name = game::Name(agent.actor);
    vip.location = agent.location;
    g_vips.push_back(vip);
    Log("vip: %s, %s", vip.name.c_str(), stock ? "the game's own" : "made one");
}

}  // namespace

const std::vector<Vip>& All() { return g_vips; }

const Vip* Find(neoai::ActorId id) { return Entry(id); }

bool Is(const Agent& agent) { return Entry(agent.id) != nullptr; }

bool Designate(Agent& agent) {
    if (!agent.ai || agent.role == neoai::Role::Swat || agent.role == neoai::Role::Player) return false;
    if (Is(agent)) return true;
    static_cast<SDK::ACyberneticCharacter*>(agent.actor)->bCanBeEscorted = 1;
    Add(agent, false);
    return true;
}

void MarkSafe(neoai::ActorId id) {
    if (Vip* vip = Entry(id); vip && vip->fate == Fate::Here) vip->fate = Fate::Safe;
}

const std::vector<neoai::Vec3>& Exits(SDK::UWorld* world) {
    if (g_exitsRead) return g_exits;
    g_exitsRead = true;
    SDK::TArray<SDK::AActor*> found;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::AActor::StaticClass(), &found);
    std::vector<neoai::Vec3> starts;
    for (int i = 0; i < found.Num(); ++i) {
        const SDK::AActor* actor = found[i];
        if (!game::IsAlive(actor)) continue;
        if (game::IsA(actor, SDK::APlayerStart::StaticClass())) starts.push_back(game::Location(actor));
        else if (neoai::names::Has(game::ClassName(actor), "EscortZone")) g_exits.push_back(game::Location(actor));
    }
    if (g_exits.empty()) g_exits = std::move(starts);
    return g_exits;
}

void Frame(SDK::UWorld* world, Roster& roster, double now, bool change) {
    Unburden(change && Cfg().escortSpeed);
    if (now < g_next && g_next - now <= kEverySeconds) return;
    g_next = now + kEverySeconds;

    for (const Agent* agent : roster.All()) {
        if (!agent->ai || (agent->role != neoai::Role::Suspect && agent->role != neoai::Role::Civilian)) continue;
        if (static_cast<const SDK::ACyberneticCharacter*>(agent->actor)->bCanBeEscorted && !Is(*agent)) {
            Add(*agent, true);
        }
    }
    if (g_vips.empty()) return;

    const bool out = BroughtOut(world);
    for (Vip& vip : g_vips) {
        if (vip.fate != Fate::Here) continue;
        const Agent* agent = roster.ById(vip.id);
        // Dead first: two of the maps tick the objective for a suspect "neutralised" by name.
        if (agent && agent->down) {
            vip.fate = Fate::Lost;
        } else if (out && vip.stock) {
            vip.fate = Fate::Safe;
        } else if (!agent || !game::IsAlive(vip.actor, vip.index)) {
            continue;  // not to be found just now
        }
        if (vip.fate != Fate::Here) {
            vip.escorted = false;
            Log("vip: %s is %s", vip.name.c_str(), vip.fate == Fate::Safe ? "safe" : "lost");
            continue;
        }
        vip.location = agent->location;
        const bool escorted = game::IsAlive(vip.actor->EscortedByCharacter);
        if (escorted && !vip.escorted) {
            ++vip.taken;
            vip.takenAt = now;
            Log("vip: %s is taken along by %s", vip.name.c_str(), game::Name(vip.actor->EscortedByCharacter).c_str());
        }
        vip.escorted = escorted;
    }
}

void Reset() {
    g_vips.clear();
    g_exits.clear();
    g_exitsRead = false;
    g_next = 0;
}

void InstallHooks() {
    void* asked = Code(kPaceAskedRva, kPaceAskedBytes, "the player's pace while escorting");
    if (asked && Hook(kEscortingRva, kEscortingBytes, reinterpret_cast<void*>(&EscortingDetour),
                      reinterpret_cast<void**>(&g_escorting), "whether somebody is escorting")) {
        g_paceAnswer = reinterpret_cast<std::uintptr_t>(asked) + kPaceAnswered;
    }
    Hook(kPickedUpRva, kPickedUpBytes, reinterpret_cast<void*>(&PickedUpDetour), reinterpret_cast<void**>(&g_pickedUp),
         "whether somebody can be picked up");
    Hook(kCarryRva, kCarryBytes, reinterpret_cast<void*>(&CarryDetour), reinterpret_cast<void**>(&g_carry),
         "whether somebody can be carried");
}

}  // namespace mod::vip
