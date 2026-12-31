// What a civilian does, from what that civilian has seen and heard and nothing else: they
// differ by temperament, do as the police tell them, freeze or cower before a gunman, and
// run or hide from where they sensed the danger. Engine-free and deterministic; the numbers
// are under [civilians] in the tuning, docs/design-movement-civilians.md is the design.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "neoai/core.h"

namespace neoai {

enum class Temperament { Complier, Freezer, Hider, Runner, Defiant };
constexpr int kTemperaments = 5;
const char* TemperamentName(Temperament temperament);

// One fixed for life, drawn from the weights of an ordinary or a hostile civilian.
Temperament PickTemperament(bool hostile, std::uint64_t seed);

// Whether someone of this temper would put a boot to a locked door to get away: those who
// run and those who fight, not those who do as told, freeze or hide.
bool BreaksOut(Temperament temperament);

// Of the locked doors of the room they are in, the one to get out by: the nearest that does
// not take them toward the danger. -1: none.
int ChooseExit(const Vec3& from, const Vec3& danger, const std::vector<Vec3>& doors);

enum class CivilianState {
    Stock,      // the game's own, untouched
    Addressed,  // the police have their eye on them: they look at them, and may give up or argue
    Freeze,
    Cower,
    Hide,
    Flee,
    Alert,      // stopped, looking
    Watch,      // police in sight and no danger
    Shaken,     // it is over, but no strolling yet
};
const char* CivilianStateName(CivilianState state);

// Whether a civilian has given up for good: `before`, or by now surrendered or restrained, or
// told to by NeoAI. From then on they are the player's to order about ("Move To Exit", "Move
// To", "Turn Around"), though the game stops counting them as surrendered once they are on an
// order, and NeoAI leaves them to the game: whatever of its own moves or stops them would take
// the order off them.
bool GivenUp(bool before, bool surrendered, bool arrested, bool told);

// ---- Giving up ------------------------------------------------------------------------
//
// Only to an officer they are looking at: told to from behind, or with a gun at a back that
// does not know of it, they have to turn round first. And not at once: it takes them a moment
// to take in what they see. docs/design-surrender.md, section 9.

// How long it takes them this time, drawn anew for each time they are asked.
struct GiveUpPace {
    float told = 1.5f;  // s of looking at an officer, after a yell
    float gun = 5.0f;   // ...with nothing but a gun on them
};
GiveUpPace DrawGiveUpPace(std::uint64_t seed);
// Having refused, for this long they are deaf to more of it.
float DeafSeconds(std::uint64_t seed);
// Degrees a second they come round to whoever addresses them.
float TurnSpeed(std::uint64_t seed);

// What a civilian has before them. Seconds; negative: it is not so.
struct Confronted {
    float yelled = -1;     // since the first yell they have not answered yet
    float looking = -1;    // they have been looking at an officer
    float gun = -1;        // ...at one who has a gun on them
    bool thought = false;  // they have made up their mind once already, this encounter
    GiveUpPace pace;
};
enum class Prompt { None, Yell, Gun };
// What they make up their mind about now, if anything.
Prompt Answers(const Confronted& confronted);

struct CivilianDraw {
    Temperament temperament = Temperament::Freezer;
    float stress = 0, health = 1, morale = 1;
    int officers = 1;          // they are looking at
    bool gunOnThem = false;
    bool told = true;          // yelled at; else only the gun
    bool lessLethal = false;   // hit with a beanbag, a pepperball or the like a moment ago
    float stunned = 0, blast = 0;  // 0..1, as a suspect's (neoai/resolve.h)
    int refused = 0;           // times they already have, this encounter
    bool behind = false;       // come up on from behind: they turned round, and there it was
    float distance = 500;      // to the nearest of those officers
    bool canLeave = true;      // there is somewhere to go
};
// The chance that they give up. Never certain, either way.
float GiveUpChance(const CivilianDraw& draw);
bool GivesUp(const CivilianDraw& draw, std::uint64_t seed);

// What one who does not give up does instead, until told again. Hesitate: stands there with their
// hands half up. Argue: gives the officer a piece of their mind. BackAway: hands half up, step by
// step away from them. Bolt: runs for it, wherever that takes them.
enum class Refusal { Hesitate, Argue, BackAway, Bolt };
constexpr int kRefusals = 4;
const char* RefusalName(Refusal refusal);
// How many in a hundred like them do each. The better an officer has them, the more of those who
// would argue or bolt hesitate instead, but never all.
std::array<float, kRefusals> RefusalShares(const CivilianDraw& draw);
Refusal Refuse(const CivilianDraw& draw, std::uint64_t seed);
// Seconds a refusal of this kind goes on for.
float RefusalSeconds(Refusal refusal, std::uint64_t seed);
// Whether their hands come half up while they are taking it in. Says nothing about what comes next.
bool HandsHalfUp(std::uint64_t seed);

// Ages in seconds since this civilian last sensed it, negative for never; distances to
// where they sensed it, never to where it is now.
struct CivilianInputs {
    Temperament temperament = Temperament::Freezer;
    bool untouchable = false;  // surrendered, arrested, escorted, held, down, a role in a mission
    bool bolting = false;      // told to give up, and running for it instead
    float stress = 0;
    float shoutAge = -1;       // the police shouted at them
    float policeAge = -1, policeDistance = 0;
    bool policeAiming = false;
    float gunmanAge = -1, gunmanDistance = 0;  // an armed suspect seen
    bool gunmanAiming = false;
    float gunfireAge = -1, gunfireDistance = 0;  // shots and bangs heard
    float gassed = -1;         // s they have been breathing tear gas, for one it does something to
    float gasPatience = 1;     // ...and how long they stand it (GasPatience)
};

// The rule that gets them out of tear gas. It comes before all else but a part that is not theirs
// to choose and a gunman's gun on them.
constexpr int kOutOfGas = 10;
// s of breathing it before they make for the way out, drawn anew each time they are in it.
float GasPatience(std::uint64_t seed);

struct CivilianDecision {
    CivilianState state = CivilianState::Stock;
    int rule = 0;              // of the design's list, 0: none applies
    const char* reason = "";
    bool nearRefuge = false;   // Hide: only somewhere a few steps off
    bool behind = false;       // Cower: behind something, if it is near
    bool mayRun = false;       // Addressed: the game may still move them off
};

// Whether what is wanted takes over from `current`, held `secondsInState` so far: a more
// pressing state at once, a less pressing one only after civilians.hold_seconds.
CivilianDecision DecideCivilian(const CivilianInputs& inputs, const CivilianDecision& current,
                                float secondsInState);
// Whether what they were at is dropped for what they now do: another state, or the same one for
// gas, which asks for another place to go.
bool NewCourse(const CivilianDecision& before, const CivilianDecision& now);

// How far a place of refuge may be on foot, and whether it has to be out of sight.
struct RefugeLimits {
    float minWalk = 600.0f, maxWalk = 2500.0f;
    bool mustHide = false;
    // The way there may go towards the danger (the only way out of a room often starts
    // that way), but not nearer to it than this.
    float keepOff = 500.0f;
};
RefugeLimits RefugeFor(const CivilianDecision& decision);
// Whether enough spots have been weighed: `tries` of them once one will do, three times
// that while none will.
bool RefugeSearchDone(int tried, int tries, bool found);

// A walk to a refuge that has stalled: whether to tell them to walk on rather than give the
// spot up. A door opened on the way takes the move off them, so they are told again each time
// they have got somewhere (`headway`, cm from where they were last told); from one place,
// once. `toldHere` counts the tellings from there and is kept by the caller.
bool WalkOn(int& toldHere, float headway);

// Why a spot was passed over.
enum class RefugeRefusal { None, NoWay, Taken, InSight, TooNear, TooFar, NoFarther, PastDanger, InGas };
constexpr int kRefugeRefusals = 9;
const char* RefugeRefusalName(RefugeRefusal refusal);

// A spot on the floor to make for, with the walk to it from where they are (path.front()).
// `hidden`: out of sight from where the danger was. `taken`: somebody there, or a doorway.
// Negative: not allowed; otherwise the higher the better. `why` is told which rule it broke.
float RefugeScore(const std::vector<Vec3>& path, bool hidden, bool taken, const Vec3& danger,
                  const RefugeLimits& limits, RefugeRefusal* why = nullptr);

// Tear gas as it hangs in the air: the middles of its patches, how far to the sides each reaches,
// and how far up and down.
struct GasCloud {
    std::vector<Vec3> patches;
    float reach = 100.0f, height = 220.0f;
};
bool InGas(const GasCloud& cloud, const Vec3& at, float margin = 0);
// cm of a way that lie in it.
float ThroughGas(const std::vector<Vec3>& path, const GasCloud& cloud);
// A spot to get out of the gas to. It has to lie clear of the cloud; the way there may lead through
// it, as the only door may be on the far side, but the less of it the better, and then the shorter.
float WayOutScore(const std::vector<Vec3>& path, bool taken, const GasCloud& cloud, const RefugeLimits& limits,
                  RefugeRefusal* why = nullptr);

}  // namespace neoai
