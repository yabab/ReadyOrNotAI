// Suspects carrying out what the core decides (neoai/tactics.h): firing through cover at
// where they sensed someone, pushing, going round, giving ground, staying together, taking
// doors, and throwing what they carry. Everything comes from what that suspect saw and
// heard. The game's own behaviour runs unless NeoAI has a specific move. Game thread only.
#pragma once

#include <string>
#include <vector>

#include <neoai/tactics.h>

#include "activities.h"
#include "sdk.h"

namespace mod {
struct Agent;
class Roster;
}  // namespace mod

namespace mod::tactics {

// What a stock action would do with their legs.
enum class Move { Other, Borrowed, Movement };  // Borrowed: to a squadmate's knowledge
Move KindOf(const SDK::FAIActionData& action);

enum class Task { None, Move, Door, Throw };
// Where a door task has got to.
enum class DoorStage { Approach, Wait, Disarm, Peek, Act, Bang };
enum class ThrowStage { Equip, Release, Recover };
// For whoever picks the gait and stance (docs/design-movement-civilians.md).
enum class Urgency { Walk, Hurry, Run };

struct Step {
    neoai::Vec3 at;     // where to walk to
    int way = -1;       // rooms::Way gone through here, -1: none
    int fromRoom = -1;  // ...from this side
};

struct State {
    neoai::PostureState posture;
    neoai::PostureDecision decision;
    float drive = 0;

    Task task = Task::None;
    bool forced = false;                            // staged by a test: not undone by the switches
    neoai::Posture purpose = neoai::Posture::Stock;  // what the move serves
    Urgency urgency = Urgency::Walk;
    std::vector<Step> path;
    std::size_t step = 0;
    neoai::Vec3 enemyAt;                            // where they are believed to be

    // The walk under way.
    activities::Given walk;
    bool walking = false;
    neoai::Vec3 walkTo;
    double walkStarted = 0, walkDeadline = 0, movedAt = 0;
    int reissues = 0;
    bool unreachable = false;
    neoai::Vec3 walkFrom;                           // where they were when asked
    int walkFails = 0;                              // walks in a row that did not arrive
    double noWalkUntil = 0;
    neoai::Vec3 deadEnd;                            // where the last of those was going
    bool focused = false;
    neoai::Vec3 focus;

    // The door in the way.
    DoorStage doorStage = DoorStage::Approach;
    neoai::Entry entry = neoai::Entry::Open;
    double stageAt = 0;
    activities::Given doorJob;
    int doorTries = 0;
    bool pulled = false;                            // towards them, not pushed (doorpull.h)
    bool banged = false;

    // Throwing.
    ThrowStage throwStage = ThrowStage::Equip;
    SDK::ABaseItem* item = nullptr;
    int itemIndex = -1;
    neoai::Vec3 throwPoint;
    double throwAt = 0, askedAt = 0;               // the stage began; the item was last asked for
    bool launcher = false;
    bool resumeDoor = false;                        // back to the door once it is thrown

    double lastThrow = -100, lastString = -100;
    double nextThink = 0, plannedAt = -100;
    double woundedSeen = -100;
    bool closeSeen = false;                         // an enemy in view within a few metres
    neoai::ActorId buddy = 0;
    int number = 0;                                 // which follower we are
    neoai::Vec3 leaderAt;                           // where the buddy was when the move was planned
    const char* throwWhy = "";
    float mostRounds = 0;                           // the most they have been seen to carry

    // Drugged, going straight for somebody (core Charges).
    neoai::ActorId charging = 0;
    double chargeUntil = -100;
    double metAt = -100;                            // the meeting that was last drawn for
};

void Update(SDK::UWorld* world, Roster& roster, double now, bool change);
// NeoAI is moving them or they are throwing: searching and placing leave them alone.
bool Busy(const Agent& agent);
// Drugged, and running straight at somebody.
bool Charging(const Agent& agent, double now);
// A suspect NeoAI may direct: up, not giving up, running, shamming or holding a hostage.
bool Eligible(const Agent& agent);
void Release(Agent& agent, const char* why);
// A grenade `thrower` threw has gone off.
void OnDetonation(Agent& thrower, double now);
// Whether the stock AI may choose an action of this kind now.
bool ActionWanted(const Agent& agent, Move move, double now);

// What they were last told to do, for whoever picks gait and stance. False: nothing.
struct Request {
    neoai::Vec3 goal;
    neoai::Posture posture;
    Urgency urgency;
};
bool RequestOf(const Agent& agent, Request& out);

std::string Describe(const Agent& agent);       // a line for the readout, empty when stock
std::string Status(Roster& roster, const Agent& agent, double now);  // for the test stage
std::string Report();                           // for the log; empty when nothing was done
void Reset();

// Backs them away from `from`, to a room further off or as far as this one goes, whatever
// their posture says, and leaves them to think of nothing else until `until`. False when
// there is nowhere to go, or they cannot be moved.
bool GiveGround(SDK::UWorld* world, Agent& agent, const neoai::Vec3& from, double until, double now);

// ...or to `spot` (on the floor), by the doors on the way.
bool Withdraw(SDK::UWorld* world, Agent& agent, const neoai::Vec3& spot, const neoai::Vec3& from, double until,
              double now);
// The first way on the route from them to `from`, chest high: where whoever is there would come
// in. False when there is none between, or nobody knows.
bool WayIn(SDK::UWorld* world, const Agent& agent, const neoai::Vec3& from, neoai::Vec3& at);

// Test staging: carry these out whatever the decisions say.
bool ForceThrow(SDK::UWorld* world, Agent& agent, const neoai::Vec3& at, bool launcherOnly, double now,
                std::string& why);
bool ForceFire(SDK::UWorld* world, Agent& agent, const neoai::Vec3& at, int rounds, double now, std::string& why);
// ...through this door, taking a trap of their own off it first.
bool ForceThrough(SDK::UWorld* world, Agent& agent, SDK::ADoor* door, double now, std::string& why);

}  // namespace mod::tactics
