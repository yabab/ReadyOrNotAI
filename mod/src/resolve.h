// Whether a suspect gives up, on every difficulty, and what they do if they do not
// (core/include/neoai/resolve.h, docs/design-surrender.md). NeoAI alone decides it: the game's own
// ways of giving up are refused, and it is only thought about with an officer's gun on them and
// nothing in between. Told to by somebody who does not have them, they hide, get away, stay or
// cover the way in. Shot and still up, some play dead. Game thread only.
#pragma once

#include <optional>
#include <string>

#include <neoai/civilian.h>
#include <neoai/resolve.h>

#include "activities.h"
#include "handover.h"
#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::resolve {

// The officers who have a suspect: a gun on them, close enough, and nothing in between.
struct Held {
    int officers = 0;
    neoai::From from = neoai::From::Front;  // of the one furthest round behind them
    neoai::ActorId who = 0;                 // ...that one
    bool known = false;                     // they have seen or heard one of them
};

struct State {
    neoai::Defiance what = neoai::Defiance::Yield;  // what they are doing instead
    double until = -100;       // nothing talks them down before then
    int refused = 0;           // times this encounter
    int stood = 0;             // ...and since the level began
    double yell = -100;        // game time of the last yell dealt with
    double hit = -100;         // ...and of the last less-lethal hit, or stun
    double hitAskedAt = -100;  // when one last had them make up their mind
    double begunAt = -100;     // the stand they are making
    bool stunLogged = false;   // for the log: in a stun, or finding their feet after it
    double stunFrom = -100, stunLogAt = -100;
    double missedAt = -100;    // ...and last there to be asked, with nobody on them after all
    bool asked = false;        // they have thought about it this encounter
    Held held;
    double heldAt = -100;      // last looked who has them
    double gunSince = -1;      // somebody has had them since; negative: nobody does
    double gunLast = -100;
    float health = 1;          // when the stand began: hurt since, it is over
    bool focused = false;
    bool covering = false;     // on the way in, not on somebody
    neoai::Vec3 focus;

    double settledUntil = -100;  // yelled at unseen, they are at what they chose to do about it

    // A gun nobody has seen, on its way out: they turn it on this one.
    bool reaching = false;
    double reachedAt = -100, reachAsked = -100;
    neoai::ActorId reachFor = 0;
    bool drawing = false;      // in hand, and coming up: no use to them yet
    double drawnAt = -100;
    // One who passes for a civilian takes as long over it as one, and shows as much.
    bool paced = false, handsUp = false;
    neoai::GiveUpPace pace;
    double mullSince = -1;

    activities::Given grab;    // for a hostage, until it is over

    // Backed away, and will lie in wait for whoever follows once out of their sight.
    bool lurks = false;
    double lurkUntil = -100;
    neoai::Vec3 lurkFrom;

    // Having given up: seen to until the game has them at it.
    double gaveUpAt = -100, askedAt = -100;
    bool complied = false;

    bool faked = false;        // made as if to: once is all anybody would fall for
    float hold = 0;            // s nothing talks them down for, once that is over

    // Shot by one of the police, not looked into yet; and playing dead, drawn at the first hit that
    // allows it, not at every round of a burst, and done once.
    double struckAt = -100;
    float struckFrom = 0;      // cm to whoever shot them
    std::optional<bool> feigns;
    bool feigned = false;
    bool lying = false;        // at it, by whoever's doing
    // Found out: once on their feet they make up their mind, told to if somebody yelled.
    double caughtAt = -1, riseAt = -1, upAt = -1;
    bool caughtTold = false;
    double stoodUpAt = -1;     // got up from it

    // Looking for somewhere out of sight, a spot a frame.
    bool seeking = false;
    int tries = 0;
    float best = -1;
    neoai::Vec3 spot, from;
};

// The difficulty NeoAI plays to: the game's, unless [Mod] DefianceLevel says otherwise.
neoai::Difficulty Level(SDK::UWorld* world);
// ...the last one read, and in words, for the readout.
neoai::Difficulty Level();
const char* LevelName();

bool Standing(const Agent& agent, double now);
// Playing dead, getting up from it, or found out and yet to make up their mind: no officer opens on them.
bool Floored(const Agent& agent, double now);
// Got up from playing dead and is giving up, and the game has yet to have them at it. Of nobody else: an
// officer cannot tell what somebody means to do.
bool GivingUp(const Agent& agent, double now);
// Going through the motions of giving up, and not meaning it.
bool Shamming(const Agent& agent);
// Going for a hostage or holding one, and NeoAI's doing: the game's own actions wait.
bool Grabbing(const Agent& agent);
// Given up, making as if to, getting up from playing dead or in a hiding spot: they shoot at nobody.
bool HandsOff(const Agent& agent);

// Whether this action of the game's is a surrender of some kind, a hesitation or an argument.
// Cheap: asked for every action the game weighs.
bool Concerns(const SDK::FAIActionData& action);
// Whether it is one of the game's hesitations, standing or moving.
bool Hesitation(const SDK::FAIActionData& action);
// ...and whether the stock AI may take it now.
bool ActionWanted(const Agent& agent, const SDK::FAIActionData& action, double now);
// Whether the game may make them give up now, by whatever way it got there.
bool MaySurrender(const Agent& agent);
// The game has found out one who plays dead, and would have them give up for certain. True when they get
// up instead and decide by the one draw.
bool FoundOut(Agent& agent, double now);
// The same as MaySurrender, asked by the hook on giving up: counts the refusals.
bool GameSurrenders(const Agent& agent);

// Damage from somebody `distance` cm away has reached them.
void Struck(Agent& agent, const Agent& by, float distance, double now);
void Update(SDK::UWorld* world, Roster& roster, double now, bool change);
void InstallHooks();

// Test staging: this is what they do about the nearest officer, whatever the odds.
bool Force(SDK::UWorld* world, Roster& roster, Agent& agent, neoai::Defiance what, double now, std::string& why,
           const handover::Draw& how = {});
// Who has them and what the odds are.
std::string Status(SDK::UWorld* world, const Roster& roster, const Agent& agent, double now);
std::string Report();  // for the log; empty when nothing was done
void Reset();

}  // namespace mod::resolve
