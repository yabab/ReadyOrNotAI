// How AI move, in the game: the speed multiplier that holds them to what the player can do,
// getting down under fire, and keeping out of doorways, the player's way and lines of fire.
// The rules are in neoai/movement.h; what a civilian wants of their legs is read from
// civilian::State. Everything taken is given back, unchanged, when its switch goes off.
// Game thread only.
#pragma once

#include <string>

#include <neoai/movement.h>

#include "activities.h"
#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::movement {

struct State {
    // Speed.
    float base = 1;        // the game's own multiplier
    float written = -1;    // what NeoAI has in its place, -1: the game's is in force
    bool forced = false;   // a test set it: left alone until it lets go
    float cap = 0;         // cm/s now in force, 0: none
    neoai::Urgency urgency = neoai::Urgency::None;
    double ranAt = -100;   // last seen running
    double gaitAt = -100;  // the sprint gait last asked for

    // Getting down.
    bool down = false;     // crouched or cowering by NeoAI
    double poseAt = -100;  // went down or got up
    double cowerAt = -100;  // the cower montage last started
    double hurtAt = -100;  // suppression last at rise_below or more

    // Room for others.
    double doorSince = -1;   // standing in a doorway since
    double lineSince = -1;   // waiting for a line of fire since
    double waitUntil = -100; // hold still until
    neoai::Vec3 waitWay;     // where they were going when stopped
    activities::Given step;  // a step out of the way under way
    bool stepping = false;
    neoai::Vec3 stepTo;
    double stepAt = -100;
    neoai::Vec3 stepFrom;
    bool dodging = false;    // that step is out from under a gun, not to make room
    const char* note = "";
    double noteAt = -100;
    double nextThink = 0;
    neoai::Vec3 sent;  // where an officer's last move order took them, kept after they arrive
    double stalledSince = -1;  // standing still with a move order that is not being walked
    int pushes = 0;            // times the game moved them aside on their way to `sent`
    bool pushed = false;       // ...and they have not been set going again since
    bool followed = false;     // given no place by a team Move, and walked up to the others
};

// Once a frame, after whatever else moves them.
void Update(SDK::UWorld* world, Roster& roster, double now, bool change);
// Once a game frame: an officer's crouch flag, which the game takes back unless rewritten.
void Tick(Roster& roster);
void Reset();  // a new level
// Where the squad or a team was last told to Move To.
void TeamMoved(int team, const neoai::Vec3& at);
// An officer has been given an order, of whatever kind: what they were about before is over.
void Ordered(const void* officer);

// Whether they could take a step aside now: their feet are their own, and nothing has them on
// the way somewhere. Never an officer with a place to be by an order, whose step would take
// the order's place.
bool MayStep(const Agent& agent, double now);
// ...and has them take it, to the first of `spots` that can be walked to.
bool StepAside(SDK::UWorld* world, const Roster& roster, Agent& agent, const std::vector<neoai::Vec3>& spots, double now);

// Whether a gun can be fired: not while running, nor just after. True when Movement is off.
bool MayFire(Agent& agent, double now);

std::string Describe(const Agent& agent, double now);  // a line for the readout, may be empty
std::string Status(Agent& agent);                      // for the test stage
// Sets the speed multiplier by hand for a test (mult below 0: the game's own again).
bool Force(Agent& agent, float multiplier);
std::string Report();  // for the log; empty when nothing was done

// The player character's own figures, as last read.
const neoai::PlayerPace& Pace();
// False when the game's speed code is not what is expected: speeds are then left alone.
bool SpeedsAvailable();

}  // namespace mod::movement
