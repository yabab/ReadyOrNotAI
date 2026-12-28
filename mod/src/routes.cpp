#include "routes.h"

#include <windows.h>

#include <string>
#include <vector>

#include "config.h"
#include "game.h"
#include "log.h"
#include "natives.h"
#include "parts.h"

namespace mod::routes {
namespace {

// ---- gates ------------------------------------------------------------------------------

// What of a gate stops a body and was not in the walking map.
struct Leaf {
    SDK::UPrimitiveComponent* part;
    int index;
};
std::vector<Leaf> g_leaves;
bool g_looked = false;

bool IsGate(const SDK::AActor* actor) {
    for (const SDK::UStruct* type = actor->Class; type; type = type->SuperStruct) {
        if (type->GetName().find("BreakableGate") != std::string::npos) return true;
    }
    return false;
}

void Look(SDK::UWorld* world) {
    SDK::TArray<SDK::AActor*> actors;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::AActor::StaticClass(), &actors);
    int gates = 0;
    for (int i = 0; i < actors.Num(); ++i) {
        const SDK::AActor* actor = actors[i];
        if (!game::IsAlive(actor) || !IsGate(actor)) continue;
        ++gates;
        const auto parts = actor->K2_GetComponentsByClass(SDK::UPrimitiveComponent::StaticClass());
        for (int p = 0; p < parts.Num(); ++p) {
            auto* part = static_cast<SDK::UPrimitiveComponent*>(parts[p]);
            if (!game::IsAlive(part) || part->bCanEverAffectNavigation) continue;
            if (part->GetCollisionEnabled() == SDK::ECollisionEnabled::NoCollision) continue;
            if (part->GetCollisionResponseToChannel(SDK::ECollisionChannel::ECC_Pawn) !=
                SDK::ECollisionResponse::ECR_Block) {
                continue;
            }
            g_leaves.push_back({part, part->Index});
        }
    }
    Log("Gates: %d, with %zu parts that stop a body and were not in the walking map", gates, g_leaves.size());
}

// The map takes a part in, or lets it go, as its collision changes.
void Put(SDK::UPrimitiveComponent* part, bool in) {
    const SDK::ECollisionEnabled was = part->GetCollisionEnabled();
    if (was == SDK::ECollisionEnabled::NoCollision) {  // broken: in no map either way
        part->bCanEverAffectNavigation = in;
        return;
    }
    if (in) part->bCanEverAffectNavigation = 1;
    part->SetCollisionEnabled(SDK::ECollisionEnabled::NoCollision);
    if (!in) part->bCanEverAffectNavigation = 0;  // after the map has let it go
    part->SetCollisionEnabled(was);
}

// ---- closed doors on a restrain job -----------------------------------------------------

// The game's ACyberneticController::GetNavQueryFilter: the class comes back through `out`.
using FilterFn = void*(__fastcall*)(SDK::ACyberneticController* self, SDK::UClass** out);
FilterFn g_filter = nullptr;
bool g_hooked = false;

SDK::UWorld* g_world = nullptr;
DWORD g_thread = 0;
bool g_in = false;
SDK::UClass* g_open = nullptr;  // route rules of the game's that let a closed door be taken
bool g_sought = false;

struct Job {
    const SDK::UObject* activity;
    const SDK::UObject* target;
    bool through;
};
std::vector<Job> g_jobs;

// What a set of rules says of an area: ruled out, or all but.
bool Bars(const SDK::UNavigationQueryFilter* rules, const char* name) {
    for (int i = 0; i < rules->Areas.Num(); ++i) {
        const auto& area = rules->Areas[i];
        const SDK::UClass* type = area.AreaClass;
        if (!type || type->GetName() != name) continue;
        return area.bIsExcluded || (area.bOverrideTravelCost && area.TravelCostOverride > 1e6f);
    }
    return false;
}

// Of the game's own route rules, the first that takes a closed door but no locked or trapped one.
void Seek() {
    for (int i = 0; i < SDK::UObject::GObjects->Num(); ++i) {
        SDK::UObject* object = SDK::UObject::GObjects->GetByIndex(i);
        if (!object || !object->IsA(SDK::UClass::StaticClass())) continue;
        auto* type = static_cast<SDK::UClass*>(object);
        const SDK::UObject* standard = type->ClassDefaultObject;
        if (!standard || !standard->IsA(SDK::UNavigationQueryFilter::StaticClass())) continue;
        const auto* rules = static_cast<const SDK::UNavigationQueryFilter*>(standard);
        const bool door = Bars(rules, "NavArea_ClosedDoor"), locked = Bars(rules, "NavArea_LockedDoor"),
                   trapped = Bars(rules, "NavArea_TrappedDoor");
        if (Cfg().trace || Cfg().stage) {
            Log("route rules %s: bar a closed door %d, a locked one %d, a trapped one %d",
                game::Name(type).c_str(), static_cast<int>(door), static_cast<int>(locked), static_cast<int>(trapped));
        }
        if (!g_open && !door && locked && trapped) g_open = type;
    }
    Log("Restrain jobs take closed doors by the rules of %s", g_open ? game::Name(g_open).c_str() : "none: they do not");
}

bool Floor(SDK::UWorld* world, const SDK::AActor* who, SDK::FVector& at) {
    SDK::FVector reach{};
    reach.X = reach.Y = 75;
    reach.Z = 250;
    return SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(world, who->K2_GetActorLocation(), &at, nullptr, {},
                                                                 reach);
}

// The length of the whole way by those rules, or -1 when there is none.
float Length(SDK::UWorld* world, const SDK::FVector& from, const SDK::FVector& to, SDK::AActor* who,
             SDK::UClass* rules) {
    SDK::UNavigationPath* path =
        SDK::UNavigationSystemV1::FindPathToLocationSynchronously(world, from, to, who, rules);
    if (!game::IsAlive(path) || path->IsPartial() || path->PathPoints.Num() < 2) return -1.0f;
    return path->GetPathLength();
}

// Whether this officer, on the job they are on, is to take a closed door.
bool Through(SDK::ACyberneticController* self, SDK::UClass* own) {
    SDK::UObject* doing = self->CurrentActivity;
    if (!game::IsAlive(doing) || !game::IsA(doing, SDK::UArrestTargetActivity::StaticClass())) return false;
    SDK::AActor* target = static_cast<SDK::UArrestTargetActivity*>(doing)->ArrestTarget;
    SDK::APawn* officer = self->K2_GetPawn();
    if (!game::IsAlive(target) || !game::IsAlive(officer) ||
        !game::IsA(officer, SDK::ASWATCharacter::StaticClass())) {
        return false;
    }
    for (const Job& job : g_jobs) {
        if (job.activity == doing && job.target == target) return job.through;
    }
    SDK::FVector from{}, to{};
    if (!Floor(g_world, officer, from) || !Floor(g_world, target, to)) return false;
    const float theirs = Length(g_world, from, to, officer, own);
    const float open = Length(g_world, from, to, officer, g_open);
    // Worth a door: nothing at all without it, or more than twice the walk and 10 m on top.
    const bool through = open >= 0 && (theirs < 0 || theirs > open * 2 + 1000);
    g_jobs.push_back({doing, target, through});
    if (through || Cfg().trace || Cfg().stage) {
        Log("restrain job of %s: %.0f cm by their rules, %.0f cm through closed doors%s",
            game::Name(officer).c_str(), theirs, open, through ? ", which they take" : "");
    }
    return through;
}

void* __fastcall FilterDetour(SDK::ACyberneticController* self, SDK::UClass** out) {
    void* const answer = g_filter(self, out);
    // Finding a way of our own comes back through here on some paths: once is enough.
    static bool busy = false;
    if (g_in && g_open && !busy && GetCurrentThreadId() == g_thread) {
        busy = true;
        parts::Run(parts::Part::Routes, "an officer's route rules", [&] {
            if (Through(self, *out)) *out = g_open;
        });
        busy = false;
    }
    return answer;
}

}  // namespace

void InstallHooks() {
    g_hooked = Hook(0x4B508E0,
                    "48 89 5C 24 08 57 48 83 EC 20 48 8B FA 48 8B D9 E8 4B 06 00 00 44 8D 40 FF 41 F6 C0 FA 0F 85 BD",
                    reinterpret_cast<void*>(&FilterDetour), reinterpret_cast<void**>(&g_filter), "route rules");
    if (!g_hooked) Log("A restrain job behind a gate may go the long way round: closed doors stay barred");
}

bool Hooked() {
    return g_hooked;
}

void Frame(SDK::UWorld* world, bool in) {
    g_world = world;
    g_thread = GetCurrentThreadId();
    if (!g_looked) {
        g_looked = true;
        Look(world);
    }
    // The rules come with the officers' blueprints, so they are in by now.
    if (!g_sought) {
        g_sought = true;
        Seek();
    }
    if (g_in == in) return;
    g_in = in;
    for (const Leaf& leaf : g_leaves) {
        if (game::IsAlive(leaf.part, leaf.index)) Put(leaf.part, in);
    }
}

void Reset() {
    g_leaves.clear();
    g_jobs.clear();
    g_looked = g_sought = g_in = false;
    g_open = nullptr;
}

}  // namespace mod::routes
