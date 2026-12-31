// Suspects who have heard a fight break out elsewhere going to watch a doorway or a
// passageway from cover, gun up, until whoever made the noise comes through it
// (core neoai/ambush.h, docs/design-tactics.md "Ambushes"). Game thread only.
#pragma once

#include <string>
#include <vector>

#include <neoai/ambush.h>

#include "activities.h"
#include "sdk.h"
#include "tactics.h"

namespace mod {

struct Agent;
class Roster;

namespace ambush {

enum class Phase { Idle, Waiting, Choosing, Going, Holding, Sprung };
const char* PhaseName(Phase phase);

struct State {
    Phase phase = Phase::Idle;
    neoai::Trouble trouble;                  // what they have heard of it
    neoai::Commotion noise = neoai::Commotion::Gunshot;  // the latest
    std::string through;                     // and what it came through, for the log
    double heardAt = -100, triedAt = -100;   // rate limits
    int decided = 0;                         // the episode they have made their mind up on
    double since = 0;                        // when this phase began
    double joinedAt = 0;                     // when they made up their mind to go
    double goAt = 0;                         // when they move off
    // What they watch and where from.
    int way = -1;                            // rooms::Building way
    neoai::Vec3 watch;                       // the point in the opening the sights are kept on
    neoai::Vec3 spot;                        // where they wait (their feet)
    float shown = 1;                         // share of them seen from the opening
    std::vector<int> tried;                  // openings weighed and found wanting
    // Places still to be weighed, and the best of those weighed.
    std::vector<neoai::Vec3> candidates;
    std::size_t next = 0;
    float best = -1, bestShown = 1, bestWalk = 0;
    neoai::Vec3 bestSpot;
    // Walking there.
    activities::Given walk;
    double deadline = 0, movedAt = 0;
    int reissues = 0;
    bool unseen = false;  // too far for the game to walk: deadline is when they would be there
    bool focused = false;
    bool strayed = false;  // their eyes have been taken off it, and logged
    bool squared = false;  // walking the last step onto the spot, for room before the gun
    bool strafed = false;  // put into the fighting stance by us, for the gun to be raised
    double armedAt = -100; // last asked to draw the gun they had put away
    double stanceAt = -100;  // last told the animation they are in the fighting stance
    float blockedCm = 0;   // their gun's low-ready range, for the places weighed
    double roomAt = -100;  // when the room before the gun was last asked, where they stand
    int steps = 0;         // taken to make room, this wait
    // Once the enemy is in view.
    float limit = -1;      // s they may dither before they are made to act; negative: the game's own
    bool pressed = false;  // that time ran out and the trigger is being pulled for them
    bool told = false, late = false;  // the log has their first round, or that none came
    neoai::Vec3 pressAt;   // where they were turned to for it
    // Bracing for someone heard running (neoai::BracesForRunner).
    bool brace = false;    // holding for that, where they stood
    int waysOff = 0;       // openings between the noise and them, by the way of `way`
    neoai::Trouble runner;  // the running they have heard, one episode until it is quiet
    double ranAt = -100, listenedAt = -100, turnedAt = -100;
    double saidAt = -100;  // the last steps written to the log
    double facedAt = -100;  // the body last turned toward what they make ready for
    double paranoidAt = -100;  // drugged, last shot at a way in for a noise beyond it
};

// A noise of a fight: every suspect it carries to takes note. `maker` made it, if anybody.
void Heard(SDK::UWorld* world, Roster& roster, neoai::Commotion what, const neoai::Vec3& at, const Agent* maker,
           double now);
// Somebody of the other side is kicking or ramming the door at `at`: one drugged, in the room
// behind it, may open fire at it.
void Banged(SDK::UWorld* world, Roster& roster, const neoai::Vec3& at, const Agent* maker, double now);
void Update(SDK::UWorld* world, Roster& roster, double now, bool change);
// Sets one up against somebody they have just got away from, last known to be at `where`: they are
// in no fight now, but they have been, which one who only hears of trouble has not. False when it
// is not for them.
bool LieInWait(Agent& agent, const neoai::Vec3& where, double now);

// Making their way to their place: nothing else of NeoAI's orders them about.
bool Going(const Agent& agent);
// Set on an ambush, from making up their mind until it is over: the tactics and the search
// leave their feet alone.
bool Owns(const Agent& agent);
// While they wait: the point they wait on, for placement to lean and peek towards.
bool Watching(const Agent& agent, neoai::Vec3& at);
// False: hold a stock move back.
bool ActionWanted(const Agent& agent, tactics::Move move);
// False: their allowance for dithering is spent, and the game's hesitating is held back.
bool MayHesitate(const Agent& agent, double now);

void Release(Agent& agent, const char* why);
void Reset();
std::string Describe(const Agent& agent);  // "" when not at it
std::string Status(const Agent& agent);    // for the tests
std::string Report();                      // "" when nothing happened since the last

}  // namespace ambush
}  // namespace mod
