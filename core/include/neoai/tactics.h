// Suspect tactics: fire through cover, whether to push, hold or give ground, how to take a
// door, when to throw, and whom to stay with. Engine-free and deterministic: the mod hands
// in what one suspect has sensed and measured, and carries out what comes back.
// docs/design-tactics.md is the design; every decision here names its reason for the log.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "neoai/core.h"
#include "neoai/hearing.h"

namespace neoai {

// ---- What a bullet gets through -----------------------------------------------
// The game's own rules (docs/stock-ai/tactics.md). Densities and armour levels come from
// the game's penetration table, thicknesses from traces.

struct Solid {
    float thicknessCm = 0;
    float densityIn = 1, densityOut = 1;    // of the face gone in by and the one come out of
    int armourLevel = 0;
    bool penetrable = true;
};

struct CoverPath {
    float depth = 0;            // what the game adds up: density x thickness, per solid
    bool stopped = false;       // something on the way lets nothing through, or out-armours
    int solids = 0;
};
CoverPath MeasureCover(const Solid* solids, int count, int ammoLevel);

// The share of a round's damage left behind the cover, 0..1: 1 with nothing in the way,
// 0 once stopped or under a tenth (the game drops those). `ammoPenetrationDistance` is the
// ammunition's own number.
float CoverFactor(float ammoPenetrationDistance, const CoverPath& path);

// What a round does behind cover that leaves `factor`. The stock game holds a suspect's
// round through anything to `capDamage` before the factor; `suspectCap` applies that.
float CoverDamage(float damage, float factor, bool suspectCap);

// ---- Firing through cover -----------------------------------------------------

enum class CoverFire {
    None,
    Aimed,      // a short string at where they are believed to be, worth a hit
    Suppress,   // to keep a head down when a hit is unlikely
    Spray,      // fright: a long string through whatever it is
};
const char* CoverFireName(CoverFire kind);

struct CoverFireInput {
    ShooterState shooter;           // as at the first round
    std::uint64_t seed = 0;         // of this shooter and target
    double now = 0;
    // The contact, from the shooter's own memory (WhereToFire).
    double lastSeen = -1;
    double lastHeard = -1;          // the newest sound placed well enough to shoot at (Contact::lastPlaced)
    float uncertaintyRadius = 0;    // cm
    bool byEar = false;             // where they are thought to be is where a sound came from
    bool placed = true;             // ...placed well enough to shoot at
    bool otherFloor = false;        // ...which is on another storey than the shooter
    // What is between the shooter and the aim point (neoai::WallCount): shut doors count as walls.
    int wallsBetween = 0, floorsBetween = 0;
    bool visibleNow = false;        // ordinary fire's business
    // The line from the muzzle to the aim point, and what is on it.
    Vec3 muzzle, aim;
    CoverPath path;
    float ammoPenetrationDistance = 0;
    int ammoLevel = 0;
    float damage = 0;               // of one round, unobstructed
    bool suspectCap = false;        // the stock cap through cover is in force
    // Friends and civilians the shooter has seen lately, where they were.
    std::vector<Vec3> friends;
    double lastString = -100;       // when this shooter last fired through cover
    // An officer: only what they saw themselves, only rounds worth a hit, and more room for others.
    bool officer = false;
};

struct CoverFireDecision {
    CoverFire kind = CoverFire::None;
    int rounds = 0;
    float factor = 0;           // damage left behind the cover, as far as the shooter can tell
    float chance = 0;           // of one round hitting, the position's uncertainty included
    float value = 0;            // chance x damage through / damage unobstructed
    const char* reason = "";
};
CoverFireDecision DecideCoverFire(const CoverFireInput& input);

// Which place of a contact's is worth a shot. The newest, unless that comes from a sound too far
// off or shut away to shoot at: then it is still where they were last in view, if ever.
struct CoverSpot {
    Vec3 at;
    float uncertaintyRadius = 0;
    double lastHeard = -1;          // CoverFireInput::lastHeard: the sound that says so
    bool byEar = false, placed = true, otherFloor = false;
};
// `otherFloor`: the believed place is on another storey than the shooter; `seenOtherFloor`: the
// place where they were last in view is.
CoverSpot WhereToFire(const Contact& contact, bool otherFloor, bool seenOtherFloor, double now);

// How high to aim, z: at the chest of somebody standing there. In view a moment ago, they had their
// middle at `at`. A noise is made at a foot, a gun or a door's handle and says nothing of that: then it
// goes by the floor there, or if there is none to be found by the shooter's own.
constexpr float kChestAboveFloor = 115.0f;
constexpr float kChestAboveMiddle = 20.0f;
float CoverAimHeight(bool byEar, float at, std::optional<float> floor, float shooterFloor);

// Whether this shooter still has a contact fresh enough to shoot at through cover: the
// cheap part of the decision, to ask before tracing anything.
bool CoverFireDue(const CoverFireInput& input);

// Whether a round may be sent at a place with that much in between: never through a floor or a
// ceiling, and at a sound, or in a panic, through no more than one wall or shut door. The others, at
// somebody they have just seen, go by what their rounds get through.
bool MayFireThroughWalls(bool bySound, Skill skill, int walls, int floors);

// Whether a door heard being kicked or rammed in `age` seconds ago may be fired at: just now, and
// with no wall in between, so that it is a door of the room they are in or one they have before them.
bool MayFireAtDoor(const Heard& kick, double age);

// Whether one on their way somewhere stops to fire through cover: drawn once for each time they
// lose someone (`seed`), more often the more practised, half as often when giving ground.
bool BreaksOffToFire(Skill skill, bool givingGround, std::uint64_t seed);

// The point one string is aimed at: the believed position, off by a seeded amount inside
// the uncertainty (level, never up or down).
Vec3 CoverAimPoint(const Vec3& believed, float uncertaintyRadius, std::uint64_t seed);

// The angle the uncertainty adds to the aim at this distance, degrees.
float UncertaintyDegrees(float uncertaintyRadius, float distance);

// How near `point` comes to the line from `from` through `to` and `past` cm beyond it.
float DistanceToLine(const Vec3& from, const Vec3& to, float past, const Vec3& point);

// Whether an officer's round from `from` through `to` would pass too near `point`. Nobody behind the
// muzzle is in danger, so a teammate abreast of them does not count; ahead of it the room asked for
// grows to `margin` over the first two metres.
bool TooNearForOfficer(const Vec3& from, const Vec3& to, float past, const Vec3& point, float margin);

// ---- Push, hold or give ground ------------------------------------------------

enum class Posture {
    Stock,      // the game's own behaviour
    Hold,       // stay and cover the way they would come
    Advance,    // go at them
    Flank,      // go at them by another way in
    FallBack,   // give ground to a room farther off
    Follow,     // stay with the buddy
};
const char* PostureName(Posture posture);

struct PostureInput {
    Skill skill = Skill::Amateur;
    std::uint64_t seed = 0;         // per suspect: its temperament
    float morale = 0.5f, stress = 0, suppression = 0, health = 1;
    int friendsSeen = 0;            // armed friends seen lately
    int threats = 0;                // hostile contacts heard of lately
    float ammoFraction = 1;         // of all they could carry in this gun
    bool firearm = true;
    double contactAge = -1;         // of the newest hostile contact; negative: none
    float enemyDistance = 0;        // cm to where that one is believed to be
    bool buddy = false;             // there is someone to follow
    bool flankRoute = false;        // another way into the enemy's room, not much longer
    bool enemyWatchingWay = false;  // last seen facing the direct way in
    bool fartherRoom = false;       // somewhere to give ground to
    // Since the last decision; any of them drops a commitment at once.
    bool interrupted = false;       // enemy newly seen close, hit, flashed, or cannot get there
    bool shotThroughCover = false;  // hit with no enemy in view
};

struct PostureState {
    Posture posture = Posture::Stock;
    double until = -100;            // held to at least until then
};

struct PostureDecision {
    Posture posture = Posture::Stock;
    float drive = 0;                // how much they want to close with the enemy
    bool changed = false;
    const char* reason = "";
};
float Drive(const PostureInput& input);
PostureDecision DecidePosture(const PostureInput& input, PostureState& state, double now);

// ---- Taking a door ------------------------------------------------------------

enum class Entry {
    Open,               // walk through, as the game does
    Peek,               // crack it first, then open
    Kick,
    FlashThenEnter,     // throw something through, and follow the bang in
    Hold,               // stay this side of it
    Shoot,              // shoot the lock out with a shotgun
};
const char* EntryName(Entry entry);

struct EntryInput {
    Skill skill = Skill::Amateur;
    float drive = 0;
    bool locked = false;
    bool canThrow = false;          // carries one, and the throw rules pass for behind the door
    bool kicker = true;             // their kind kicks doors
    bool shooter = false;           // ...or shoots the lock out, and holds a shotgun now
    double contactAge = -1;         // of the contact behind it
};
Entry DecideEntry(const EntryInput& input);

// ---- Throwing -----------------------------------------------------------------

struct ThrowInput {
    Skill skill = Skill::Amateur;
    std::uint64_t seed = 0;         // per evaluation
    double now = 0;
    double lastThrow = -100;
    double contactAge = -1;
    float uncertaintyRadius = 0;    // cm
    float distance = 0;             // cm to the point thrown at
    bool launcher = false;          // a launcher, not a hand grenade
    bool arcClear = true;
    bool enemyVisible = false;
    bool clustered = false;         // two contacts close together there
    float ammoFraction = 1;
    bool friendNear = false;        // a friend or civilian seen near that point
    bool throughDoor = false;       // into the next room, ahead of going in
};

struct ThrowDecision {
    bool use = false;
    const char* reason = "";
};
ThrowDecision DecideThrow(const ThrowInput& input);

// Where it is meant to land: the believed place on the floor, off by up to half the
// uncertainty.
Vec3 ThrowPoint(const Vec3& believedFloor, float uncertaintyRadius, std::uint64_t seed);

// ---- Staying together ---------------------------------------------------------

struct BuddyCandidate {
    ActorId id = 0;
    double lastSeen = -100;
    float distance = 0;             // cm, to where they were last seen
    bool armed = false, active = false;
    int followers = 0;              // others already staying with them, as far as we saw
};

// Whom to stay with: 0 for nobody. Only the practised do it, and only ever with someone
// of a lower id, so no two follow each other.
ActorId PickBuddy(Skill skill, ActorId self, const std::vector<BuddyCandidate>& friends, double now);

// Where follower `number` (0, 1) stands: behind the leader as they were last seen, to one
// side each. `heading` is the way the leader was going or facing.
Vec3 FollowPoint(const Vec3& leader, const Vec3& heading, int number);

// Trained and better: flank, move with others, read the cover's material, mind friends.
bool Practised(Skill skill);

// ---- Rooms --------------------------------------------------------------------
// A way between two rooms: a door, or an opening.

struct Portal {
    int a = -1, b = -1;             // room numbers
    Vec3 middle;
};

// The ways to walk through, in order, to get from `from` in room `fromRoom` to `to` in
// room `toRoom`, by the shortest walk; `avoid` (an index) is not used. Empty when they are
// one room, or there is no way: `found` says which.
struct Route {
    bool found = false;
    float length = 0;               // cm, tolls counted in
    std::vector<int> portals;       // indices into the list given
};
// `tolls`, when given, has for each portal what going through it costs on top, in cm of walking;
// below 0 it is not gone through at all.
Route FindRoute(const std::vector<Portal>& portals, int fromRoom, const Vec3& from, int toRoom,
                const Vec3& to, int avoid = -1, const std::vector<float>& tolls = {});

// A room to give ground to: more ways between it and `enemy` than from where we are,
// reached without going through theirs; the most such, then the fewest ways in, then the
// shortest walk. -1: there is none. A portal with a toll below 0 is no way for us, but may be
// one for the enemy.
int FartherRoom(const std::vector<Portal>& portals, int self, const Vec3& from, int enemy,
                const std::vector<float>& tolls = {});

}  // namespace neoai
