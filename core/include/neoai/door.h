// Pulling a door towards oneself (docs/design-doors.md): what a press, a hold and a double tap
// of the use key mean, when the hold is on offer, and keeping the player clear of the leaf as it
// comes.
// Engine-free: the mod reads the door and the player and carries out what comes back. cm,
// degrees and seconds; only the level plane counts.
#pragma once

#include <cstdint>
#include <vector>

#include "neoai/core.h"

namespace neoai::door {

// ---- The key -------------------------------------------------------------------------------

// What is known of the door the player looks at, and of the key.
struct Offering {
    bool enabled = false;       // the feature and the master switch
    bool pressOpens = false;    // the game's own prompt is to open or peek, not to close
    bool pulledAjar = false;    // the player's pull peek left it ajar: the press is to close it
    bool pushedAjar = false;    // ajar away from the player, the press to open it: the hold closes it
    bool oneWay = false;        // the frame lets it swing one way only
    bool bandageDue = false;    // a hold of the key already dresses a wound
};
// Whether a hold is on offer: it pulls the door, or closes a pushedAjar one.
bool Offered(const Offering& offering);

// Where one use of the key stands while the mod answers it. A press shorter than the hold is done
// when the key comes up or, where a double tap means something of its own, once no second press
// has come in time.
enum class Use {
    Waiting,    // not told apart yet
    Press,      // do what a press does
    Hold,       // down long enough: pull
    DoubleTap,  // pressed twice: check the lock
    Dropped,    // the player turned to something else with the key still down: nothing
};
struct Stroke {
    bool released = false;  // the first press has come up
    bool again = false;     // and a second has gone down
    double since = 0;       // when the first came up
};
struct StrokeTimes {
    float hold = 0.45f;  // down this long is a hold
    float gap = 0;       // the longest from the first tap up to the second down; 0: no double tap here
};
Use StrokeStep(Stroke& stroke, bool keyDown, bool stillThere, float heldSeconds, double now, const StrokeTimes& times);

// The game picks the target angle of an opening door away from the player: the same opening
// towards them. `before` and `after` are the target around the game's own call; a target it
// left alone, or a closing one, is left as it is.
float Towards(float before, float after);

// Where a leaf standing ajar at `ajar` goes when it is pulled the rest of the way: the same way
// round, as far as `full` degrees or `room` allow, and never back. A shut one stays shut.
float Onward(float ajar, float full, float room);

// ---- The leaf ------------------------------------------------------------------------------

// One leaf of a door as it stands closed.
struct Leaf {
    Vec3 hinge;
    Vec3 along;   // unit, from the hinge to the free edge
    Vec3 toward;  // unit, square to the leaf, to the player's side
    float width = 0;
};
// From the hinge, the middle of the closed panel and where the player stands.
Leaf MakeLeaf(const Vec3& hinge, const Vec3& middle, const Vec3& player);

// How far `at` is from what the leaves sweep in opening `degrees` towards the player's side.
float Clearance(const std::vector<Leaf>& leaves, const Vec3& at, float degrees);

// The shortest level step from `at` that leaves `room` cm to the sweep, never across where a
// leaf ends up. Nothing when already clear; when no step up to `most` is enough, the one
// that gets furthest from the sweep.
Vec3 StepClear(const std::vector<Leaf>& leaves, const Vec3& at, float degrees, float room, float most);

// The widest the leaves can open, up to `degrees`, and keep `room` cm from `at`.
float RoomToSwing(const std::vector<Leaf>& leaves, const Vec3& at, float degrees, float room);

// Whether `at` is on the side the leaf comes to, and near enough to be hit by it.
bool Beside(const Leaf& leaf, const Vec3& at, float room);

// ---- The AI --------------------------------------------------------------------------------

// What one of them at a shut door goes by in choosing which way it goes. Pulled, the leaf does
// not swing into the room ahead of them and they stay out of the doorway while it moves.
struct Choice {
    Skill skill = Skill::Amateur;
    bool ajar = false;     // to look first, not to go in
    bool oneWay = false;   // the frame lets it swing one way only
    bool crowded = false;  // someone of theirs stands where the leaf would come
    std::uint64_t seed = 0;
};
// Whether they pull it. The unpractised seldom think of it, and do not look who is in the way.
bool Pulls(const Choice& choice);

// ---- Somebody against the door --------------------------------------------------------------

// A door pushed at somebody on the far side springs shut, or is pushed back. What whoever was
// opening it does then.
enum class Answer { Push, Pull, Kick };
struct Blocked {
    Skill skill = Skill::Amateur;
    bool canPull = false;
    bool canKick = false;
    int tries = 0;  // answers already given that did not open it
    std::uint64_t seed = 0;
};
// Pull or kick, a draw by skill; the other of the two when the last did not do it. Pushing again
// is for who can do neither.
Answer AnswerTo(const Blocked& blocked);
// How long it takes them to set about it, s.
float AnswerSeconds(Skill skill, std::uint64_t seed);

// What a leaf kicked open does to somebody standing at `at` with this `radius`; `leaf.toward` is
// the way it flies. Hardest at its free edge, and never twice the same.
struct Blow {
    bool hit = false;
    float seconds = 0;  // they are stunned
    float shove = 0;    // cm/s, the way it flies
};
Blow Struck(const Leaf& leaf, const Vec3& at, float radius, float degrees, std::uint64_t seed);
// The leaf coming the other way.
Leaf Reversed(Leaf leaf);

// ---- A trap of their own on the door ---------------------------------------------------------

// Somebody of the side that set it wants through. Going round is the rule; taking it off costs
// time with their back to the room, so it is for a way round that is long, or that is not there.
struct Trapped {
    Skill skill = Skill::Amateur;
    float drive = 0;           // how much they want to get at the enemy (PostureDecision::drive)
    bool pressing = false;     // going at the enemy, not following or giving ground
    bool locked = false;       // the door is, besides
    std::uint64_t seed = 0;    // of them and this door: they stay of one mind about it
};
// What that door is worth to them as a way, in cm of walking: they go round if it is no further
// than this. Below 0: they do not go through it, whatever else there is.
float TrapToll(const Trapped& trapped);
// How fast they work at it, against the pace of an officer's.
float DisarmPace(Skill skill, std::uint64_t seed);

}  // namespace neoai::door
