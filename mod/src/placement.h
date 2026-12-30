// Placement with intent: a spot, and a lean from it, that show the threat while showing
// less of oneself. Spots come from the edges of whatever hides the threat, from the game's
// cover points and from door frames; each lean is judged by where the character's own
// skeleton would be, without posing anyone (lean::Leaned), and the threat is only where
// the character believes it to be. That settles which way they lean; how far is worked out
// for every look, and kept up while it lasts: just far enough to see and shoot what they are
// after, as well as they judge it. Before any contact a suspect who has heard something, or
// is waiting, takes up such a position on a way in: a doorway, or where the sound was.
// Game thread only.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <neoai/core.h>
#include <neoai/engage.h>

#include "lean.h"
#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::placement {

enum class Phase { Idle, Moving, Holding };

struct State {
    Phase phase = Phase::Idle;
    neoai::ActorId threat = 0;
    neoai::Vec3 threatAt;  // where it was believed to be when this was decided
    neoai::Vec3 spot;      // the actor location to hold
    neoai::Vec3 goal;      // the same on the navmesh, to walk to
    neoai::Lean peek = neoai::Lean::None, hide = neoai::Lean::None;
    // Of the peek and hide poses; `shows` is brought up to date as they lean.
    float sees = 0, shows = 1, hideShows = 1;
    bool peeking = true;
    lean::Amount peekAt, hideAt;  // how far they lean that way, this time
    neoai::LeanDraw draw;         // how they judge it, this time
    bool judged = false, judgedPeeking = false;  // whether that is drawn, and for which of the two
    bool fitted = false;          // peekAt is worked out for this look
    double lookAt = -100, adjustAt = -100;  // when it began, and when next to see if it still serves
    float enough = 1, past = 0;   // the least that serves, 0 hidden to 1 all the way, and cm beyond it
    neoai::Vec3 eyesOff, muzzleOff;  // how far the body is from where leaning was to put it, own frame
    neoai::Vec3 fitFrom, fitThreat;  // where both were when peekAt was last worked out
    float lower = 1;              // hips and knees in sight at this spot
    double switchAt = 0;    // next change between peeking and hiding
    double nextSearch = 0;  // when to look for something better
    double decidedAt = -100;
    double moveDeadline = -100, slowAt = -100;
    float moveDistance = 0;  // how far it was to go
    neoai::Vec3 focus;       // the point we last told it to look at
    bool focused = false;
    double movedAt = -100;   // when it was last sent somewhere, and where the threat was
    neoai::Vec3 movedThreat;
    bool checked = false;    // the lean reached has been checked against what was expected
    neoai::Vec3 idleAt, idleThreat;  // where both were when standing was last as good as it got
    float doors = 0;  // how far the doors around stood open when this was decided
    bool civilian = false;
    bool approach = false;    // watching a way in: nobody is known to be there
    double stillSince = -1;   // standing since, -1: on the move
};

// A doorway of the level: the middle of it on the floor, and which way it faces.
struct Doorway {
    neoai::Vec3 middle, across;
    float width = 100;  // of the opening
};
const std::vector<Doorway>& Doorways(SDK::UWorld* world);
const std::vector<neoai::Vec3>& CoverPoints(SDK::UWorld* world);  // on the floor

void Reset();  // a new level
// Once a frame: carries out what has been decided, and works on one character's search.
void Update(SDK::UWorld* world, Roster& roster, double now, bool change);
// Lets go of whatever placement has the character doing.
void Cancel(Agent& agent, double now);
// A line for the readout, empty when there is nothing to say.
std::string Describe(const Agent& agent);
// What was done since the last call, for the log; empty when nothing was.
std::string Report();

}  // namespace mod::placement
