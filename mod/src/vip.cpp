#include "vip.h"

#include <algorithm>
#include <optional>

#include <neoai/names.h>

#include "agents.h"
#include "config.h"
#include "game.h"
#include "log.h"

namespace mod::vip {
namespace {

constexpr double kEverySeconds = 0.2;
constexpr float kNoLimit = 100000.0f;  // cm/s

std::vector<Vip> g_vips;
std::vector<neoai::Vec3> g_exits;
bool g_exitsRead = false;
double g_next = 0;

// What the game does to the speed of whoever escorts somebody, as it was.
struct Burden {
    float most, share;
};
std::optional<Burden> g_burden;

// The game multiplies the speed by one number of its settings and caps it at another.
void Unburden(bool lift) {
    if (lift == g_burden.has_value()) return;
    SDK::UEscortSetup* setup = SDK::UEscortSetup::GetDefaultObj();
    if (!setup) return;
    if (lift) {
        g_burden = Burden{setup->MaxEscortSpeed, setup->SpeedModificator};
        Log("escort: the game's x%.2f and %.0f cm/s at most are lifted", g_burden->share, g_burden->most);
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

}  // namespace mod::vip
