// Contract between the decision core (core/) and the game integration (mod/).
// The core is engine-free: no Unreal, SDK or Windows headers. The mod fills these
// structs from the game and applies the decisions. Units are Unreal's: cm, s, degrees.
//
// Fields and functions may be ADDED. Do not rename or remove any without agreement,
// because both sides build against this file.
//
// Every constant behind these functions lives in neoai::Tuning (neoai/tuning.h),
// which can be hot-reloaded from ini text. Formulas are described in docs/design.md.
// Nothing here is thread-safe: call it from the game thread.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "neoai/tuning.h"

namespace neoai {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

using ActorId = std::uint64_t;

enum class Role { Suspect, Civilian, Swat, Player };
enum class Stance { Standing, Crouched };
// The lean directions the player character has.
enum class Lean { None, Left, Right, Up, Down, DownLeft, DownRight };
enum class Skill { Untrained, Amateur, Trained, Professional, Elite };

struct WeaponProfile {
    float baseSpreadDegrees = 1.0f;     // first shot, hip, stationary (cone half-angle)
    float adsSpreadMultiplier = 0.5f;
    float movingSpreadMultiplier = 2.0f; // at full running speed
    float recoilDegrees = 0.5f;         // added spread per recent shot
    float roundsPerMinute = 600.0f;
    int magazineCapacity = 30;
    int pelletsPerShot = 1;
    bool lethal = true;
    float pelletSpreadDegrees = 0;      // shotgun pattern half-angle; 0 = tuning default
    float maxRange = 0;                 // cm, 0 = unlimited (taser and the like)
    float settleSeconds = 0.4f;         // how quickly the sights settle on a new target
};

struct ShooterState {
    Stance stance = Stance::Standing;
    Lean lean = Lean::None;
    float speed = 0;                    // cm/s
    float stress = 0;                   // 0..1
    float health = 1;                   // 0..1
    bool aimingDownSights = false;
    float secondsOnTarget = 0;          // time spent aiming at this target
    int recentShots = 0;                // reset once the weapon has had ~0.5 s to recover
    int roundsInMagazine = 30;
    int spareMagazines = 2;             // spares that still hold rounds
    Skill skill = Skill::Amateur;
    WeaponProfile weapon;
    float suppression = 0;              // 0..1, from ApplySuppression
    float impairment = 0;               // 0..1, flashbang / gas / sting still in effect
};

struct TargetView {
    float distance = 0;                 // cm
    float visibleFraction = 1;          // 0..1 of the body in line of sight
    float speedAcross = 0;              // cm/s perpendicular to the line of fire
    Stance stance = Stance::Standing;   // a crouched body is smaller
};

// Probability that the next shot (or shell) hits, 0..1. The same rules for everyone.
float TrueHitChance(const ShooterState& shooter, const TargetView& target);

// What the shooter believes that probability is. Skilled shooters are nearly right.
// `seed` keeps one shooter's misjudgement of one target stable instead of jittering.
float PerceivedHitChance(float trueChance, Skill skill, float stress, std::uint64_t seed);

// The seed to hand PerceivedHitChance (and friends) for a shooter/target pair.
std::uint64_t MixSeed(std::uint64_t a, std::uint64_t b);

// Standard deviation, in degrees per axis, of where this shooter's next shot goes.
// TrueHitChance is computed from exactly this, so AI shots must be scattered by it
// for the odds to be true. (Pellet scatter is separate and not included.)
float AimErrorDegrees(const ShooterState& shooter, const TargetView& target);

struct AimOffset {
    float yawDegrees = 0;
    float pitchDegrees = 0;
};
// One normally distributed offset with that standard deviation. Deterministic per seed,
// so pass a different seed for every shot. If the game already scatters AI shots, pass
// sqrt(max(0, AimErrorDegrees^2 - gameSigma^2)) instead.
AimOffset SampleAimError(float errorDegrees, std::uint64_t seed);

// ---- Senses and memory -------------------------------------------------------

enum class Sense { Sight, Hearing, Damage };
enum class Noise { None, Footstep, Voice, Shout, Door, Gunshot, Explosion };

struct Stimulus {
    ActorId source = 0;
    Role sourceRole = Role::Player;
    Sense sense = Sense::Sight;
    Noise noise = Noise::None;
    Vec3 location;                      // where it was perceived
    double time = 0;
    float distance = 0;                 // cm from the perceiver, 0 if unknown; blurs hearing
    bool hostile = false;               // the source was seen or heard doing something hostile
};

struct Contact {
    ActorId id = 0;
    Role role = Role::Player;
    Vec3 believedLocation;
    float uncertaintyRadius = 0;        // cm, grows while unobserved
    double lastSeen = -1;               // -1 if never
    double lastHeard = -1;
    bool hostile = false;
    double lastReported = -1;           // when the newest thing an ally told us was observed
};

class Memory {
public:
    void Observe(const Stimulus& stimulus);
    std::optional<Contact> Recall(ActorId id, double now) const;
    std::vector<Contact> Contacts(double now) const;   // newest information first
    void Forget(ActorId id);

    // 0 = fully expected, 1 = total surprise. `from` is where the threat now is.
    // Judged on what was known a reaction time before `now`, so it is safe to
    // Observe the sighting first and ask afterwards.
    float Surprise(ActorId id, Vec3 self, Vec3 facing, Vec3 from, double now) const;

    // An ally passes on what they know (their Recall result). The mod decides who is
    // close enough to hear it. Ignored when our own information is newer.
    void Receive(const Contact& report, double now);

    // 0..1, how recently gunfire, explosions or shouting put this actor on edge.
    float Alertness(double now) const;

private:
    struct Observation {
        double learned = 0;             // when this actor got to know it
        double informed = 0;            // when it was true
        Vec3 location;
        float radius = 0;               // cm, at `learned`
    };
    struct Track {
        std::vector<Observation> history;   // oldest first, never empty
    };

    std::size_t Find(ActorId id) const;
    void Merge(std::size_t index, const Observation& observation);
    void Prune(double now);

    std::vector<Contact> contacts_;
    std::vector<Track> tracks_;         // parallel to contacts_
    std::vector<double> alarms_;        // times of loud noises, oldest first
};

// ---- Stress ------------------------------------------------------------------

enum class StressEvent {
    ShoutedAt, ScreamNearby, GunshotNearby, ShotAt, Wounded,
    FlashbangNearby, StingerOrGas, DoorBreached, AllyDown, Surprised
};

// `distance` in cm from the source. Returns the new level, 0..1.
float ApplyStress(float current, StressEvent event, float distance, Skill skill);
float DecayStress(float current, float seconds, Skill skill);

// ---- Morale, suppression, reaction -------------------------------------------

enum class MoraleEvent {
    AllyDown, AllySurrendered, Wounded, Flashed, OutOfAmmo, EnemyDown, AllyArrived
};

// Morale runs 1 (confident) to 0 (broken). Apply only events the actor knows about.
float ApplyMorale(float current, MoraleEvent event, Skill skill);
float RecoverMorale(float current, float seconds);

// `missDistance`: how close (cm) an incoming round passed. Returns the new level, 0..1.
float ApplySuppression(float current, float missDistance);
float DecaySuppression(float current, float seconds);

// Delay between noticing a threat and being able to act on it.
float ReactionSeconds(float surprise, float stress, Skill skill);

// ---- Ammunition --------------------------------------------------------------

// Magazine-by-magazine count, the way the player's works: a reload keeps the partial
// magazine and swaps in the fullest spare. Use it when the game does not count for the AI.
class Ammo {
public:
    Ammo() = default;
    // `loaded` rounds start in the weapon (-1 = a full magazine).
    Ammo(int capacity, int spareMagazines, int loaded = -1);

    bool Fire();                        // false when the magazine is empty
    bool Reload();                      // false when no spare holds more than is loaded
    bool CanReload() const;             // whether Reload would do anything

    int Capacity() const { return capacity_; }
    int Loaded() const { return loaded_; }
    int SpareMagazines() const;         // spares that still hold rounds
    int Total() const;
    bool Empty() const { return Total() == 0; }

private:
    int capacity_ = 0;
    int loaded_ = 0;
    std::vector<int> spares_;
};

// ---- Decisions ---------------------------------------------------------------

struct SurrenderInput {
    Role role = Role::Suspect;
    Skill skill = Skill::Amateur;
    float surprise = 0;                 // from Memory::Surprise
    float stress = 0;
    float health = 1;
    int visibleThreats = 0;
    int nearbyAllies = 0;
    bool aimedAt = false;
    bool threatBehind = false;
    bool outOfAmmo = false;
    float morale = 1;                   // from ApplyMorale
};
float SurrenderChance(const SurrenderInput& input);

// SurrenderChance against this actor's own fixed nerve (from `seed`). Safe to call
// every tick: the answer only changes when the situation does.
bool WouldSurrender(const SurrenderInput& input, std::uint64_t seed);

enum class FireDecision { Hold, Fire, Reload, ImproveAim };
struct FireInput {
    ShooterState shooter;
    TargetView target;
    float perceivedChance = 0;
    bool underFire = false;             // justifies suppression at worse odds
    bool friendlyInLine = false;        // an ally or civilian is in the line of fire
};
// ImproveAim means: stop, shoulder the weapon, keep tracking and let recoil settle.
FireDecision DecideFire(const FireInput& input);

// A place to stand plus a lean that the mod has already measured with traces.
struct PeekOption {
    Vec3 position;
    Stance stance = Stance::Standing;
    Lean lean = Lean::None;
    float targetVisible = 0;            // fraction of the target we would see
    float selfExposed = 1;              // fraction of us the target would see
    float travelDistance = 0;           // cm to get there
};
// Index into `options`, or -1 when none beats staying put.
// Include the current pose as an option (travelDistance 0, the shooter's stance and
// lean); without it a move is only chosen when it is worth something on its own.
int ChoosePeek(const std::vector<PeekOption>& options, const ShooterState& shooter);
// Same, with the current pose given separately.
int ChoosePeek(const std::vector<PeekOption>& options, const ShooterState& shooter,
               const PeekOption& current);

}  // namespace neoai
