// What civilians do, in the game: what each has sensed goes to neoai/civilian.h, and the
// answer is carried out here (no stock movement action while they freeze, cower, hide or
// run; a refuge searched one path a frame; a walk of the game's own move activity) and by
// movement.cpp (standing still, getting down, the pace). Giving up is NeoAI's too: to an
// officer they have turned to look at, and none of the game's own ways (docs/design-surrender.md,
// section 9). So is what they do when they will not: hesitate, argue, back away or bolt, with the
// game's own moves, montages and voices. [Features] Civilians; needs Senses. Game thread only.
#pragma once

#include <array>
#include <string>
#include <vector>

#include <neoai/civilian.h>
#include <neoai/movement.h>

#include "activities.h"
#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::civilian {

enum class Refuge { None, Searching, Going, There, Nowhere };

// What the police want of them, and how far they are with it. Times negative: it is not so.
struct Answer {
    double yellFirst = -1, yellLast = -1;     // yells they have not answered yet
    double calledAt = -1;                     // yelled at in a hiding spot, and not out of it yet
    double lookingSince = -1, lookedAt = -1;  // at an officer
    double gunSince = -1, gunAt = -1;         // ...who has a gun on them
    double deafUntil = -1;                    // having refused
    bool turning = false;                     // coming round to them, or held on them
    double turnedAt = 0;
    float turnSpeed = 0;                      // degrees a second, this time
    neoai::Vec3 lookAt;                       // what the game was asked to hold their eyes on
    bool thought = false;                     // made up their mind once, this encounter
    int refused = 0;                          // times told and would not, this encounter
    bool paced = false;
    neoai::GiveUpPace pace;                   // how long they take this time
    float odds = -1;                          // of the last draw
    bool begun = false, behind = false;       // this encounter; ...by an officer at their back
    bool mulls = false;                       // hands half up while they take it in
    // What they did about it instead, the last time they would not; refusedAt negative: nothing.
    neoai::Refusal refusal = neoai::Refusal::Hesitate;
    bool refusing = false;                    // still at it
    double refusedAt = -1, refusesUntil = -1;
    neoai::Vec3 boltFrom;                     // the officer they ran from
    double spokeAt = -100, steppedAt = -100;
    double gameAt = -100;                     // last logged that the game would have had them give up
};

struct State {
    neoai::Temperament temperament = neoai::Temperament::Freezer;
    bool picked = false;
    bool letGo = false;               // the game's actions told to give way, once given up
    int forced = -1;                  // a temperament a test set
    neoai::CivilianDecision decision;
    neoai::CivilianInputs inputs;     // what it was made from
    double since = 0;
    double nextThink = 0;
    double shoutedAt = -1000;         // last shouted at by police
    float gasPatience = -1;           // s they stand tear gas this time; negative: not in any
    double toldToWalk = -100;         // in it: when they were last told to go on
    Answer answer;

    // What they want of their legs.
    bool still = false, crouch = false;
    neoai::Urgency urgency = neoai::Urgency::None;

    neoai::Vec3 danger;               // where they last sensed it
    neoai::Vec3 police;               // where they last saw or heard an officer
    bool focused = false;
    neoai::Vec3 focus;

    // Somewhere to go.
    Refuge refuge = Refuge::None;
    neoai::Vec3 spot, soughtFrom;     // the refuge, and the danger it was chosen against
    double soughtAt = -100;
    int tries = 0;
    std::array<int, neoai::kRefugeRefusals> refused{};  // why spots were passed over, for the log
    float best = -1;
    neoai::Vec3 bestSpot;
    float bestWalk = 0;
    activities::Given walk;
    bool walking = false;
    double deadline = 0, movedAt = 0;
    int reissues = 0;                 // times told to walk on from toldAt (neoai::WalkOn)
    neoai::Vec3 toldAt;
    double retryAt = 0;

    // Breaking out through a locked door ([Breach] Civilians): that way of rooms.h, or -1.
    int exit = -1;
    bool kicking = false;         // at the door
    int kicks = 0;                // tries begun
    bool landed = false;          // this try's boot has met the door
    double exitAt = 0;            // when they got to it, then when this try began
    double kickSeconds = 0;       // how long this try's animation runs
    double exitTriedAt = -1000;
};

// Once a frame: thinks, walks, and weighs one refuge spot.
void Update(SDK::UWorld* world, Roster& roster, double now, bool change);
// Whether the game may pick this action for a civilian now.
bool ActionWanted(const Agent& agent, const SDK::FAIActionData& action);
// Test staging: this is what they do about the officer they know of, whatever the odds.
bool Force(Agent& agent, neoai::Refusal what, double now, std::string& why);
// Whether the game may make them give up now, by whatever way it got there. Asked by the hook on
// giving up; notes the refusals.
bool GameSurrenders(Agent& agent);
// Whether placement may still move them about (to watch from where they are).
bool MayPlace(const Agent& agent);
// Gives their legs back to the game.
void Release(Agent& agent, const char* why);
void Reset();  // a new level

// One random spot weighed as a refuge from a danger at `from`: what it is worth, negative when it
// will not do. For suspects who want out of sight.
float TryRefuge(SDK::UWorld* world, const Roster& roster, const Agent& agent, const neoai::Vec3& from,
                const neoai::RefugeLimits& limits, neoai::Vec3& spot);

// For the test stage: `samples` spots weighed as for one in `state` who sensed the danger at
// `danger`, a line each and a count at the end.
std::vector<std::string> Survey(SDK::UWorld* world, const Roster& roster, const Agent& agent,
                                neoai::CivilianState state, const neoai::Vec3& danger, int samples);

std::string Describe(const Agent& agent);  // a line for the readout, may be empty
std::string Status(const Agent& agent);    // for the test stage
std::string Report();                      // for the log; empty when nothing was done

}  // namespace mod::civilian
