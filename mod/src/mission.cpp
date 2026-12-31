#include "mission.h"

#include <intrin.h>
#include <windows.h>

#include <algorithm>

#include <neoai/hunt.h>
#include <neoai/names.h>

#include "config.h"
#include "game.h"
#include "log.h"
#include "natives.h"
#include "parts.h"
#include "vip.h"

namespace mod::mission {
namespace {

// Hands out what the scoring made of the mission: cleared, soft cleared, failed.
constexpr std::uintptr_t kClearedRva = 0x4DC50C0;
constexpr const char* kClearedBytes = "48 89 74 24 18 4C 89 74 24 20 41 57 48 83 EC 20 4D 8B F0";
// The co-op mode's check whether the mission is over, which asks for that. Everybody else who
// asks (the results, the tablet) is to have the truth.
constexpr std::uintptr_t kCheckRva = 0x4BFBE20;
constexpr std::uintptr_t kCheckEnd = 0x4BFC160;
constexpr std::uintptr_t kReallocRva = 0xB8B370;
constexpr const char* kReallocBytes =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F1 41 8B D8 48 8B 0D";
// The co-op game state: 1 once leaving has been offered, 2 once it has been agreed to.
constexpr std::ptrdiff_t kLeaving = 0xA60;

using ClearedFn = void(__fastcall*)(bool* cleared, bool* softCleared, bool* failed);
ClearedFn g_cleared = nullptr;
bool g_open = false;  // the mission waits for the player to leave

SDK::AObjective* g_objective = nullptr;
int g_objectiveIndex = -1;
bool g_told = false;

SDK::ACoopGM* Mode(SDK::UWorld* world) {
    SDK::AGameModeBase* mode = world->AuthorityGameMode;
    if (!game::IsAlive(mode) || !game::IsA(mode, SDK::ACoopGM::StaticClass())) return nullptr;
    return static_cast<SDK::ACoopGM*>(mode);
}

bool Leaving(SDK::UWorld* world) {
    const SDK::ACoopGM* mode = Mode(world);
    if (mode && mode->bMissionExfiltrated) return true;
    const SDK::AReadyOrNotGameState* state = game::GameState(world);
    if (!state || !game::IsA(state, SDK::ACoopGS::StaticClass())) return false;
    return *reinterpret_cast<const int*>(reinterpret_cast<const std::uint8_t*>(state) + kLeaving) == 2;
}

// Not cleared, as far as ending the mission goes: the game then offers to leave, as it does when
// something is left undone, and waits.
void __fastcall ClearedDetour(bool* cleared, bool* softCleared, bool* failed) {
    const auto from = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    g_cleared(cleared, softCleared, failed);
    static const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (g_open && from >= base + kCheckRva && from < base + kCheckEnd) *cleared = false;
}

SDK::FText Text(const std::wstring& text) {
    return SDK::UKismetTextLibrary::Conv_StringToText(SDK::FString(text.c_str()));
}

// The engine's array, which only the engine can make longer.
bool Append(SDK::TArray<SDK::AObjective*>& list, SDK::AObjective* objective) {
    struct Raw {
        void* data;
        int num, max;
    };
    auto& raw = reinterpret_cast<Raw&>(list);
    if (raw.num >= raw.max) {
        using ReallocFn = void*(__fastcall*)(void*, std::size_t, std::uint32_t);
        static const auto grow = reinterpret_cast<ReallocFn>(Code(kReallocRva, kReallocBytes, "FMemory::Realloc"));
        if (!grow) return false;
        const int room = raw.num + 4;
        void* data = grow(raw.data, room * sizeof(void*), 0);
        if (!data) return false;
        raw.data = data;
        raw.max = room;
    }
    static_cast<SDK::AObjective**>(raw.data)[raw.num++] = objective;
    return true;
}

// Bringing out a VIP who is dead has failed. The game's own zone says so as well, where its
// list of whom to watch is filled in.
void FailEscort(SDK::UWorld* world) {
    const SDK::AReadyOrNotGameState* state = game::GameState(world);
    if (!state) return;
    for (int i = 0; i < std::min(state->MissionObjectives.Num(), 64); ++i) {
        SDK::AObjective* objective = state->MissionObjectives[i];
        if (game::IsAlive(objective) && neoai::names::Has(game::ClassName(objective), "VIP_Escort") &&
            objective->ObjectiveStatus == SDK::EObjectiveStatus::Objective_InProgress) {
            Log("mission: %s has failed", game::ClassName(objective).c_str());
            objective->ObjectiveFailed();
        }
    }
}

}  // namespace

void Tell(SDK::UWorld* world, const std::wstring& text) {
    const SDK::APawn* pawn = SDK::UGameplayStatics::GetPlayerPawn(world, 0);
    if (!game::IsAlive(pawn) || !game::IsA(pawn, SDK::APlayerCharacter::StaticClass())) return;
    SDK::UHumanCharacterHUD_V2* hud = static_cast<const SDK::APlayerCharacter*>(pawn)->HumanCharacterWidget_V2;
    if (game::IsAlive(hud)) hud->AddObjectivePopup(Text(text));
}

SDK::AObjective* AddObjective(SDK::UWorld* world, const std::wstring& name, const std::wstring& description) {
    SDK::AReadyOrNotGameState* state = game::GameState(world);
    if (!state) return nullptr;
    SDK::FTransform transform{};
    transform.Rotation.W = 1;
    transform.Scale3D.X = transform.Scale3D.Y = transform.Scale3D.Z = 1;
    SDK::AActor* actor = SDK::UGameplayStatics::BeginDeferredActorSpawnFromClass(
        world, SDK::AObjective::StaticClass(), transform, SDK::ESpawnActorCollisionHandlingMethod::AlwaysSpawn, nullptr,
        SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
    if (!game::IsA(actor, SDK::AObjective::StaticClass())) {
        LogAlways("The game would not have an objective added");
        return nullptr;
    }
    auto* objective = static_cast<SDK::AObjective*>(actor);
    objective->ObjectiveName = Text(name);
    objective->ObjectiveDescription = Text(description);
    // In progress to the end, it must not be one the mission is waiting for.
    if (game::IsAlive(objective->ScoringComponent)) {
        objective->ScoringComponent->ObjectiveLevel = SDK::EObjectiveLevel::TertiaryObjective;
        objective->ScoringComponent->bAutoAddToScorePool = 0;
    }
    SDK::UGameplayStatics::FinishSpawningActor(actor, transform, SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
    if (!Append(state->MissionObjectives, objective)) return nullptr;
    objective->Multicast_UnlockObjective();  // has the lists drawn again, and says it is there
    return objective;
}

std::string Status(SDK::UWorld* world) {
    std::string text;
    const SDK::AReadyOrNotGameState* state = game::GameState(world);
    for (int i = 0; state && i < std::min(state->MissionObjectives.Num(), 64); ++i) {
        const SDK::AObjective* objective = state->MissionObjectives[i];
        if (!game::IsAlive(objective)) continue;
        if (!text.empty()) text += ' ';
        text += game::ClassName(objective) + ':' + std::to_string(static_cast<int>(objective->ObjectiveStatus));
    }
    return text;
}

void InstallHooks() {
    Hook(kClearedRva, kClearedBytes, reinterpret_cast<void*>(&ClearedDetour), reinterpret_cast<void**>(&g_cleared),
         "HasClearedMission");
}

void Frame(SDK::UWorld* world, bool change) {
    const auto& vips = vip::All();
    const int lost = static_cast<int>(
        std::count_if(vips.begin(), vips.end(), [](const vip::Vip& v) { return v.fate == vip::Fate::Lost; }));
    const bool leaving = lost > 0 && Leaving(world);
    g_open = change && Cfg().vipHunt && neoai::hunt::StaysOpen(lost, leaving);
    if (g_open && !g_told) {
        g_told = true;
        if (std::any_of(vips.begin(), vips.end(),
                        [](const vip::Vip& v) { return v.stock && v.fate == vip::Fate::Lost; })) {
            FailEscort(world);
        }
        if (SDK::ACoopGM* mode = Mode(world)) mode->SetExfilEnabled(true);
        g_objective = AddObjective(world, L"Extract Manually",
                                   L"The VIP is lost. Return to the entry point and leave when you are ready.");
        if (g_objective) g_objectiveIndex = g_objective->Index;
        Log("mission: the VIP is lost, it stays open until the player leaves%s", g_objective ? "" : " (no objective)");
    }
    if (leaving && g_objective) {
        if (game::IsAlive(g_objective, g_objectiveIndex)) g_objective->ObjectiveCompleted();
        g_objective = nullptr;
    }
}

void Reset() {
    g_open = g_told = false;
    g_objective = nullptr;
    g_objectiveIndex = -1;
}

}  // namespace mod::mission
