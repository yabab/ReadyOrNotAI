// Runs the mod: owns the per-AI state, reacts to game events and draws the overlay.
// Everything here runs on the game thread.
#pragma once

#include "sdk.h"


namespace mod::fire {
struct Pull;
struct Due;
}

namespace mod::director {

enum class Event {
    GrenadeDetonated,  // object: ABaseGrenade
    RoundDetonated,    // object: AGrenadeProjectile, out of a launcher
    Shout,             // object: the character shouting
    Scream,            // object: the character screaming
    WeaponFired,       // object: ABaseMagazineWeapon, params: the RPC's direction and origin
    WeaponEcho,        // the same shot as broadcast by the game
    Damaged,           // object: the character hurt
    Downed,            // object: the character killed or incapacitated
    Breach,            // object: the door blown or kicked in
    DoorDamaged,       // object: the door, params: what did it (a ram or a kick counts)
    Posed,             // object: an anim instance whose pose has just been evaluated
    PointDamage,       // object: the weapon (or character) reporting a hit, params: what it struck
    DamageBlocked,     // object: the character whose armour stopped a round
    Hitscan,           // object: the weapon, params: the shot's broadcast line
    MeleeSweep,        // object: the character whose swing has reached its notify
    Meleed,            // object: the character struck, params: who struck
};

// A safe point, at most once a frame.
void Frame();
// A press of the use key on a door, before the game acts on it: true when NeoAI answers it
// later instead (doors.h).
bool Deferred(void* useable, SDK::AActor* who, SDK::UObject* component);
// The game is about to set or show the fourth line of a floating prompt: true when that
// prompt is the one NeoAI wrote a line for (doors.h).
bool OwnsLine(const void* prompt);
// Called before the game handles the event. Returns true to stop it from happening, which
// only ever applies to WeaponFired.
bool OnEvent(Event event, const SDK::UObject* object, void* params);
// Whether NeoAI has this character's lean in hand, so that the game's own is to leave it alone.
bool HoldsLean(const SDK::UObject* character);
// Whether something of NeoAI's needs this character's body posed on every frame (pose.h).
bool KeepsPosed(const SDK::UObject* character);
// Whether the game may make this character give up now (resolve.h).
bool MaySurrender(const SDK::UObject* character);
// A character playing dead has been found out. True when what comes of it is NeoAI's to decide.
bool FoundOut(const SDK::UObject* character);
// An AI is about to pull the trigger. Returns true to keep its finger off it.
bool HoldTrigger(fire::Pull& pull);
// Whether NeoAI's trigger is the one that fires for this shooter, so that the game's pull only
// says whom it would shoot. Notes it.
bool Takes(const fire::Pull& pull);
// fire::Chamber for an owned pull.
SDK::ABaseMagazineWeapon* Chamber(const fire::Pull& pull);
// The game's trigger function has returned from a pull NeoAI is following.
void AfterPull(fire::Pull& pull);
// Once a frame, from the game's own tick: the rounds of running bursts that are ready to
// be fired are written to `out`; returns how many.
int GameTick(fire::Due* out, int capacity);
// The aim error, degrees per axis, that the state of whoever holds `weapon` puts on its next
// round: nothing unless it is the player's and [Features] PlayerPenalties is on.
float ShotPenalty(SDK::AActor* weapon);
// An AI is about to swing at `target`. Returns true to keep the swing back.
bool HoldSwing(const SDK::UObject* attacker, const SDK::UObject* target);
// The game's swing function has returned.
void SwingStarted(const SDK::UObject* attacker);
// The AI's decision system is weighing an action: false to leave it out.
bool ActionWanted(const SDK::UObject* controller, const SDK::FAIActionData& action);
// A trigger pull with no target: whether it is a round of the shooter's string through cover.
bool BlindPull(fire::Pull& pull);
// The game has worked out that round's line: turn it onto the string's point.
bool AimBlind(fire::Pull& pull);
// The master switch (Insert): whether NeoAI may change anything.
bool Changing();
// The master switch (Insert), for the test stage.
void SetMaster(bool on);
// Whether `key` went down since the last call with this `wasDown`, in a window of the game.
bool KeyPressed(int key, bool& wasDown);

// The stock targeting component's tick, before (`after` false) and after it has run.
void TargetingTick(const SDK::UObject* component, bool after);
// The stock AI (`controller`) has been told where `actor` is: may move `where`.
void PositionOf(const SDK::UObject* controller, const SDK::UObject* actor, SDK::FVector& where);
// Head tracking is about to settle on `actor`. False to have it look elsewhere.
bool MayLookAt(const SDK::UObject* component, const SDK::UObject* actor);
// The controller is about to run a search that reads where its target really is. Returns its
// targeting component when NeoAI has not seen that target, so that the target can be taken
// away for the call; else null.
SDK::UTargetingComponent* UnseenTarget(const SDK::UObject* controller);
// The stock AI is handing over a noise made at `made`, seconds ago perhaps, and is about to
// report `place` with it: moved back to `made` when it says where the maker is by now.
void HandedOver(const SDK::AActor* maker, const SDK::FVector& made, SDK::FVector& place);
// Its hearing handler has run for a noise of `source`'s: their present place is not to stay
// behind as the last known position of someone `controller` has not seen.
void AfterHearing(const SDK::UObject* controller, const SDK::UObject* source, const SDK::FVector& made);
// The stock AI `controller` is about to be told of a noise made at `made` by `source`, the
// character or the door it came from. False when it does not carry to them: they are not told.
bool Carries(const SDK::UObject* controller, SDK::AActor* source, const SDK::FName& tag, const SDK::FVector& made);
// The stock AI `controller` heard a noise.
void Heard(const SDK::UObject* controller, const SDK::FName& tag, const SDK::FVector& location,
           const SDK::UObject* instigator);
// Something less than lethal is about to stop `character`: `stun` is the game's EStunType.
// True when it is not to: drugged, they shrug off a single one.
bool Stunned(const SDK::UObject* character, int stun);
// `officer` is about to see to their gun: true when they are to put in a magazine of another type
// (ammotypes.h).
bool AmmoDue(const SDK::UObject* officer);
// `character` speaks the line `key`.
void Voice(const SDK::UObject* character, const SDK::FString& key);

}  // namespace mod::director
