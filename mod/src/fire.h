// Every shot passes through here before the game acts on it: whether an AI takes it, how
// many rounds and in which mode, where each one goes, and who it frightens. Game thread only.
#pragma once

#include <cstdint>
#include <string>

#include "agents.h"

namespace mod::fire {

// One call of the game's TryFireWeapon, which fires at most one round.
struct Pull {
    const SDK::UObject* activity = nullptr;  // null when only the aim could be hooked
    int activityIndex = -1;
    const SDK::UObject* shooter = nullptr;
    const SDK::UObject* target = nullptr;

    bool blind = false;  // a round of a string at a place, not at someone
    bool owned = false;  // NeoAI's own trigger: the round goes only when expressly allowed

    // Filled in when NeoAI lets the round go and has to see what became of it.
    bool tracked = false;
    int magazine = 0;  // rounds in the weapon before
    int shots = 0;     // the shooter's shot count before
    std::int32_t* modeCount = nullptr;  // the weapon's selector list, hidden for this call
    std::int32_t savedModeCount = 0;

    void RestoreModes() {
        if (modeCount) *modeCount = savedModeCount;
        modeCount = nullptr;
    }
};

// A round of a running string that the game's weapon is ready for.
struct Due {
    const SDK::UObject* activity;
    const SDK::UObject* target;  // null: a blind round
    bool owned;                  // NeoAI fires it; else it is asked of the game's trigger
};

// The game's AI has pulled at `target`, where NeoAI's trigger is the one that fires: noted as
// what it would shoot.
void GameAsks(Agent& shooter, const Agent& target, double now);
// Readies an owned pull: writes the line its round would leave along (the muzzle's, until the
// aim is worked out) and returns the gun; null when there is none.
SDK::ABaseMagazineWeapon* Chamber(Roster& roster, const Pull& pull);
// The least wait before the weapon's next round, after one NeoAI fired.
void Cycle(SDK::ABaseMagazineWeapon* weapon);

// Starts a string at `aim`: the game's own scripted fire brings the gun round to it, and
// each round is pulled from the game's tick. False when the game cannot do it now. `about`: what
// set it off, for the log.
bool StartBlind(Agent& shooter, const neoai::Vec3& aim, int rounds, neoai::CoverFire kind,
                const neoai::ShooterState& state, bool launcher, double now, std::string about = {});
void EndBlind(Agent& shooter, const char* why);
// Whether an officer may fire at `target` through cover: they had just seen them as someone they
// were allowed to shoot, and nothing they would answer for has changed since.
bool MayFireThrough(const Roster& roster, const Agent& officer, neoai::ActorId target, double lastSeen, double now);
// Whether `pull`, a call with no target, is a round of the shooter's string.
bool BlindPull(Agent& shooter, Pull& pull);
// The trace the game has just worked out, turned onto the string's point. False: no shot.
bool AimBlind(Agent& shooter);

// An AI is about to shoot `target` along the trace the game has just worked out. Decides
// whether it should, and if so where the bullet really goes. `change` is false while the
// master switch is off: the odds are still worked out for the overlay, nothing is altered.
// Returns true when the shot must not happen.
bool HoldTrigger(SDK::UWorld* world, Roster& roster, Agent& shooter, Agent& target, double now, bool change,
                 Pull* pull);

// The game's TryFireWeapon has returned from a tracked pull: counts the round if it left,
// and sets the weapon's cooldown for the next one.
void AfterPull(Roster& roster, Pull& pull, double now);

// The rounds that can be fired now: those of running strings, and with `own` (NeoAI's trigger
// is in charge) the first of whoever should be shooting. Ends the strings that no longer make
// sense. Returns how many were written to `out`.
int DueRounds(SDK::UWorld* world, Roster& roster, double now, bool change, bool own, Due* out, int capacity);

// A shot is going out: `params` is BaseMagazineWeapon.Server_OnFire's. Who it frightens,
// who hears it.
void OnShot(Roster& roster, SDK::ABaseMagazineWeapon* weapon, void* params, double now);

// What one listener makes of a shot by `shooter` made at `from`: the fright, and the noise
// to remember. False when they are not one to hear it.
bool HearShot(Agent& listener, const Agent& shooter, const neoai::Vec3& from, double now);

// Trace only. `params` is BaseMagazineWeapon.Multicast_OnFire's: logs how far the direction
// the game broadcasts is from the one planned, which shows any spread it adds itself.
void OnEcho(void* params);

// One line about the strings fired since the last call, empty if there were none.
std::string Report();

}  // namespace mod::fire
