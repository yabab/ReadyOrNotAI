#include "natives.h"

#include <MinHook.h>
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

#include <neoai/core.h>

#include "ammotypes.h"
#include "breachthrow.h"
#include "charge.h"
#include "config.h"
#include "crouch.h"
#include "halfup.h"
#include "director.h"
#include "doorforce.h"
#include "doorpull.h"
#include "hiding.h"
#include "resolve.h"
#include "traps.h"
#include "vip.h"
#include "fire.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "orders.h"
#include "parity.h"
#include "sdk.h"
#include "weapons.h"
#include "wounds.h"

namespace mod {
namespace {

// bool UBaseCombatActivity::TryFireWeapon(AActor* target, bool infiniteAmmo): one round at
// most, behind the game's ammunition, cooldown, weapon-up, time-on-target and low-ready
// gates. All AI fire goes through it.
constexpr std::uintptr_t kTryFireRva = 0x4D02610;
constexpr const char* kTryFireBytes =
    "48 8B C4 48 89 58 10 55 56 57 41 56 41 57 48 8D A8 ?? ?? ?? ?? 48 81 EC B0 01 00 00 48 83 B9 ?? ?? ?? ?? 00";
// bool UBaseCombatActivity::ComputeAimAndTrace(AActor* target). TryFireWeapon calls it last,
// after its gates, so this is the moment a suspect's, civilian's or SWAT member's shot would
// really go out. It leaves the shot's line in the character's cached trace; returning false
// means no shot.
constexpr std::uintptr_t kAimRva = 0x4CFDB50;
constexpr const char* kAimBytes =
    "48 8B C4 55 53 56 57 41 54 41 55 41 56 48 8D A8 ?? ?? ?? ?? 48 81 EC E0 05 00 00";
// void AReadyOrNotGameMode::Tick(float): once a frame, where the rounds of a burst are fired.
constexpr std::uintptr_t kTickRva = 0x4EFD800;
constexpr const char* kTickBytes = "40 55 57 41 57 48 8D 6C 24 D0 48 81 EC 30 01 00 00";

// void ACyberneticCharacter::AI_DoMelee(AActor* target): a suspect's or civilian's swing, the
// only way to one (the combat activity's melee action and the charge move). It plays the
// montage; the sweep that decides the hit comes at the montage's notify
// (docs/stock-ai/attacks-and-noises.md).
constexpr std::uintptr_t kMeleeRva = 0x4B1C0B0;
constexpr const char* kMeleeBytes = "48 85 D2 0F 84 ?? ?? ?? ?? 48 89 5C 24 08 57 48 83 EC 30 48 8B 01";

// bool (the decision system's gates)({controller, world}*, FAIActionData*): whether an action
// may be chosen at all. A melee action left out here lets the AI do something else instead
// of committing to a swing that would not be taken.
constexpr std::uintptr_t kGateRva = 0x4A96DA0;
constexpr const char* kGateBytes = "48 89 5C 24 08 55 56 57 41 56 41 57 48 83 EC 40 48 8B BA ?? ?? ?? ??";

// The flanking move's start and its spot search read the target's true position, facing and
// head. Unseen by NeoAI, the target is taken away for the call: both then go by the last known
// position, which NeoAI keeps to what the AI believes (docs/stock-ai/targeting.md, L6).
constexpr std::uintptr_t kFlankStartRva = 0x4D1F1F0;
constexpr const char* kFlankStartBytes =
    "40 55 53 56 57 41 56 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 90 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 "
    "48 89 85 ?? ?? ?? ?? 80 89 ?? ?? ?? ?? 01";
constexpr std::uintptr_t kFlankSpotRva = 0x4D0E400;
constexpr const char* kFlankSpotBytes = "40 55 53 57 41 55 41 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 40 06 00 00";
constexpr std::uintptr_t kActivityController = 0x200;

// In the damage calculation, a suspect's round through more than token cover is capped at
// 4.5: the player's and SWAT's are not. The last of these bytes (`ja`) skips the cap for
// them; made unconditional, it skips it for everyone.
constexpr std::uintptr_t kCoverCapRva = 0x49864C6;
constexpr const char* kCoverCapBytes = "84 C0 74 25 0F 2F 35 ?? ?? ?? ?? ?? 1C F3 0F 10 84 24 80 01 00 00";
constexpr std::uintptr_t kCoverCapJump = 11;
constexpr std::uint8_t kCapped = 0x77, kUncapped = 0xEB;  // ja, jmp

// The damage a round does to what it reaches: (weapon, hit, distance, the depth of cover it
// came through, ammunition). Watched in test runs only, to hold the cover model against the game.
constexpr std::uintptr_t kDamageRva = 0x4986340;
constexpr const char* kDamageBytes = "48 8B C4 57 41 56 48 81 EC 68 01 00 00 80 B9 ?? ?? ?? ?? 03";

// SpawnProjectile: every round of everyone's, hitscan or not, goes through it, and it reads
// the direction out of the transform it is given.
constexpr std::uintptr_t kSpawnRva = 0x49A7F20;
constexpr const char* kSpawnBytes = "40 55 57 41 55 41 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 38 02 00 00 48 8B 05";

// void ABaseMagazineWeapon::FireFromMuzzle(): the round itself, with none of TryFireWeapon's
// refusals before it. For an AI it leaves along the trace cached on the shooter.
constexpr std::uintptr_t kMuzzleRva = 0x49D3500;
constexpr const char* kMuzzleBytes = "40 53 48 81 EC C0 00 00 00 F2 0F 10 05 ?? ?? ?? ??";
// bool UBaseCombatActivity::CanFire(), virtual: whether their body can fire what is in its hands
// now (loaded, not down, stunned or drawing it).
constexpr std::size_t kCanFireSlot = 0x338 / 8;

constexpr std::uintptr_t kActivityCharacter = 0x208;
constexpr std::uintptr_t kActivityInfiniteAmmo = 0x280;  // set for scripted fire

// What the stock AI knows of the other side (docs/stock-ai/targeting.md).
// UTargetingComponent's tick: picks the target and remembers where it was.
constexpr std::uintptr_t kTargetTickRva = 0x4C23010;
constexpr const char* kTargetTickBytes = "40 55 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 98 05 00 00";
// FVector* AAIController::..(FVector* out, AActor*): "where is that one", asked all over the AI.
constexpr std::uintptr_t kPositionRva = 0x4B4F650;
constexpr const char* kPositionBytes =
    "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55 48 8B EC 48 81 EC 80 00 00 00 49 8B D8";
// The nearest character of a list in front of one: what head tracking looks at.
constexpr std::uintptr_t kPickRva = 0x4BF1160;
constexpr const char* kPickBytes = "48 8B C4 48 89 70 20 55 48 8D 6C 24 80 48 81 EC 80 01 00 00";
// AddExposedToStimulusTag: what each AI controller hears, range and walls already applied
// (docs/stock-ai/attacks-and-noises.md).
constexpr std::uintptr_t kHeardRva = 0x4B3C440;
constexpr const char* kHeardBytes = "48 8B C4 55 56 41 57 48 8D 68 D8 48 81 EC 10 01 00 00";
// The controller's hearing handler (virtual slot 312), run once the reaction delay is over,
// which can be seconds after the noise. It reports a character's noise with where they stand
// by then; the stimulus it is given says where the noise was made, which is all that was heard.
constexpr std::uintptr_t kHearingRva = 0x4B5C4C0;
constexpr const char* kHearingBytes =
    "48 85 D2 0F 84 ?? ?? ?? ?? 55 41 54 41 55 41 56 41 57 48 8B EC 48 81 EC 80 00 00 00";
// bool AReadyOrNotCharacter::PlayRawVO(line, speaker, ...): every spoken line and cry.
constexpr std::uintptr_t kVoiceRva = 0x4EA9DD0;
constexpr const char* kVoiceBytes =
    "48 89 5C 24 08 44 88 4C 24 20 4C 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 D9 48 81 EC B0 00 00 00";

// void ADoor::Interact(AReadyOrNotCharacter*, UInteractableComponent*), a press of the use
// key on a door, taken through the door's usability interface (docs/design-doors.md).
constexpr std::uintptr_t kInteractRva = 0x49CBBB0;
constexpr const char* kInteractBytes =
    "48 85 D2 0F 84 ?? ?? ?? ?? 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 40 49 8B E8 48 8B FA 48 8B F1";

// The prompt floating on a thing (the game's World Space Action Prompts setting, on unless the
// player turned it off) has four lines, set and shown by these two. Both look for the fourth
// under index 4 where their callers, counting from 0, pass 3, so the game never draws it
// (docs/design-doors.md). The second addresses are those comparisons: a build that has them
// right is left alone.
constexpr std::uintptr_t kLineTextRva = 0x4C64FC0;
constexpr const char* kLineTextBytes = "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F9 41 8B D8 48 8B CA";
constexpr std::uintptr_t kLineShownRva = 0x4C67A40;
constexpr const char* kLineShownBytes = "40 53 48 83 EC 20 48 8B D9 45 85 C0 74 ?? 41 83 E8 01";
constexpr std::uintptr_t kLineTextSlipRva[] = {0x4C65020, 0x4C6507F};
constexpr const char* kLineTextSlip = "83 FB 02 0F 85";
constexpr std::uintptr_t kLineShownSlipRva = 0x4C67A5A;
constexpr const char* kLineShownSlip = "41 83 F8 02 0F 85";

// The player's handlers for the use key, down and up (UseKey).
constexpr std::uintptr_t kUseDownRva[] = {0x4B84C30, 0x4B84CB0};
constexpr const char* kUseDownBytes[] = {
    "40 53 48 83 EC 20 80 B9 50 30 00 00 00 48 8B D9 75 5A 80 B9 28 1C 00 00 00 75 51 80 B9 29 1C 00 00 00",
    "40 53 48 83 EC 20 80 B9 50 30 00 00 00 48 8B D9 75 47 80 B9 28 1C 00 00 00 75 3E 80 B9 29 1C 00 00 00"};
constexpr std::uintptr_t kUseUpRva[] = {0x4B49520, 0x4B49590};
constexpr const char* kUseUpBytes[] = {
    "40 53 48 83 EC 20 80 B9 28 1C 00 00 00 48 8B D9 75 54 C6 81 10 21 00 00 00",
    "40 53 48 83 EC 20 80 B9 50 30 00 00 00 48 8B D9 C6 81 10 21 00 00 00 75 4F"};

using TryFireFn = std::uint64_t(__fastcall*)(void* activity, SDK::AActor* target, std::uint8_t infiniteAmmo);
using AimFn = bool(__fastcall*)(void* activity, SDK::AActor* target);
using TickFn = void(__fastcall*)(void* gameMode, float seconds);
using MuzzleFn = void(__fastcall*)(void* weapon);
using CanFireFn = bool(__fastcall*)(const void* activity);
TryFireFn g_tryFire = nullptr;
MuzzleFn g_muzzle = nullptr;
AimFn g_aim = nullptr;
TickFn g_tick = nullptr;
bool g_triggerHooked = false;
ULONGLONG g_tickedAt = 0;
fire::Pull* g_pull = nullptr;  // the TryFireWeapon call in progress, game thread only

bool Decide(void* context) {
    return director::HoldTrigger(*static_cast<fire::Pull*>(context));
}

bool After(void* context) {
    director::AfterPull(*static_cast<fire::Pull*>(context));
    return true;
}

bool Claim(void* context) {
    return director::BlindPull(*static_cast<fire::Pull*>(context));
}

bool AimAtPlace(void* context) {
    return director::AimBlind(*static_cast<fire::Pull*>(context));
}

bool CanFire(const void* activity) {
    return (*static_cast<const CanFireFn* const*>(activity))[kCanFireSlot](activity);
}

// NeoAI's trigger fires for them, so the game's pull is kept from doing it. One whose body cannot
// fire goes through all the same: that is how the game comes to reload.
bool Swallow(void* context) {
    const auto* pull = static_cast<const fire::Pull*>(context);
    return director::Takes(*pull) && CanFire(pull->activity);
}

std::uint64_t __fastcall TryFireDetour(void* activity, SDK::AActor* target, std::uint8_t infiniteAmmo) {
    fire::Pull pull;
    const auto* bytes = static_cast<const std::uint8_t*>(activity);
    // Scripted moments play out as written.
    const bool ours = activity && target && !infiniteAmmo && !bytes[kActivityInfiniteAmmo];
    if (ours) {
        pull.activity = static_cast<const SDK::UObject*>(activity);
        pull.activityIndex = pull.activity->Index;
        pull.shooter = *reinterpret_cast<const SDK::UObject* const*>(bytes + kActivityCharacter);
        pull.target = target;
        if (Guard(&Swallow, &pull)) return 0;
    } else if (activity && !target && !infiniteAmmo && !bytes[kActivityInfiniteAmmo]) {
        // A round at a place: ours only while that shooter has a string through cover.
        pull.activity = static_cast<const SDK::UObject*>(activity);
        pull.activityIndex = pull.activity->Index;
        pull.shooter = *reinterpret_cast<const SDK::UObject* const*>(bytes + kActivityCharacter);
        Guard(&Claim, &pull);
    }
    fire::Pull* const outer = g_pull;
    g_pull = ours || pull.blind ? &pull : nullptr;
    const std::uint64_t result = g_tryFire(activity, target, infiniteAmmo);
    g_pull = outer;
    pull.RestoreModes();  // whatever happens next, the weapon gets its selector back
    if (pull.tracked) Guard(&After, &pull);
    return result;
}

bool __fastcall AimDetour(void* activity, SDK::AActor* target) {
    if (!g_aim(activity, target)) return false;
    const auto* bytes = static_cast<const std::uint8_t*>(activity);
    if (g_pull && g_pull->blind && g_pull->activity == activity) return Guard(&AimAtPlace, g_pull);
    if (!activity || !target || bytes[kActivityInfiniteAmmo]) return true;
    fire::Pull alone;  // when TryFireWeapon could not be hooked
    alone.shooter = *reinterpret_cast<const SDK::UObject* const*>(bytes + kActivityCharacter);
    alone.target = target;
    fire::Pull* pull = g_pull && g_pull->activity == activity ? g_pull : &alone;
    return !Guard(&Decide, pull);
}

using DamageFn = std::uint64_t(__fastcall*)(void* weapon, const SDK::FHitResult* hit, float distance, float depth,
                                            void* ammunition);
DamageFn g_damage = nullptr;
int g_damagesLogged = 0;

struct Reached {
    const SDK::AActor* weapon;
    const SDK::FHitResult* hit;
    float distance, depth;
    float before = -1;
    const SDK::AReadyOrNotCharacter* character = nullptr;
};

float HealthOf(const SDK::AReadyOrNotCharacter* character) {
    if (!character || !game::IsAlive(character->CharacterHealth)) return -1;
    return character->CharacterHealth->Resource;
}

bool Reaching(void* context) {
    auto* reached = static_cast<Reached*>(context);
    const SDK::UPrimitiveComponent* component = reached->hit->Component.Get();
    const SDK::AActor* target = game::IsAlive(component) ? component->GetOwner() : nullptr;
    if (game::IsAlive(target) && game::IsA(target, SDK::AReadyOrNotCharacter::StaticClass())) {
        reached->character = static_cast<const SDK::AReadyOrNotCharacter*>(target);
    }
    reached->before = HealthOf(reached->character);
    return true;
}

bool HasReached(void* context) {
    const auto* reached = static_cast<const Reached*>(context);
    const SDK::UPrimitiveComponent* component = reached->hit->Component.Get();
    const SDK::AActor* target = game::IsAlive(component) ? component->GetOwner() : nullptr;
    const SDK::AActor* shooter = game::IsAlive(reached->weapon) ? reached->weapon->GetOwner() : nullptr;
    Log("round reached %s (%s) from %s: bone %s, %.0f cm, through %.1f of cover, health %.1f -> %.1f",
        game::IsAlive(target) ? game::Name(target).c_str() : "nothing",
        game::IsAlive(component) ? game::Name(component).c_str() : "-",
        game::IsAlive(shooter) ? game::Name(shooter).c_str() : "?", reached->hit->BoneName.ToString().c_str(),
        reached->distance, reached->depth, reached->before, HealthOf(reached->character));
    return true;
}

std::uint64_t __fastcall DamageDetour(void* weapon, const SDK::FHitResult* hit, float distance, float depth,
                                      void* ammunition) {
    Reached reached{static_cast<const SDK::AActor*>(weapon), hit, distance, depth};
    const bool logged = (Cfg().trace || Cfg().stage) && weapon && hit && g_damagesLogged < 1500 &&
                        Guard(&Reaching, &reached);
    const std::uint64_t result = g_damage(weapon, hit, distance, depth, ammunition);
    if (logged && Guard(&HasReached, &reached)) ++g_damagesLogged;
    return result;
}

using SpawnFn = void* (__fastcall*)(SDK::AActor* weapon, void* projectileClass, SDK::FTransform* transform,
                                    std::uint8_t predicted, std::int32_t pellet, std::int32_t seed);
SpawnFn g_spawn = nullptr;
int g_bentLogged = 0;

struct Bend {
    SDK::AActor* weapon;
    const SDK::FTransform* transform;
    std::int32_t seed;
    float degrees;          // the holder's penalty
    neoai::Quat from, turn;  // what they pointed along, and the turn off it
};

bool Bending(void* context) {
    auto* bend = static_cast<Bend*>(context);
    bend->degrees = director::ShotPenalty(bend->weapon);
    if (!(bend->degrees > 0)) return false;
    const SDK::FQuat& r = bend->transform->Rotation;
    bend->from = {r.X, r.Y, r.Z, r.W};
    // The same for every pellet of a shell, and for the game's own repeat of a round.
    const neoai::AimOffset off = neoai::SampleAimError(
        bend->degrees, neoai::MixSeed(static_cast<std::uint64_t>(static_cast<std::uint32_t>(bend->seed)), 0x62656e64));
    bend->turn = neoai::Deflection(bend->from, off);
    return true;
}

void Set(SDK::FQuat& out, const neoai::Quat& q) { out.X = q.x, out.Y = q.y, out.Z = q.z, out.W = q.w; }

// Degrees between what two rotations point along.
float Apart(const neoai::Quat& a, const neoai::Quat& b) {
    const double dot = (1 - 2 * (a.y * a.y + a.z * a.z)) * (1 - 2 * (b.y * b.y + b.z * b.z)) +
                       4 * (a.x * a.y + a.w * a.z) * (b.x * b.y + b.w * b.z) +
                       4 * (a.x * a.z - a.w * a.y) * (b.x * b.z - b.w * b.y);
    return static_cast<float>(std::acos(std::clamp(dot, -1.0, 1.0)) * 180 / 3.14159265358979323846);
}

void* __fastcall SpawnDetour(SDK::AActor* weapon, void* projectileClass, SDK::FTransform* transform,
                             std::uint8_t predicted, std::int32_t pellet, std::int32_t seed) {
    Bend bend{weapon, transform, seed, 0, {}, {}};
    if (!Cfg().playerPenalties || !weapon || !transform || !Guard(&Bending, &bend)) {
        return g_spawn(weapon, projectileClass, transform, predicted, pellet, seed);
    }
    SDK::FTransform bent = *transform;
    Set(bent.Rotation, bend.turn * bend.from);
    void* spawned = g_spawn(weapon, projectileClass, &bent, predicted, pellet, seed);
    // The game leaves the direction it fired along behind. Handed back without the bend, so
    // that the next round starts from what it would have.
    const neoai::Quat fired{bent.Rotation.X, bent.Rotation.Y, bent.Rotation.Z, bent.Rotation.W};
    if ((Cfg().trace || Cfg().stage) && g_bentLogged < 600) {
        ++g_bentLogged;
        Log("penalty: %.2f deg of error on the player's round, which left %.2f deg off what was aimed",
            bend.degrees, Apart(bend.from, fired));
    }
    *transform = bent;
    Set(transform->Rotation, neoai::Conjugate(bend.turn) * fired);
    return spawned;
}

struct Shot {
    fire::Pull pull;
    SDK::ABaseMagazineWeapon* weapon = nullptr;
    bool can = false;
};

bool Able(void* context) {
    auto* shot = static_cast<Shot*>(context);
    return CanFire(shot->pull.activity);
}

// Through NeoAI's own checks and aim: true when the round is to go.
bool Aimed(void* context) {
    auto* shot = static_cast<Shot*>(context);
    shot->weapon = director::Chamber(shot->pull);
    if (!shot->weapon) return false;
    if (shot->pull.blind) return director::AimBlind(shot->pull);
    return !director::HoldTrigger(shot->pull) && shot->pull.tracked;
}

bool Cycled(void* context) {
    fire::Cycle(static_cast<Shot*>(context)->weapon);
    return true;
}

// A round of NeoAI's own: no refusal of the game's stands between the decision and the gun.
void Shoot(const fire::Due& due) {
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(due.activity);
    auto* activity = const_cast<SDK::UObject*>(due.activity);
    auto* target = static_cast<SDK::AActor*>(const_cast<SDK::UObject*>(due.target));
    Shot shot;
    shot.pull.owned = true;
    shot.pull.activity = activity;
    shot.pull.activityIndex = activity->Index;
    shot.pull.shooter = *reinterpret_cast<const SDK::UObject* const*>(bytes + kActivityCharacter);
    shot.pull.target = target;
    if (!Guard(&Able, &shot)) {  // empty, most likely: the game's own function starts the reload
        g_tryFire(activity, target, 0);
        return;
    }
    if (!target && !Guard(&Claim, &shot.pull)) return;
    if (Guard(&Aimed, &shot)) {
        g_muzzle(shot.weapon);  // outside the guard, as below
        Guard(&Cycled, &shot);
    }
    shot.pull.RestoreModes();
    if (shot.pull.tracked || shot.pull.blind) Guard(&After, &shot.pull);
}

struct DueList {
    fire::Due rounds[32];
    int count = 0;
};

bool Collect(void* context) {
    auto* due = static_cast<DueList*>(context);
    due->count = director::GameTick(due->rounds, 32);
    return true;
}

void __fastcall TickDetour(void* gameMode, float seconds) {
    g_tick(gameMode, seconds);
    g_tickedAt = GetTickCount64();
    DueList due;
    Guard(&Collect, &due);
    // Outside the guard: the shot's own events must be seen like any other's.
    for (int i = 0; i < due.count && !Disabled() && g_tryFire; ++i) {
        const fire::Due& round = due.rounds[i];
        if (round.owned && g_muzzle) {
            Shoot(round);
        } else {
            TryFireDetour(const_cast<SDK::UObject*>(round.activity),
                          static_cast<SDK::AActor*>(const_cast<SDK::UObject*>(round.target)), 0);
        }
    }
}

using TargetTickFn = void(__fastcall*)(void* component, float seconds, std::uint64_t tickType, void* function);
using PositionFn = SDK::FVector*(__fastcall*)(void* controller, SDK::FVector* out, SDK::AActor* actor);
using PickFn = SDK::AActor*(__fastcall*)(void* const* component, void* list);
using HeardFn = void(__fastcall*)(void* controller, const SDK::FName* tag, const SDK::FVector* location,
                                  std::uint8_t friendly, SDK::AActor* instigator, float expiry);
using HearingFn = void(__fastcall*)(void* controller, SDK::AActor* source, const SDK::FName* tag,
                                    const SDK::FAIStimulus* stimulus, float expiry);
using VoiceFn = std::uint64_t(__fastcall*)(SDK::AActor* character, const SDK::FString* key, void* speaker,
                                           std::uint64_t ignoreIfPlaying);
TargetTickFn g_targetTick = nullptr;
PositionFn g_position = nullptr;
PickFn g_pick = nullptr;
HeardFn g_heard = nullptr;
HearingFn g_hearing = nullptr;
VoiceFn g_voice = nullptr;
bool g_sensesHooked = false;
bool g_coverCapped = true;  // as the game has it until patched

struct Moment {
    const SDK::UObject* component;
    bool after;
};

bool Targeting(void* context) {
    const auto* moment = static_cast<const Moment*>(context);
    director::TargetingTick(moment->component, moment->after);
    return true;
}

void __fastcall TargetTickDetour(void* component, float seconds, std::uint64_t tickType, void* function) {
    Moment moment{static_cast<const SDK::UObject*>(component), false};
    Guard(&Targeting, &moment);
    g_targetTick(component, seconds, tickType, function);
    moment.after = true;
    Guard(&Targeting, &moment);
}

struct Asked {
    const SDK::UObject* who;
    const SDK::UObject* about;
    SDK::FVector* where;
    bool yes;
};

bool Positioned(void* context) {
    auto* asked = static_cast<Asked*>(context);
    director::PositionOf(asked->who, asked->about, *asked->where);
    return true;
}

SDK::FVector* __fastcall PositionDetour(void* controller, SDK::FVector* out, SDK::AActor* actor) {
    SDK::FVector* const result = g_position(controller, out, actor);
    if (result && actor) {
        Asked asked{static_cast<const SDK::UObject*>(controller), actor, result, true};
        Guard(&Positioned, &asked);
    }
    return result;
}

bool Picked(void* context) {
    auto* asked = static_cast<Asked*>(context);
    asked->yes = director::MayLookAt(asked->who, asked->about);
    return true;
}

SDK::AActor* __fastcall PickDetour(void* const* component, void* list) {
    SDK::AActor* const picked = g_pick(component, list);
    if (!picked || !component) return picked;
    Asked asked{static_cast<const SDK::UObject*>(*component), picked, nullptr, true};
    Guard(&Picked, &asked);
    return asked.yes ? picked : nullptr;
}

struct Noise {
    const SDK::UObject* controller;
    const SDK::FName* tag;
    const SDK::FVector* location;
    const SDK::UObject* instigator;
};

bool Listened(void* context) {
    const auto* noise = static_cast<const Noise*>(context);
    director::Heard(noise->controller, *noise->tag, *noise->location, noise->instigator);
    return true;
}

// The noise the hearing handler is handing over, game thread only. `source` is what made it,
// for gunfire the weapon; `maker` the character the game then names, once it has.
struct Handed {
    const void* controller;
    const SDK::UObject* source;
    SDK::FVector made;
    const SDK::UObject* maker;
};
Handed* g_handed = nullptr;

struct Report {
    const SDK::AActor* maker;
    SDK::FVector made, place;
};

bool Reporting(void* context) {
    auto* report = static_cast<Report*>(context);
    director::HandedOver(report->maker, report->made, report->place);
    return true;
}

struct Offered {
    const SDK::UObject* controller;
    SDK::AActor* source;
    const SDK::FName* tag;
    const SDK::FVector* made;
};

// True to keep it from them.
bool TooFaint(void* context) {
    const auto* offered = static_cast<const Offered*>(context);
    return !director::Carries(offered->controller, offered->source, *offered->tag, *offered->made);
}

bool Heeded(void* context) {
    const auto* handed = static_cast<const Handed*>(context);
    director::AfterHearing(static_cast<const SDK::UObject*>(handed->controller),
                           handed->maker ? handed->maker : handed->source, handed->made);
    return true;
}

void __fastcall HearingDetour(void* controller, SDK::AActor* source, const SDK::FName* tag,
                              const SDK::FAIStimulus* stimulus, float expiry) {
    if (!controller || !source || !stimulus) return g_hearing(controller, source, tag, stimulus, expiry);
    // The game's hearing knows distance and nothing else. What does not carry through what lies
    // between is taken out here, before it can put them on their guard.
    Offered offered{static_cast<const SDK::UObject*>(controller), source, tag, &stimulus->StimulusLocation};
    if (tag && Guard(&TooFaint, &offered)) return;
    Handed handed{controller, source, stimulus->StimulusLocation, nullptr};
    Handed* const outer = g_handed;
    g_handed = &handed;
    g_hearing(controller, source, tag, stimulus, expiry);
    g_handed = outer;
    Guard(&Heeded, &handed);
}

void __fastcall HeardDetour(void* controller, const SDK::FName* tag, const SDK::FVector* location,
                            std::uint8_t friendly, SDK::AActor* instigator, float expiry) {
    Report report{instigator, {}, {}};
    if (location && g_handed && g_handed->controller == controller) {
        if (instigator) g_handed->maker = instigator;
        report.made = g_handed->made;
        report.place = *location;
        // The game and NeoAI are both told the same place.
        if (Guard(&Reporting, &report)) location = &report.place;
    }
    g_heard(controller, tag, location, friendly, instigator, expiry);
    if (!tag || !location) return;
    Noise noise{static_cast<const SDK::UObject*>(controller), tag, location, instigator};
    Guard(&Listened, &noise);
}

using MeleeFn = void(__fastcall*)(SDK::AActor* character, SDK::AActor* target);
MeleeFn g_melee = nullptr;
bool g_meleeHooked = false;

struct Swing {
    const SDK::UObject* attacker;
    const SDK::UObject* target;
    bool held;
};

bool Swinging(void* context) {
    auto* swing = static_cast<Swing*>(context);
    swing->held = director::HoldSwing(swing->attacker, swing->target);
    return true;
}

bool Swung(void* context) {
    director::SwingStarted(static_cast<const Swing*>(context)->attacker);
    return true;
}

void __fastcall MeleeDetour(SDK::AActor* character, SDK::AActor* target) {
    if (!character || !target) return g_melee(character, target);
    Swing swing{character, target, false};
    Guard(&Swinging, &swing);
    if (swing.held) return;
    g_melee(character, target);
    Guard(&Swung, &swing);
}

using GateFn = std::uint64_t(__fastcall*)(const SDK::UObject* const* who, const SDK::FAIActionData* action);
GateFn g_gate = nullptr;

struct Choice {
    const SDK::UObject* controller;
    const SDK::FAIActionData* action;
    bool wanted;
};

bool Choosing(void* context) {
    auto* choice = static_cast<Choice*>(context);
    choice->wanted = director::ActionWanted(choice->controller, *choice->action);
    return true;
}

std::uint64_t __fastcall GateDetour(const SDK::UObject* const* who, const SDK::FAIActionData* action) {
    const std::uint64_t open = g_gate(who, action);
    if (!(open & 0xff) || !who || !action) return open;
    Choice choice{*who, action, true};
    Guard(&Choosing, &choice);
    return choice.wanted ? open : 0;
}

struct Line {
    const SDK::UObject* character;
    const SDK::FString* key;
};

bool Spoken(void* context) {
    const auto* line = static_cast<const Line*>(context);
    // What the player is heard to say, for the order menu test.
    if (Cfg().trace && line->key->IsValid() && game::IsA(line->character, SDK::APlayerCharacter::StaticClass())) {
        Log("The player says %s", line->key->ToString().c_str());
    }
    director::Voice(line->character, *line->key);
    return true;
}

std::uint64_t __fastcall VoiceDetour(SDK::AActor* character, const SDK::FString* key, void* speaker,
                                     std::uint64_t ignoreIfPlaying) {
    // The player addressing one officer: their codename is said, not their team's name.
    if (character && key && key->IsValid() && orders::Swallows(character, key->ToString())) return 0;
    const std::uint64_t result = g_voice(character, key, speaker, ignoreIfPlaying);
    if (character && key && (result & 0xFF)) {  // it was said
        Line line{character, key};
        Guard(&Spoken, &line);
    }
    return result;
}

// Both take the activity and up to three more registers' worth of arguments, passed on as
// they came.
using FlankFn = void(__fastcall*)(void* activity, void* a, void* b, void* c);
FlankFn g_flankStart = nullptr;
FlankFn g_flankSpot = nullptr;

struct Blind {
    const void* activity;
    SDK::UTargetingComponent* component = nullptr;
    SDK::AReadyOrNotCharacter* tracked = nullptr;
    SDK::AReadyOrNotCharacter* last = nullptr;
};

bool Blinding(void* context) {
    auto* blind = static_cast<Blind*>(context);
    const auto* bytes = static_cast<const std::uint8_t*>(blind->activity);
    const auto* controller = *reinterpret_cast<const SDK::UObject* const*>(bytes + kActivityController);
    SDK::UTargetingComponent* component = director::UnseenTarget(controller);
    if (!component) return true;
    blind->tracked = component->TrackedTarget;
    blind->last = component->LastTrackedTarget;
    component->TrackedTarget = nullptr;
    component->LastTrackedTarget = nullptr;
    blind->component = component;
    return true;
}

void Flank(FlankFn original, void* activity, void* a, void* b, void* c) {
    Blind blind{activity};
    if (activity) Guard(&Blinding, &blind);
    original(activity, a, b, c);
    if (blind.component) {
        blind.component->TrackedTarget = blind.tracked;
        blind.component->LastTrackedTarget = blind.last;
    }
}

void __fastcall FlankStartDetour(void* activity, void* a, void* b, void* c) {
    Flank(g_flankStart, activity, a, b, c);
}

void __fastcall FlankSpotDetour(void* activity, void* a, void* b, void* c) {
    Flank(g_flankSpot, activity, a, b, c);
}
using InteractFn = void(__fastcall*)(void* useable, SDK::AActor* who, SDK::UObject* component);
InteractFn g_interact = nullptr;
bool g_doorsHooked = false;

struct Press {
    void* useable;
    SDK::AActor* who;
    SDK::UObject* component;
    bool ours;
};

bool Pressing(void* context) {
    auto* press = static_cast<Press*>(context);
    press->ours = director::Deferred(press->useable, press->who, press->component);
    return true;
}

void __fastcall InteractDetour(void* useable, SDK::AActor* who, SDK::UObject* component) {
    Press press{useable, who, component, false};
    if (useable && who && component) Guard(&Pressing, &press);
    if (!press.ours) g_interact(useable, who, component);
}

using LineTextFn = void(__fastcall*)(void* prompt, void* text, int line);
using LineShownFn = void(__fastcall*)(void* prompt, char shown, int line);
LineTextFn g_lineText = nullptr;
LineShownFn g_lineShown = nullptr;

struct Prompt {
    void* widget;
    bool ours;
};

bool Asking(void* context) {
    auto* prompt = static_cast<Prompt*>(context);
    prompt->ours = director::OwnsLine(prompt->widget);
    return true;
}

bool Ours(void* widget) {
    Prompt prompt{widget, false};
    Guard(&Asking, &prompt);
    return prompt.ours;
}

void __fastcall LineTextDetour(void* widget, void* text, int line) {
    if (line == 3 && Ours(widget)) line = 4;
    g_lineText(widget, text, line);
}

void __fastcall LineShownDetour(void* widget, char shown, int line) {
    // Taking it off is right for any prompt: nothing else can have put it there.
    if (line == 3 && (!shown || Ours(widget))) line = 4;
    g_lineShown(widget, shown, line);
}

// FMemory's, for the engine's arrays.
constexpr std::uintptr_t kReallocRva = 0xB8B370;
constexpr const char* kReallocBytes =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F1 41 8B D8 48 8B 0D";
constexpr std::uintptr_t kFreeRva = 0xB7C9D0;
constexpr const char* kFreeBytes = "48 85 C9 74 ?? 53 48 83 EC 20 48 8B D9 48 8B 0D";

struct RawArray {
    void* data;
    int num, max;
};

// Leaning. `Lean` carries a lean on by a frame: the player's, and an officer's from the officers'
// own tick. Leaning freely, it cuts the lean to the room there is, which GetLeanAmount sweeps for.
constexpr std::uintptr_t kLeanRva = 0x4E9DC80;
constexpr const char* kLeanBytes = "40 53 48 81 EC B0 00 00 00 80 B9 ?? ?? ?? ?? 00";
constexpr std::uintptr_t kLeanRoomRva = 0x4E92A10;
constexpr const char* kLeanRoomBytes =
    "48 8B C4 48 89 58 10 48 89 70 18 48 89 78 20 55 41 56 41 57 48 8D A8 ?? ?? ?? ?? 48 81 EC 50 0A 00 00";

// TArray<AActor*> AReadyOrNotCharacter::GetCollisionIgnoredActors(): what a sweep around somebody passes
// through. Themselves and what they carry, and nothing else.
constexpr std::uintptr_t kPassedRva = 0x4E8E750;
constexpr const char* kPassedBytes =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30 48 8B DA 48 C7 02 00 00 00 00";

using LeanFn = void(__fastcall*)(SDK::AReadyOrNotCharacter* character, float way);
using LeanRoomFn = float(__fastcall*)(SDK::AReadyOrNotCharacter* character, const SDK::FVector* way, float lean,
                                      float most);
using PassedFn = SDK::TArray<SDK::AActor*>*(__fastcall*)(SDK::AReadyOrNotCharacter* character,
                                                         SDK::TArray<SDK::AActor*>* out);
LeanFn g_lean = nullptr;
LeanRoomFn g_leanRoom = nullptr;
PassedFn g_passed = nullptr;
std::vector<SDK::AActor*> g_inTheAir;  // to be passed through as well, while a lean is measured again

struct Leaner {
    const SDK::UObject* character;
    bool ours;
};

bool Leaning(void* context) {
    auto* leaner = static_cast<Leaner*>(context);
    leaner->ours = director::HoldsLean(leaner->character);
    return true;
}

// The officers' tick leans them for a sight line of its own, or tells them to stand up again and in
// doing so cuts the lean they are in to the room beside the chest, which is out there already. It
// does so on some frames and not on others, so a lean of NeoAI's jumped back and forth near walls.
void __fastcall LeanDetour(SDK::AReadyOrNotCharacter* character, float way) {
    Leaner leaner{character, false};
    if (character) Guard(&Leaning, &leaner);
    if (!leaner.ours) g_lean(character, way);
}

SDK::TArray<SDK::AActor*>* __fastcall PassedDetour(SDK::AReadyOrNotCharacter* character,
                                                   SDK::TArray<SDK::AActor*>* out) {
    SDK::TArray<SDK::AActor*>* list = g_passed(character, out);
    for (SDK::AActor* actor : g_inTheAir) {
        if (!list || !AppendTo(list, actor)) break;
    }
    return list;
}

// Casings and rounds near somebody.
bool FindInTheAir(void* context) {
    constexpr float kNear = 300.0f;
    const auto* character = static_cast<const SDK::AReadyOrNotCharacter*>(context);
    SDK::UWorld* world = game::World();
    if (!world || !game::IsAlive(character)) return true;
    const neoai::Vec3 at = game::Location(character);
    for (SDK::UClass* kind : {SDK::ABaseShell::StaticClass(), SDK::ABulletProjectile::StaticClass()}) {
        SDK::TArray<SDK::AActor*> found;
        SDK::UGameplayStatics::GetAllActorsOfClass(world, kind, &found);
        for (int i = 0; i < found.Num(); ++i) {
            if (game::IsAlive(found[i]) && game::Distance(game::Location(found[i]), at) < kNear) {
                g_inTheAir.push_back(found[i]);
            }
        }
        FreeArray(&found);  // asked for many times a second
    }
    return true;
}

// The room there is to lean, with nothing in the way that is only flying past. The game's sweep stops
// at an empty case as at a wall, and one leaving the gun beside the head put a free lean back to
// nothing in the middle of a string of shots, where it stayed. An officer in one is measured the same.
float Room(SDK::AReadyOrNotCharacter* character, const SDK::FVector* way, float lean, float most) {
    const float room = g_leanRoom(character, way, lean, most);
    if (!g_passed || std::fabs(room) > std::fabs(lean) - 0.05f) return room;
    g_inTheAir.clear();
    Guard(&FindInTheAir, character);
    if (g_inTheAir.empty()) return room;  // a wall
    const float clear = g_leanRoom(character, way, lean, most);
    if (std::fabs(clear) > std::fabs(room) + 1) {
        Log("lean: %zu casings and rounds in the air, passed over: %.1f, not %.1f, of %.1f", g_inTheAir.size(), clear,
            room, lean);
    }
    g_inTheAir.clear();
    return clear;
}

// The player's sweep starts at the camera, and asking where that is moves its easing on by a frame.
// With the key to the side held in a free lean, the game has the whole lean down as a quick lean too
// just then (LeanRight puts it there, Lean takes it out after this), and a quick lean lowers the
// camera by half of itself. So it was drawn down by that and let up again within every frame, and at
// a full lean, with nothing else moving, the view and the gun shook with the frame times.
float __fastcall LeanRoomDetour(SDK::AReadyOrNotCharacter* character, const SDK::FVector* way, float lean,
                                float most) {
    if (!character || !character->bFreeLeaning || !Cfg().playerLeanFix || !director::Changing()) {
        return g_leanRoom(character, way, lean, most);
    }
    const float quick = std::exchange(character->QuickLeanAmount, 0.0f);
    const float room = Room(character, way, lean, most);
    character->QuickLeanAmount = quick;
    return room;
}

// How often a character's body is posed. The game settles it for everyone on every frame, from the
// character's tick or the significance manager's: further off than about 17 m, every second frame or
// third, with the ones between worked out from the poses either side. Those are made from the bones as
// the animation left them, without the bend of a lean and without the event it is made in: a suspect
// leaning over there stood upright again on every other frame. pose::Keep had it off, but the game's
// next tick put it back. Asked for `always`, the game's own function has them posed on every frame,
// the face's mesh with the body's.
constexpr std::uintptr_t kPoseRateRva = 0x4EC0FB0;
constexpr const char* kPoseRateBytes =
    "40 56 57 48 83 EC 28 48 8B B1 ?? ?? ?? ?? 48 8B F9 84 D2 74 31 80 A6 ?? ?? ?? ?? FD";

using PoseRateFn = void(__fastcall*)(SDK::AReadyOrNotCharacter* character, bool always);
PoseRateFn g_poseRate = nullptr;

struct Posing {
    const SDK::UObject* character;
    bool ours;
};

bool KeepingPosed(void* context) {
    auto* posing = static_cast<Posing*>(context);
    posing->ours = director::KeepsPosed(posing->character);
    return true;
}

void __fastcall PoseRateDetour(SDK::AReadyOrNotCharacter* character, bool always) {
    Posing posing{character, false};
    if (character && !always) Guard(&KeepingPosed, &posing);
    g_poseRate(character, always || posing.ours);
}

// Officers' reloads (OfficerAmmo). To put in a magazine, a shotgun shell or a pepperball hopper
// the game first asks whether the owner is police and, if so, fills the gun and takes nothing
// from what they carry. Answering no to that one question sends them the way everyone else goes.
constexpr std::uintptr_t kMagazineRva = 0x49A62E0;
constexpr const char* kMagazineBytes =
    "48 89 5C 24 20 57 48 83 EC 20 48 8B B9 ?? ?? ?? ?? 48 8B D9 48 85 FF 0F 84 ?? ?? ?? ?? E8";
constexpr std::uintptr_t kShellRva = 0x4A4C4B0;
constexpr const char* kShellBytes = "40 53 55 56 57 41 57 48 83 EC 20 48 8B 99";
constexpr std::uintptr_t kHopperRva = 0x4A4C3D0;
constexpr const char* kHopperBytes = "40 53 48 83 EC 20 8B 81 ?? ?? ?? ?? 48 8B D9 FF C0";
// bool AReadyOrNotCharacter::..(): on a police team.
constexpr std::uintptr_t kPoliceRva = 0x4E9BA30;
constexpr const char* kPoliceBytes =
    "40 53 48 83 EC 20 48 8B 01 48 8B D9 FF 90 ?? ?? ?? ?? 84 C0 74 ?? 48 8B 03 48 8B CB FF 90 ?? ?? ?? ?? 3C 04";
// bool UBaseCombatActivity::ShouldReload(), and the reload the AI start on their own.
constexpr std::uintptr_t kShouldReloadRva = 0x4CFC7D0;
constexpr const char* kShouldReloadBytes = "48 89 5C 24 08 57 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 84 C0 75 ?? 48 8B 8B";
constexpr std::uintptr_t kStartReloadRva = 0x4D15A90;
constexpr const char* kStartReloadBytes = "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 30 48 8B D9 48 8B FA 48 8B 89";
constexpr std::uintptr_t kTacticalReload = 0x1769;  // ABaseMagazineWeapon: keep the magazine taken out

using PoliceFn = bool(__fastcall*)(const void* character);
using NextLoadFn = void(__fastcall*)(void* weapon);
using ShouldReloadFn = bool(__fastcall*)(void* activity);
using StartReloadFn = void(__fastcall*)(void* activity, void* target);
PoliceFn g_police = nullptr;
NextLoadFn g_magazine = nullptr, g_shell = nullptr, g_hopper = nullptr;
ShouldReloadFn g_shouldReload = nullptr;
StartReloadFn g_startReload = nullptr;
thread_local const void* g_asAnyone = nullptr;  // answered "not police" the next time it is asked about

bool __fastcall PoliceDetour(const void* character) {
    if (character && character == g_asAnyone) {
        g_asAnyone = nullptr;
        return false;
    }
    return g_police(character);
}

// ---- Less-lethal hits ----------------------------------------------------------
// What stops a suspect or civilian hit by something less than lethal. Officers have an empty
// StartStun of their own, which parity.cpp sends here; the player's does not come here.

// void ACyberneticCharacter::StartStun(EStunType, AActor* causer, float duration)
constexpr std::uintptr_t kStunRva = 0x4B2AAC0;
constexpr const char* kStunBytes = "4C 8B DC 55 56 41 55 41 56 49 8D AB ?? ?? ?? ?? 48 81 EC E8 01 00 00";
// void APlayerCharacter::StartStun(EStunType, AActor* causer, float duration)
constexpr std::uintptr_t kPlayerStunRva = 0x4B7C990;
constexpr const char* kPlayerStunBytes =
    "48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 57 48 81 EC B0 00 00 00 0F 29 70 E8 49 8B F8";
// void ACyberneticCharacter::StartPepperSprayed(APepperspray*)
constexpr std::uintptr_t kSprayRva = 0x4B2A8C0;
constexpr const char* kSprayBytes =
    "48 85 D2 0F 84 ?? ?? ?? ?? 48 89 6C 24 18 56 48 83 EC 50 48 89 5C 24 60 48 8B EA";
// void ACyberneticCharacter::StartBeingTasered(float, ATaser*)
constexpr std::uintptr_t kTaserRva = 0x4B2A620;
constexpr const char* kTaserBytes = "48 89 5C 24 10 57 48 83 EC 30 83 B9 ?? ?? ?? ?? 00";
using StunFn = void(__fastcall*)(SDK::UObject*, std::uint8_t, void*, float);
using SprayFn = void(__fastcall*)(SDK::UObject*, void*);
using TaserFn = void(__fastcall*)(SDK::UObject*, float, void*);
StunFn g_stun = nullptr;
SprayFn g_spray = nullptr;
TaserFn g_taser = nullptr;

struct Stopping {
    const SDK::UObject* who;
    SDK::EStunType type;
    bool shrugged = false;
};

bool WeighStun(void* context) {
    auto* stopping = static_cast<Stopping*>(context);
    stopping->shrugged = (stopping->type == SDK::EStunType::ST_Flash && parity::FlashProof(stopping->who)) ||
                         director::Stunned(stopping->who, static_cast<int>(stopping->type));
    return true;
}

bool Shrugs(const SDK::UObject* who, SDK::EStunType type) {
    Stopping stopping{who, type};
    return who && Guard(&WeighStun, &stopping) && stopping.shrugged;
}

void __fastcall StunDetour(SDK::UObject* self, std::uint8_t type, void* causer, float duration) {
    if (!Shrugs(self, static_cast<SDK::EStunType>(type))) g_stun(self, type, causer, duration);
}
void __fastcall SprayDetour(SDK::UObject* self, void* spray) {
    if (!Shrugs(self, SDK::EStunType::ST_Pepperspray)) g_spray(self, spray);
}
void __fastcall TaserDetour(SDK::UObject* self, float duration, void* taser) {
    if (!Shrugs(self, SDK::EStunType::ST_Tased)) g_taser(self, duration, taser);
}

// ---- Move style overrides ------------------------------------------------------
// void URoNMoveStyleComponent::SetOverrideMoveStyleByName(FName). One put on over another leaves
// the first as what to go back to, so a suspect's crouch (crouch.h) makes way for the game's.
constexpr std::uintptr_t kOverrideRva = 0x4AFBCC0;
constexpr const char* kOverrideBytes =
    "40 53 48 83 EC 20 48 8B 81 ?? ?? ?? ?? 48 8B D9 48 89 81 ?? ?? ?? ?? 48 8B 01";
using OverrideFn = void(__fastcall*)(void* style, std::uint64_t name);
OverrideFn g_override = nullptr;

bool MakeWay(void* style) {
    crouch::StepAside(static_cast<SDK::UObject*>(style));
    halfup::StepAside(static_cast<SDK::UObject*>(style));
    return true;
}

void __fastcall OverrideDetour(void* style, std::uint64_t name) {
    Guard(&MakeWay, style);
    g_override(style, name);
}

// An AI officer, while what they carry is to run out.
bool Rationed(const SDK::UObject* who) {
    return Cfg().officerAmmo && director::Changing() && game::IsA(who, SDK::ACyberneticCharacter::StaticClass()) &&
           g_police(who);
}

struct Reload {
    SDK::ABaseMagazineWeapon* weapon;
    const SDK::AActor* officer;
    neoai::ammo::Count before;
};

bool Reloading(void* context) {
    auto* reload = static_cast<Reload*>(context);
    const SDK::AActor* owner = reload->weapon->Owner;
    if (!director::Changing() || !game::IsA(owner, SDK::ACyberneticCharacter::StaticClass())) return false;
    // Another type than the gun holds can only come from what they carry, OfficerAmmo or not.
    const bool changes = ammotypes::Prefer(reload->weapon) && g_police(owner);
    if (!changes && !Rationed(owner)) return false;
    reload->officer = owner;
    reload->before = weapons::Ammo(reload->weapon);
    return true;
}

bool Reloaded(void* context) {
    const auto* reload = static_cast<const Reload*>(context);
    const neoai::ammo::Count now = weapons::Ammo(reload->weapon);
    Log("reload: %s with %s: %d in the gun and %d carried, from %d and %d, %s", game::Name(reload->officer).c_str(),
        game::ClassName(reload->weapon).c_str(), now.loaded, now.total - now.loaded, reload->before.loaded,
        reload->before.total - reload->before.loaded, ammotypes::LoadedRow(reload->weapon).c_str());
    return true;
}

void NextLoad(void* weapon, NextLoadFn original, bool magazine) {
    Reload reload{static_cast<SDK::ABaseMagazineWeapon*>(weapon), nullptr, {}};
    if (!Guard(&Reloading, &reload)) return original(weapon);
    std::uint8_t& keep = static_cast<std::uint8_t*>(weapon)[kTacticalReload];
    const std::uint8_t was = keep;
    // As a tap of the player's reload key: a magazine with rounds left in it is kept.
    if (magazine) keep = reload.before.loaded > 0;
    g_asAnyone = reload.officer;
    original(weapon);
    g_asAnyone = nullptr;
    keep = was;
    // The free reload also said the reload was over. Say so still: the other way leaves it to an
    // animation, and whether an officer's says it is not known.
    if (magazine) static_cast<SDK::ABaseMagazineWeapon*>(weapon)->bReloading = false;
    Guard(&Reloaded, &reload);
}

void __fastcall MagazineDetour(void* weapon) { NextLoad(weapon, g_magazine, true); }
void __fastcall ShellDetour(void* weapon) { NextLoad(weapon, g_shell, false); }
void __fastcall HopperDetour(void* weapon) { NextLoad(weapon, g_hopper, true); }

// An officer carrying nothing to reload from does not start to: the stock rules never had to
// ask, and a reload that cannot happen would be tried over and over.
bool OutOfSpares(void* activity) {
    auto* who = *reinterpret_cast<SDK::AReadyOrNotCharacter**>(static_cast<std::uint8_t*>(activity) + kActivityCharacter);
    if (!Rationed(who)) return false;
    const SDK::ABaseMagazineWeapon* weapon = who->GetEquippedWeapon();
    return game::IsAlive(weapon) && weapons::Ammo(weapon).spares == 0;
}

bool __fastcall ShouldReloadDetour(void* activity) {
    return g_shouldReload(activity) && !Guard(&OutOfSpares, activity);
}

void __fastcall StartReloadDetour(void* activity, void* target) {
    if (Guard(&OutOfSpares, activity)) return;
    g_startReload(activity, target);
}

}  // namespace

namespace {

bool Matches(const std::uint8_t* at, const char* pattern) {
    for (const char* p = pattern; *p;) {
        if (*p == ' ') {
            ++p;
            continue;
        }
        if (p[0] != '?' && *at != static_cast<std::uint8_t>(std::strtoul(p, nullptr, 16))) return false;
        ++at;
        p += 2;
    }
    return true;
}

}  // namespace

void* Code(std::uintptr_t rva, const char* bytes, const char* what) {
    auto* target = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr)) + rva;
    if (Matches(target, bytes)) return target;
    LogAlways("%s does not match its signature, not touched", what);
    return nullptr;
}

bool Hook(std::uintptr_t rva, const char* bytes, void* detour, void** original, const char* what) {
    void* target = Code(rva, bytes, what);
    if (!target) return false;
    if (MH_CreateHook(target, detour, original) != MH_OK || MH_EnableHook(target) != MH_OK) {
        LogAlways("Could not detour %s", what);
        return false;
    }
    Log("Detoured %s", what);
    return true;
}

void InstallNativeHooks() {
    wounds::Install();
    charge::InstallHooks();
    g_sensesHooked = Hook(kTargetTickRva, kTargetTickBytes, reinterpret_cast<void*>(&TargetTickDetour),
                          reinterpret_cast<void**>(&g_targetTick), "the targeting component's tick");
    if (g_sensesHooked) {
        Hook(kPositionRva, kPositionBytes, reinterpret_cast<void*>(&PositionDetour),
             reinterpret_cast<void**>(&g_position), "the AI's where-is-it");
        Hook(kPickRva, kPickBytes, reinterpret_cast<void*>(&PickDetour), reinterpret_cast<void**>(&g_pick),
             "the head tracking choice");
        Hook(kFlankStartRva, kFlankStartBytes, reinterpret_cast<void*>(&FlankStartDetour),
             reinterpret_cast<void**>(&g_flankStart), "the flanking move's start");
        Hook(kFlankSpotRva, kFlankSpotBytes, reinterpret_cast<void*>(&FlankSpotDetour),
             reinterpret_cast<void**>(&g_flankSpot), "the flanking spot search");
    } else {
        Log("AI targeting stays stock");
    }
    Hook(kHeardRva, kHeardBytes, reinterpret_cast<void*>(&HeardDetour), reinterpret_cast<void**>(&g_heard),
         "AddExposedToStimulusTag");
    Hook(kHearingRva, kHearingBytes, reinterpret_cast<void*>(&HearingDetour), reinterpret_cast<void**>(&g_hearing),
         "the hearing handler");
    Hook(kVoiceRva, kVoiceBytes, reinterpret_cast<void*>(&VoiceDetour), reinterpret_cast<void**>(&g_voice),
         "PlayRawVO");
    g_meleeHooked = Hook(kMeleeRva, kMeleeBytes, reinterpret_cast<void*>(&MeleeDetour),
                         reinterpret_cast<void**>(&g_melee), "AI_DoMelee");
    Hook(kGateRva, kGateBytes, reinterpret_cast<void*>(&GateDetour), reinterpret_cast<void**>(&g_gate),
         "the action gates");

    Hook(kStunRva, kStunBytes, reinterpret_cast<void*>(&StunDetour), reinterpret_cast<void**>(&g_stun), "StartStun");
    Hook(kSprayRva, kSprayBytes, reinterpret_cast<void*>(&SprayDetour), reinterpret_cast<void**>(&g_spray),
         "StartPepperSprayed");
    Hook(kTaserRva, kTaserBytes, reinterpret_cast<void*>(&TaserDetour), reinterpret_cast<void**>(&g_taser),
         "StartBeingTasered");

    Hook(kLeanRva, kLeanBytes, reinterpret_cast<void*>(&LeanDetour), reinterpret_cast<void**>(&g_lean), "Lean");
    Hook(kLeanRoomRva, kLeanRoomBytes, reinterpret_cast<void*>(&LeanRoomDetour),
         reinterpret_cast<void**>(&g_leanRoom), "the room there is to lean");
    Hook(kPassedRva, kPassedBytes, reinterpret_cast<void*>(&PassedDetour), reinterpret_cast<void**>(&g_passed),
         "what a lean's sweep passes through");
    Hook(kPoseRateRva, kPoseRateBytes, reinterpret_cast<void*>(&PoseRateDetour),
         reinterpret_cast<void**>(&g_poseRate), "how often a body is posed");

    parity::Install();
    resolve::InstallHooks();
    hiding::InstallHooks();
    vip::InstallHooks();
    Hook(kOverrideRva, kOverrideBytes, reinterpret_cast<void*>(&OverrideDetour), reinterpret_cast<void**>(&g_override),
         "a move style's override");

    // Without the police question, reloading stays as the game has it.
    if (Hook(kPoliceRva, kPoliceBytes, reinterpret_cast<void*>(&PoliceDetour), reinterpret_cast<void**>(&g_police),
             "whether a character is police")) {
        Hook(kMagazineRva, kMagazineBytes, reinterpret_cast<void*>(&MagazineDetour),
             reinterpret_cast<void**>(&g_magazine), "a magazine's reload");
        Hook(kShellRva, kShellBytes, reinterpret_cast<void*>(&ShellDetour), reinterpret_cast<void**>(&g_shell),
             "a shotgun shell's loading");
        Hook(kHopperRva, kHopperBytes, reinterpret_cast<void*>(&HopperDetour), reinterpret_cast<void**>(&g_hopper),
             "a pepperball hopper's change");
        Hook(kShouldReloadRva, kShouldReloadBytes, reinterpret_cast<void*>(&ShouldReloadDetour),
             reinterpret_cast<void**>(&g_shouldReload), "ShouldReload");
        Hook(kStartReloadRva, kStartReloadBytes, reinterpret_cast<void*>(&StartReloadDetour),
             reinterpret_cast<void**>(&g_startReload), "the start of an AI's reload");
        if (g_magazine && g_shell && g_startReload) ammotypes::InstallHooks();
    }

    if (Cfg().trace || Cfg().stage) {
        Hook(kDamageRva, kDamageBytes, reinterpret_cast<void*>(&DamageDetour), reinterpret_cast<void**>(&g_damage),
             "the damage of a round");
    }

    breachthrow::InstallHooks();
    doorpull::InstallHooks();
    doorforce::InstallHooks();
    traps::InstallHooks();
    g_doorsHooked = Hook(kInteractRva, kInteractBytes, reinterpret_cast<void*>(&InteractDetour),
                         reinterpret_cast<void**>(&g_interact), "a door's use");
    if (g_doorsHooked && Code(kLineTextSlipRva[0], kLineTextSlip, "the prompt's fourth line") &&
        Code(kLineTextSlipRva[1], kLineTextSlip, "the prompt's fourth line") &&
        Code(kLineShownSlipRva, kLineShownSlip, "the prompt's fourth line")) {
        Hook(kLineTextRva, kLineTextBytes, reinterpret_cast<void*>(&LineTextDetour),
             reinterpret_cast<void**>(&g_lineText), "a prompt line's text");
        Hook(kLineShownRva, kLineShownBytes, reinterpret_cast<void*>(&LineShownDetour),
             reinterpret_cast<void**>(&g_lineShown), "a prompt line's showing");
    }

    Hook(kSpawnRva, kSpawnBytes, reinterpret_cast<void*>(&SpawnDetour), reinterpret_cast<void**>(&g_spawn),
         "the spawning of a round");

    g_triggerHooked = Hook(kAimRva, kAimBytes, reinterpret_cast<void*>(&AimDetour), reinterpret_cast<void**>(&g_aim),
                           "ComputeAimAndTrace");
    if (!g_triggerHooked) {
        Log("AI fire stays stock");
        return;
    }
    const bool trigger = Hook(kTryFireRva, kTryFireBytes, reinterpret_cast<void*>(&TryFireDetour),
                              reinterpret_cast<void**>(&g_tryFire), "TryFireWeapon");
    const bool tick = Hook(kTickRva, kTickBytes, reinterpret_cast<void*>(&TickDetour),
                           reinterpret_cast<void**>(&g_tick), "the game mode's tick");
    if (!trigger || !tick) Log("No bursts or automatic fire: one round at a time, mode chosen by the game");
    if (trigger && tick) g_muzzle = reinterpret_cast<MuzzleFn>(Code(kMuzzleRva, kMuzzleBytes, "the weapon's own fire"));
    if (g_muzzle) Log("NeoAI can fire for the AI ([Features] OwnTrigger)");
    else LogAlways("NeoAI cannot fire for the AI here: the game fires and NeoAI can only refuse");
}

bool AppendTo(void* array, void* pointer) {
    auto& raw = *static_cast<RawArray*>(array);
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
    static_cast<void**>(raw.data)[raw.num++] = pointer;
    return true;
}

void FreeArray(void* array) {
    using FreeFn = void(__fastcall*)(void*);
    static const auto give = reinterpret_cast<FreeFn>(Code(kFreeRva, kFreeBytes, "FMemory::Free"));
    auto& raw = *static_cast<RawArray*>(array);
    if (give && raw.data) give(raw.data);
    raw = {};
}

void SetSuspectCoverCap(bool stock) {
    static std::uint8_t* at = nullptr;
    static bool looked = false;
    if (!looked) {
        looked = true;
        auto* code = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr)) + kCoverCapRva;
        if (Matches(code, kCoverCapBytes) && code[kCoverCapJump] == kCapped) at = code + kCoverCapJump;
        else LogAlways("The damage cap through cover does not match its signature, not touched");
    }
    const std::uint8_t want = stock ? kCapped : kUncapped;
    if (!at || *at == want) return;
    DWORD old = 0;
    if (!VirtualProtect(at, 1, PAGE_EXECUTE_READWRITE, &old)) {
        LogAlways("Could not change the damage cap through cover");
        at = nullptr;
        return;
    }
    *at = want;
    g_coverCapped = stock;
    DWORD ignored = 0;
    VirtualProtect(at, 1, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), at, 1);
    Log("Suspects' damage through cover: %s", stock ? "capped at 4.5, as the game has it" : "not capped, as the player's");
}

bool SuspectCoverCapped() {
    return g_coverCapped;
}

bool TriggerOwnable() {
    return g_muzzle && CanString();
}

bool TriggerHooked() {
    return g_triggerHooked;
}

bool CanString() {
    return g_tryFire && g_tickedAt && GetTickCount64() - g_tickedAt < 500;
}

bool SensesHooked() {
    return g_sensesHooked;
}

void Interact(void* useable, SDK::AActor* who, SDK::UObject* component) {
    if (g_interact) g_interact(useable, who, component);
}

bool DoorsHooked() {
    return g_doorsHooked;
}

bool UseKey(SDK::APlayerCharacter* player, int which, bool down) {
    const int i = which == 2 ? 1 : 0;
    void* code = Code(down ? kUseDownRva[i] : kUseUpRva[i], down ? kUseDownBytes[i] : kUseUpBytes[i], "the use key");
    if (!code) return false;
    reinterpret_cast<void(__fastcall*)(void*)>(code)(player);
    return true;
}

void Stun(SDK::UObject* character, std::uint8_t type, void* causer, float duration) {
    if (!game::IsAlive(character)) return;
    if (game::IsA(character, SDK::APlayerCharacter::StaticClass())) {
        // The player's own version of the same: what they see of it, and how long.
        static const auto player = reinterpret_cast<StunFn>(Code(kPlayerStunRva, kPlayerStunBytes, "the player's stun"));
        if (player) player(character, type, causer, duration);
    } else if (g_stun && game::IsA(character, SDK::ACyberneticCharacter::StaticClass())) {
        StunDetour(character, type, causer, duration);
    }
}

bool StunsHooked() {
    return g_stun != nullptr;
}

bool MeleeHooked() {
    return g_meleeHooked;
}

void CallMelee(SDK::AActor* character, SDK::AActor* target) {
    if (g_meleeHooked) MeleeDetour(character, target);
}

}  // namespace mod
