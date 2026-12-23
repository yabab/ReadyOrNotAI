// Contract between the decision core (core/) and the game integration (mod/).
// The core is engine-free: no Unreal, SDK or Windows headers. The mod fills these
// structs from the game and applies the decisions. Units are Unreal's: cm, s, degrees.
//
// Fields and functions may be ADDED. Do not rename or remove any without agreement,
// because both sides build against this file.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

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
    float baseSpreadDegrees = 1.0f;     // first shot, hip, stationary
    float adsSpreadMultiplier = 0.5f;
    float movingSpreadMultiplier = 2.0f; // at full running speed
    float recoilDegrees = 0.5f;         // added spread per recent shot
    float roundsPerMinute = 600.0f;
    int magazineCapacity = 30;
    int pelletsPerShot = 1;
    bool lethal = true;
};

struct ShooterState {
    Stance stance = Stance::Standing;
    Lean lean = Lean::None;
    float speed = 0;                    // cm/s
    float stress = 0;                   // 0..1
    float health = 1;                   // 0..1
    bool aimingDownSights = false;
    float secondsOnTarget = 0;          // time spent aiming at this target
    int recentShots = 0;
    int roundsInMagazine = 30;
    int spareMagazines = 2;
    Skill skill = Skill::Amateur;
    WeaponProfile weapon;
};

struct TargetView {
    float distance = 0;                 // cm
    float visibleFraction = 1;          // 0..1 of the body in line of sight
    float speedAcross = 0;              // cm/s perpendicular to the line of fire
};

// Probability that the next shot (or shell) hits, 0..1. The same rules for everyone.
float TrueHitChance(const ShooterState& shooter, const TargetView& target);

// What the shooter believes that probability is. Skilled shooters are nearly right.
// `seed` keeps one shooter's misjudgement of one target stable instead of jittering.
float PerceivedHitChance(float trueChance, Skill skill, float stress, std::uint64_t seed);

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
};

struct Contact {
    ActorId id = 0;
    Role role = Role::Player;
    Vec3 believedLocation;
    float uncertaintyRadius = 0;        // cm, grows while unobserved
    double lastSeen = -1;               // -1 if never
    double lastHeard = -1;
    bool hostile = false;
};

class Memory {
public:
    void Observe(const Stimulus& stimulus);
    std::optional<Contact> Recall(ActorId id, double now) const;
    std::vector<Contact> Contacts(double now) const;
    void Forget(ActorId id);

    // 0 = fully expected, 1 = total surprise. `from` is where the threat now is.
    float Surprise(ActorId id, Vec3 self, Vec3 facing, Vec3 from, double now) const;

private:
    std::vector<Contact> contacts_;
};

// ---- Stress ------------------------------------------------------------------

enum class StressEvent {
    ShoutedAt, ScreamNearby, GunshotNearby, ShotAt, Wounded,
    FlashbangNearby, StingerOrGas, DoorBreached, AllyDown, Surprised
};

// `distance` in cm from the source. Returns the new level, 0..1.
float ApplyStress(float current, StressEvent event, float distance, Skill skill);
float DecayStress(float current, float seconds, Skill skill);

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
};
float SurrenderChance(const SurrenderInput& input);

enum class FireDecision { Hold, Fire, Reload, ImproveAim };
struct FireInput {
    ShooterState shooter;
    TargetView target;
    float perceivedChance = 0;
    bool underFire = false;             // justifies suppression at worse odds
};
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
int ChoosePeek(const std::vector<PeekOption>& options, const ShooterState& shooter);

}  // namespace neoai
