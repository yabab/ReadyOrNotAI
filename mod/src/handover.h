// How somebody who gives up goes about it (docs/design-surrender.md, 12): whether their gun is tossed or
// laid down slowly, and what a fake surrender consists of. Whether they give up at all is resolve.h's
// business. The game's own surrender runs underneath, for the ones who mean it and the ones who do not
// alike, so that nothing tells them apart before they show it. Game thread only.
#pragma once

#include <optional>

#include <neoai/resolve.h>

#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::handover {

struct Clips;  // the animations for one kind of gun

enum class Stage {
    None,
    Asked,    // the game has yet to have them at it
    Tossing,  // the game's own give-up animation, which lets go of the gun at once
    Laying,   // laying it down
    Kneeling, // on their way down to their knees after that
    Biding,   // there, with a sidearm on them and a mind to use it
    Showing,  // the pretending is over, and the gun on its way up
};

struct Draw {
    float margin = 0, shock = 0;   // neoai::PlanInput's
    // Test staging: this, whatever the odds.
    std::optional<neoai::Handover> how;
    std::optional<neoai::Ruse> ruse;
};

struct State {
    Stage stage = Stage::None;
    Draw draw;
    bool canPlace = false;
    neoai::Plan plan;
    neoai::ActorId on = 0;         // whom they are fooling
    neoai::Vec3 at;                // ...where they last knew them to be
    const SDK::AActor* gun = nullptr;  // what they are giving up
    const Clips* clips = nullptr;
    const SDK::UAnimMontage* playing = nullptr;  // ours, and its slot in the object table
    int playingIndex = -1;
    double begunAt = -100;         // at it
    double kneltAt = -100;
    double lookedAt = -100;
    double yell = -100;            // the last one dealt with
    float health = 1;
    bool dazed = false;            // the stun they are in has been dealt with
    double shownAt = -100;         // anybody can see what they are doing from here
    double readyAt = -100;         // the gun is up: no shot before
};

// What they have to do it with.
struct Means {
    bool canPlace = false;         // the gun in hand can be laid down
    const SDK::ABaseItem* sidearm = nullptr;  // carried, loaded and not in hand
};
Means MeansOf(const Agent& agent);

// They give up, or make as if to (`fake`): asks the game for it. False when somebody who would fake it has
// nothing to do it with. An honest one the game would not have at it just now is asked again (Ask).
bool Begin(Agent& agent, const Draw& draw, bool fake, neoai::ActorId on, const neoai::Vec3& at, double now);
// ...asking again.
void Ask(Agent& agent, double now);

enum class Outcome {
    Goes,      // on with it
    Done,      // nothing left to see to: they have given up
    Lapsed,    // they had, and the game has undone it
    Settled,   // was faking it, and has given up now
    Broken,    // was faking it, and was stopped with the gun still in hand: back in the fight
    GunUp,     // ...and has a gun up now
};
Outcome Update(SDK::UWorld* world, const Roster& roster, Agent& agent, double now);
// Down, or switched off: no more of it.
void Forget(Agent& agent, const char* why);

bool Busy(const Agent& agent);
// Nothing of the game's may cut in: they are faking it, or have a gun half way to the ground.
bool Holds(const Agent& agent);
// Making as if to give up, or just done with it and the gun not up yet.
bool Faking(const Agent& agent);
// ...and nothing to be seen of it: to anybody else they have given up.
bool Passes(const Agent& agent, double now);
// A hand or a gun is on its way: anybody can see it.
bool Reaching(const Agent& agent, double now);
const char* StageName(const Agent& agent);

void InstallHooks();
void Reset();

}  // namespace mod::handover
