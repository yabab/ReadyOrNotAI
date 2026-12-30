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

#include <array>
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

// An angular offset or a rotator's two useful parts: right and up are positive.
struct AimOffset {
    float yawDegrees = 0;
    float pitchDegrees = 0;
};

// A rotation as the game keeps one: a unit quaternion, forward +x, right +y, up +z.
struct Quat {
    double x = 0, y = 0, z = 0, w = 1;
};
Quat operator*(const Quat& a, const Quat& b);  // b first, then a
Quat Conjugate(const Quat& q);                 // of a unit quaternion: the way back
// The turn that carries what `rotation` points along `by` off it: put it before `rotation`.
Quat Deflection(const Quat& rotation, AimOffset by);

// ---- Fire modes --------------------------------------------------------------

enum class FireMode { Single, Burst, Auto };
// Bits of WeaponProfile::fireModes.
constexpr unsigned kSingleFire = 1u, kBurstFire = 2u, kAutoFire = 4u;

// How a weapon behaves, worked out from the game's numbers by BuildWeaponProfile. The
// defaults add nothing, so a hand-made profile behaves as before.
constexpr int kRecoilSteps = 32;
struct WeaponHandling {
    // In the hands.
    float weightKg = 0;                 // with attachments, 0 = unknown
    float reachCm = 0;                  // grip to muzzle, 0 = unknown
    float swingSeconds = 0;             // to bring the weapon 90 degrees onto a target
    float lagSeconds = 0;               // the muzzle trails the view while turning or tracking
    float holdFactor = 1;               // x hand wobble: heft and sight radius
    float swayDegrees = 0;              // error from the weapon moving, at a full run
    float strafeDegrees = 0;            // how far inertia swings the gun off at a full strafe
    float speedScale = 1;               // x accuracy.full_speed for this weapon
    float freeAimDegrees = 0;           // how far the muzzle floats from the view, hip
    float freeAimAdsDegrees = 0;        // ...down the sights
    float freeAimRate = 0;              // 1/s it comes back, 0 = accuracy.free_aim_rate
    float adsZoom = 1;                  // magnification of the sights
    float blockedCm = 0;                // closer to a wall than this it cannot be fired

    // The bullet's spread as the game draws it: evenly, +- these, per axis and per pellet.
    bool gameSpread = false;            // the four below were read (zeros are real); else
                                        // the profile's baseSpreadDegrees is used
    float spreadYawDegrees = 0, spreadPitchDegrees = 0;  // weapon pattern
    float ammoYawDegrees = 0, ammoPitchDegrees = 0;      // ammunition pattern
    float velocitySpread = 0;           // ...plus this per cm/s of the shooter's speed
    float firstShotSpreadScale = 1;     // x all spread while the first-shot flag is set
    bool firstShotStays = false;        // ...which, for the player, it then always is
    float bloomRecoverRate = 0;         // 1/s the spread added by firing goes away

    // Recoil, as degrees of muzzle movement.
    std::array<AimOffset, kRecoilSteps> recoil{};  // kick of each successive round
    int recoilSteps = 0;                // 0: every round kicks climbDegrees up
    float climbDegrees = 0;             // average rise per round, nobody holding it down
    float sideDegrees = 0;              // sideways scatter per round when there is no pattern
    float climbGrowth = 0, yawGrowth = 0;  // kick x (1 + this * rounds already fired)
    float firstShotClimbScale = 1;
    float adsClimbScale = 1;
    float stillKickScale = 1;           // kick x clamp(speed share, this, 1)
    float kickRate = 0;                 // 1/s at which the kick arrives, 0 = at once
    float returnShare = 0;              // of the climb, given back after the string ends
    float returnRate = 0;               // 1/s at which it is given back
};

struct WeaponProfile {
    float baseSpreadDegrees = 1.0f;     // first shot, hip, stationary (cone half-angle)
    float adsSpreadMultiplier = 0.5f;
    float movingDegrees = 4.2f;         // aim error that moving adds, at a full run from the hip
    float recoilDegrees = 0.5f;         // added spread per recent shot
    float roundsPerMinute = 600.0f;
    int magazineCapacity = 30;
    int pelletsPerShot = 1;
    bool lethal = true;
    float pelletSpreadDegrees = 0;      // shotgun pattern half-angle; 0 = tuning default
    float maxRange = 0;                 // cm, 0 = unlimited (taser and the like)
    float settleSeconds = 0.4f;         // how quickly the sights settle on a new target
    unsigned fireModes = kSingleFire;   // what the selector offers
    int burstCount = 3;                 // rounds per pull in burst
    WeaponHandling handling;
};

// The weapon as the game stores it: numbers straight off the item, weapon, ammunition and
// attachments, unconverted (the [handling] tuning holds the conversions and
// docs/design.md says which are confirmed). Zero means "not read": the class default in
// the fallback profile then stands. Once `spreadRead` is set, zeros among the spread
// fields and multipliers are real values, as is an all-zero recoil pattern.
struct WeaponData {
    // ABaseItem
    float itemWeight = 0;                       // ItemWeight
    float movementSpeedMultiplier = 0;          // MovementSpeedMultiplier (no native reader found)
    bool useLowReady = false;                   // bUseLowReady
    float inertiaDragAimRotation = 0;           // InertiaDragAimRotation: turning lag
    float inertiaDragStrafeRotation = 0;        // InertiaDragStrafeRotation: strafing swing
    Vec3 movementSpeedScale;                    // MovementSpeedScale
    Vec3 movementRotationScale;                 // MovementSpeedRotationScalePitchYawRoll (x=pitch, y=yaw, z=roll)
    float freeAimLimit = 0;                     // FreeAimLimit
    float freeAimLimitAds = 0;                  // FreeAimLimitADS
    float freeAimInterpSpeed = 0;               // FreeAimInterpSpeed x HipModifier
    // The weapon's size: GetLowReadyRange() less LowReadyRangeOffset and the largest
    // attachment LowReadyOffset, which leaves the distance from the mesh origin to the muzzle.
    float reachCm = 0;
    float lowReadyCm = 0;                       // GetLowReadyRange() as it is: the wall distance that blocks

    // ABaseWeapon
    AimOffset spreadPattern;                    // SpreadPattern (Yaw, Pitch)
    float firstShotSpread = -1;                 // FirstShotSpread, a factor; negative = not read
    float firstShotResetTime = 0;               // FirstShotResetTime
    float velocitySpreadMultiplier = 0;         // VelocitySpreadMultiplier
    bool spreadRead = false;                    // the spread fields were read: zeros are real
    float adsSpreadMultiplier = 0;              // ADSSpreadMultiplier
    float spreadReturnRate = 0;                 // SpreadReturnRate
    std::vector<AimOffset> recoilPattern;       // RecoilPattern (Yaw, Pitch per entry), in order
    bool recoilYawZeroed = false;               // assault rifles: the game drops the yaw
    float firstShotRecoil = 0;                  // FirstShotRecoil
    float adsRecoilMultiplier = 0;              // ADSRecoilMultiplier
    float recoilMultiplierPitch = 0;            // RecoilMultiplierPitch, growth per round
    float recoilMultiplierYaw = 0;              // RecoilMultiplierYaw
    float recoilReturnPercentage = 0;           // RecoilReturnPercentage
    float recoilReturnInterpSpeed = 0;          // RecoilReturnInterpSpeed
    float secondsPerShot = 0;                   // FireRate
    float refireDelay = 0;                      // RefireDelay
    float adsZoom = 0;                          // magnification of the fitted sights, 1 = none
    int magazineCapacity = 0;

    // Ammunition (FAmmoTypeData) and fire selector
    int projectiles = 0;                        // SpawnProjectileCount / ProjectileCount
    AimOffset ammoSpread;                       // ammunition SpreadPattern (X=yaw, Y=pitch)
    bool ignoreAmmoSpread = false;              // bIgnoreAmmoTypeSpread
    unsigned fireModes = 0;                     // kSingleFire | ... from AvailableFireModes
    int burstCount = 0;                         // BurstBulletCount

    // Attachments, already combined by the mod: multiply the multipliers, add the weights.
    float attachmentWeight = 0;                 // AttachmentWeight
    float verticalRecoilMultiplier = 1;         // VerticalRecoilMultiplier
    float horizontalRecoilMultiplier = 1;       // HorizontalRecoilMultiplier
    float spreadMultiplier = 1;                 // SpreadMultiplier
    float deadzoneMultiplier = 1;               // DeadzoneMultiplier
    float adsSpeedMultiplier = 1;               // ADS_Speed_Multiplier
};

// Turns the game's numbers into a profile. `fallback` supplies whatever was not read
// (the class defaults); its lethal and maxRange are kept. Cheap: call it whenever the
// gun is read, so that a tuning reload takes effect.
WeaponProfile BuildWeaponProfile(const WeaponData& data, const WeaponProfile& fallback);

// What an attack is aimed at: the best shot there is, or, by choice or bad habit, the head or
// a limb instead (when one shows).
enum class AimChoice { Best, Head, Limb };

struct ShooterState {
    Stance stance = Stance::Standing;
    Lean lean = Lean::None;
    float leanShare = 1;                // 0..1: how far into it, of as far as that lean goes
    float speed = 0;                    // cm/s
    float stress = 0;                   // 0..1
    float health = 1;                   // 0..1
    bool aimingDownSights = false;
    float sightsUp = 1;                 // 0..1: how far up they are while being raised
    float secondsOnTarget = 0;          // time spent aiming at this target
    int recentShots = 0;                // reset once the weapon has had ~0.5 s to recover
    int roundsInMagazine = 30;
    int spareMagazines = 2;             // spares that still hold rounds
    Skill skill = Skill::Amateur;
    WeaponProfile weapon;
    float suppression = 0;              // 0..1, from ApplySuppression
    float impairment = 0;               // 0..1, flashbang / gas / sting still in effect
    float turnRate = 0;                 // deg/s the aim is swinging right now
    float acquireDegrees = 0;           // how far off the weapon was when this target was taken
    float clearanceCm = 0;              // free space ahead along the aim, 0 = not measured (open)
    float secondsSinceShot = -1;        // since the last round left, negative = unknown
    // Aim error that comes from not knowing exactly where the target is (firing through
    // cover at a remembered place). For the odds only: leave it out when sampling shots
    // aimed at a point that is already scattered.
    float extraErrorDegrees = 0;
    // The game gives an AI's bullets FirstShotSpread x spread on every round and never
    // ADSSpreadMultiplier; the model then only adds what a player would suffer on top.
    // Set this only if the mod has removed the game's own spread from this shooter's
    // weapon and samples all of it: the player's rules then apply in full.
    bool replacesGameSpread = false;
    // Peeks only to see, not to shoot (a civilian): ChoosePeek then asks for a glimpse at
    // the least exposure, loaded or not.
    bool lookOnly = false;

    // This one's own share of what their skill level gives (neoai/character.h); 0: the middle
    // of it.
    float aimError = 0;                 // x the error of the hands and of moving
    float trail = 0;                    // x how far the sights trail a target moving across
    float swing = 0;                    // x the time to turn the weapon and to settle after

    // Aim built up on this target (neoai/engage.h), 0..1. What the part aimed at adds to the
    // error is gone once it is full.
    float aimBuilt = 1;
    int builtOn = -1;                   // the BodyPart it was built on, -1: whatever is aimed at
    float builtKept = 1;                // share of it that goes along to another part
    AimChoice choice = AimChoice::Best;
    int holdPart = -1;                  // the BodyPart this attack is already on: it stays there while that shows
    // Drugged: decides to fire as an untrained and wholly stressed one does. Aims as they are.
    bool reckless = false;
};
// Whose judgement and nerves decide to fire: their own, unless they are reckless.
Skill FiringSkill(const ShooterState& shooter);
float FiringStress(const ShooterState& shooter);

// ---- What can be seen of a body ----------------------------------------------

enum class BodyPart { Head, Torso, Pelvis, LeftArm, RightArm, LeftLeg, RightLeg };
constexpr int kBodyParts = 7;

struct PartView {
    float visible = 0;                  // 0..1 of this part in line of sight
    bool placed = false;                // `right` and `up` were measured
    // The middle of what can be seen of it, cm right and up of the point TargetView::distance
    // is measured to (the chest), as the shooter sees it. Unmeasured: standard anatomy.
    float right = 0;
    float up = 0;
};

struct BodyView {
    bool measured = false;              // false: a plain silhouette, visibleFraction of it
    std::array<PartView, kBodyParts> parts{};
    PartView& operator[](BodyPart part) { return parts[static_cast<std::size_t>(part)]; }
    const PartView& operator[](BodyPart part) const { return parts[static_cast<std::size_t>(part)]; }
};

struct TargetView {
    float distance = 0;                 // cm
    float visibleFraction = 1;          // 0..1 of the body in line of sight
    float speedAcross = 0;              // cm/s perpendicular to the line of fire
    Stance stance = Stance::Standing;   // a crouched body is smaller
    BodyView body;                      // part by part; used when body.measured
    float facingDegrees = 0;            // how the target is turned: 0 faces us, 90 side on
};

// Probability that the next shot (or shell) hits, 0..1. The same rules for everyone.
// The shot is assumed to be pointed where SolveAim says.
float TrueHitChance(const ShooterState& shooter, const TargetView& target);


struct AimSolution {
    float hitChance = 0;                // of one shot at this point; TrueHitChance
    float yawDegrees = 0;               // aim point, from the line to the chest: right positive
    float pitchDegrees = 0;             // ...up positive
    float right = 0, up = 0;            // the same point, cm at the target
    int part = -1;                      // BodyPart at that point, -1 for the plain silhouette
};
// Where to point to have the best chance of hitting something that can be seen.
AimSolution SolveAim(const ShooterState& shooter, const TargetView& target);

// The part of the model's silhouette of this target that a line of sight `at` passes
// through (angles from the line to the chest, as in AimSolution): a BodyPart, kBodyParts
// for a plain unmeasured silhouette, -1 for a miss. For checking the odds against shots.
int SilhouetteHit(const TargetView& target, AimOffset at);

// Share of the whole body in sight, 0..1 (parts weighted by their size).
float VisibleShare(const TargetView& target);
// Seconds for this shooter's weapon to swing `degrees` onto a target.
float SwingSeconds(const ShooterState& shooter, float degrees);
// Too close to a wall to bring this weapon to bear.
bool WeaponBlocked(const ShooterState& shooter);

// What the shooter believes that probability is: somewhere around it, high or low alike,
// closer the more experienced. `seed` is the shooter's own (BeliefSeed), so it does not
// jitter.
float PerceivedHitChance(float trueChance, Skill skill, float stress, std::uint64_t seed);

// The seed to hand PerceivedHitChance (and friends) for a shooter/target pair.
std::uint64_t MixSeed(std::uint64_t a, std::uint64_t b);
// The seed of one shooter's judgement: their own, and the same whoever they look at.
std::uint64_t BeliefSeed(std::uint64_t shooter);

// Standard deviation, in degrees per axis, of where this shooter's next shot goes.
// TrueHitChance is computed from this spread, so AI shots must be scattered by it
// for the odds to be true. (Pellet scatter is separate and not included.) Recoil that
// is still uncorrected is an offset on top: SampleStringShot includes it. It is that of the
// part SolveAim picks.
float AimErrorDegrees(const ShooterState& shooter, const TargetView& target);
// For somebody who lays their own sights (the player), whose crosshair the game honours: what
// stress, injury, rounds passing close and posture add to their error, as a standard deviation
// per axis in degrees. It is what turns a steady pair of hands, whoever's, into what the model
// gives them in the same state. Nothing when they are calm, unhurt and upright; crouching
// takes some of the rest off.
float PlayerPenaltyDegrees(const ShooterState& shooter);
// The spread the game itself adds to an AI's bullet (FirstShotSpread x (weapon +
// ammunition + movement spread), every round), as a standard deviation per axis. 0 for
// pellet weapons, whose spread is all per pellet.
float GameSpreadDegrees(const ShooterState& shooter);

// One normally distributed offset with that standard deviation. Deterministic per seed,
// so pass a different seed for every shot. If the game already scatters AI shots, pass
// sqrt(max(0, AimErrorDegrees^2 - gameSigma^2)) instead.
AimOffset SampleAimError(float errorDegrees, std::uint64_t seed);

// ---- Strings of fire ---------------------------------------------------------
// `shooter` is the state at the first round; its recentShots counts rounds before it.
// The rounds share the aiming error, so they are far from independent, and the muzzle
// climbs unless the shooter holds it down.

struct StringOdds {
    int rounds = 0;
    float hitChance = 0;                // at least one round lands
    float expectedHits = 0;             // rounds that land, on average
    float seconds = 0;                  // trigger time
};
StringOdds FireStringOdds(const ShooterState& shooter, const TargetView& target, int rounds);
// Chance that round `round` (0-based) of a string lands, whatever the others do. Round 0
// is TrueHitChance.
float RoundHitChance(const ShooterState& shooter, const TargetView& target, int round);

// Where round `round` (0-based) of a string goes, as an offset from SolveAim's point:
// every source of error, recoil climb included, the game's own spread too.
// `stringSeed` stays the same for the whole string. This is the model's truth; to move an
// AI's shot use SampleAddedError.
AimOffset SampleStringShot(const ShooterState& shooter, const TargetView& target, int round,
                           std::uint64_t stringSeed);
// The mod's helper: the offset still to add to an AI's shot, on top of the spread the game
// will put on the bullet itself. Call it for every round, single shots too (round 0): the
// game gives an AI no recoil, and this is where it comes from. A shot the game already
// scatters as much as intended gets nothing extra. With replacesGameSpread, all of it
// (except pellet scatter, which stays the game's).
AimOffset SampleAddedError(const ShooterState& shooter, const TargetView& target, int round,
                           std::uint64_t stringSeed);

// Someone who must not be hit, seen from the shooter: the angle from the line to the
// target's chest to theirs (right and up positive) and how far away they are.
struct Bystander {
    float yawDegrees = 0;
    float pitchDegrees = 0;
    float distance = 0;                 // cm
};
// Chance that a string aimed at `target` puts a round into the bystander.
float BystanderRisk(const ShooterState& shooter, const TargetView& target,
                    const Bystander& bystander, int rounds);

// ---- Melee -------------------------------------------------------------------
// The game has no roll for a swing: at the animation's notify it sweeps a small ball
// forward from the attacker, and what that meets is struck. The odds are those of the
// target being where the sweep will pass. The same rules for anyone swinging.

// What the attacker holds decides which of the game's swings it plays.
enum class SwingKind { Bare, Rifle, Pistol, Knife };

struct MeleeAttacker {
    SwingKind kind = SwingKind::Bare;
    // cm/s ahead and to the right of where it faces. A swing with a lunge replaces it.
    float speedAhead = 0, speedRight = 0;
    // Its eyes stay on the target through a swing; its body comes round after them, this
    // much of the way left each second (the character's own rate; a lunge does not count as
    // being on the move).
    float turnRate = 5;
    // Condition: none of these move the sweep; they widen the attacker's misjudgement.
    Skill skill = Skill::Amateur;
    float stress = 0;                   // 0..1
    float health = 1;                   // 0..1
    float impairment = 0;               // 0..1, flashbang / gas / sting still in effect
};

struct MeleeTarget {
    // To the middle of the target's body (its hips), which is not always where the game
    // says the character is: the player's body stands a little behind that.
    float distance = 0;                 // cm from the attacker, on the level
    float bearing = 0;                  // degrees off the attacker's facing, right positive
    float speedAway = 0;                // cm/s along the line from the attacker to it
    float speedAcross = 0;              // cm/s across that line, right positive
    // cm that middle lies beyond, and to the right of, the point the game gives as the
    // character's place (seen from the attacker): bodies collide around that point, and it is
    // what the attacker's eyes follow.
    float beyond = 0, beside = 0;
    bool blocked = false;               // something else is in the swing's way
};

// Where the model expects the target to be when animation `variant` (0 or 1) sweeps: cm
// ahead and to the right of the attacker as it then faces, `seconds` after the start.
struct SwingPoint {
    float seconds = 0;
    float ahead = 0, side = 0;
};
SwingPoint PredictSwing(const MeleeAttacker& attacker, const MeleeTarget& target, int variant);

// Probability that a swing started now strikes the target, 0..1, should the game play
// animation `variant`.
float MeleeVariantChance(const MeleeAttacker& attacker, const MeleeTarget& target, int variant);
// The same before the game has picked: it takes either of the two. Nobody can know which,
// so the attacker goes by the mean.
float TrueMeleeHitChance(const MeleeAttacker& attacker, const MeleeTarget& target);
// What the attacker believes that is (PerceivedHitChance, with its condition).
float PerceivedMeleeHitChance(float trueChance, const MeleeAttacker& attacker, std::uint64_t seed);
// Below this the attacker does not swing.
float MinMeleeChance(const MeleeAttacker& attacker);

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

// Where a listener places what it heard: somewhere within a share (memory.hearing_scatter)
// of the radius that noise at that distance is uncertain by, at the same spot for the same
// seed. Anything but hearing is where it was perceived. Feed Observe with this.
Vec3 HeardLocation(const Stimulus& stimulus, std::uint64_t seed);

// A noise may be handed to a listener long after it was made, along with the place where its
// maker stands by then, which nobody heard. True if `reported` tells that: it lies nearer to
// where the maker is now (`maker`) than to where the noise was made (`made`). Such a place is
// to be put back to `made`.
bool TellsWhereTheyAreNow(Vec3 reported, Vec3 made, Vec3 maker);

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
    // While an alarm is running (see Alarm), whoever has not mustered yet is judged as if
    // they knew nothing, and whoever has is not surprised by anyone they are facing.
    float Surprise(ActorId id, Vec3 self, Vec3 facing, Vec3 from, double now) const;

    // A sign of the other side: they are alarmed, and have surprise.muster_seconds from the
    // first such sign to gather themselves. `unmistakable` (a bang, a shot, a shout, the
    // enemy in view) starts that time over if all there had been were quiet signs, such as
    // footsteps. Ask Surprise about the appearance that brought the alarm before raising it.
    // It lapses after surprise.stand_down_seconds without another.
    void Alarm(double now, bool unmistakable);
    // Flashed or stunned: nothing of the muster time passes; call while it lasts.
    void Stun(double now);
    // A blast from nobody in particular: an unmistakable alarm that also puts them on edge.
    void Startle(double now);
    // Alarmed, and has had the muster time.
    bool Mustered(double now) const;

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
    bool Alarmed(double now) const;
    void KeepAlarm(double time);        // for Alertness

    std::vector<Contact> contacts_;
    std::vector<Track> tracks_;         // parallel to contacts_
    std::vector<double> alarms_;        // times of loud noises, oldest first
    double alarmedAt_ = -1;             // the first sign of this alarm, -1 if never alarmed
    double musterFrom_ = -1;            // when the muster time began
    double lastSign_ = -1;
    bool sure_ = false;                 // this alarm has had an unmistakable sign
};

// ---- Stress ------------------------------------------------------------------

enum class StressEvent {
    ShoutedAt, ScreamNearby, GunshotNearby, ShotAt, Wounded,
    FlashbangNearby, StingerOrGas, DoorBreached, AllyDown, Surprised, Stunned
};

// `distance` in cm from the source. Returns the new level, 0..1.
float ApplyStress(float current, StressEvent event, float distance, Skill skill);
float DecayStress(float current, float seconds, Skill skill);
// For every moment a gun of the other side is on them and they can see it.
float AimedAtStress(float current, float seconds, Skill skill);

// ---- Morale, suppression, reaction -------------------------------------------

enum class MoraleEvent {
    AllyDown, AllySurrendered, Wounded, Flashed, OutOfAmmo, EnemyDown, AllyArrived
};

// Morale runs 1 (confident) to 0 (broken). Apply only events the actor knows about.
float ApplyMorale(float current, MoraleEvent event, Skill skill);
float RecoverMorale(float current, float seconds);

// How rounds passing close tell on one character (neoai/character.h).
struct Composure {
    float reachCm = 170;                // rounds passing further off do nothing
    float build = 1;                    // x what a round adds
    float halfLife = 2;                 // s for half of it to wear off
};
Composure ComposureOf(Skill skill);     // the middle of what that level gives
// `missDistance`: how close (cm) an incoming round passed. Returns the new level, 0..1.
float ApplySuppression(float current, float missDistance, const Composure& composure);
float DecaySuppression(float current, float seconds, const Composure& composure);

// ---- Company -----------------------------------------------------------------
// Others of one's own side, close by or known to be near, take the edge off while the police
// are about: one who joins them takes some stress away at once (and MoraleEvent::AllyArrived
// lifts them), and as long as they stay, stress wears off faster and morale comes back faster.
// Numbers under [company] in the tuning.

// Whether another of their side this far off counts: close with nothing in between, or seen
// this recently (negative: not seen).
bool InCompany(float distanceCm, bool clearLine, float secondsSinceSeen);
int CompanyCounted(int companions);            // no more than [company] most
float ArrivalStress(float stress);             // as one joins them
float CompanyStress(float stress, int companions, float seconds);
float CompanyMorale(float morale, int companions, float seconds);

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
    float penalty = 0;                  // log-odds off, for the difficulty (neoai/resolve.h)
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
    std::vector<Bystander> bystanders;  // allies and civilians near it
};
// ImproveAim means: stop, shoulder the weapon, keep tracking and let recoil settle.
FireDecision DecideFire(const FireInput& input);

// How to pull the trigger.
struct FirePlan {
    FireMode mode = FireMode::Single;   // selector position
    int rounds = 1;                     // rounds to fire before looking again
    float hitChance = 0;                // true chance at least one of them lands
    float expectedHits = 0;
    float perceivedChance = 0;          // what the shooter thinks hitChance is
    float seconds = 0;                  // trigger time
    float pauseSeconds = 0;             // to wait after the last round before the next pull
    float bystanderRisk = 0;            // chance of hitting one of the bystanders
    AimSolution aim;                    // where to point
};
// The mode and number of rounds this shooter would choose if they fired now.
FirePlan PlanFire(const FireInput& input);

struct Engagement {
    FireDecision decision = FireDecision::Hold;
    FirePlan plan;                      // meaningful when something can be shot at
};
// DecideFire together with the plan it was made on; DecideFire returns its decision.
Engagement DecideEngagement(const FireInput& input);

// A place to stand plus a lean that the mod has already measured with traces.
struct PeekOption {
    Vec3 position;
    Stance stance = Stance::Standing;
    Lean lean = Lean::None;
    float targetVisible = 0;            // fraction of the target we would see
    float selfExposed = 1;              // fraction of us the target would see
    float travelDistance = 0;           // cm to get there
    bool muzzleBlocked = false;         // seen from the eyes, but the gun cannot reach it
};
// Index into `options`, or -1 when none beats staying put.
// Include the current pose as an option (travelDistance 0, the shooter's stance and
// lean); without it a move is only chosen when it is worth something on its own.
int ChoosePeek(const std::vector<PeekOption>& options, const ShooterState& shooter);
// What ChoosePeek weighs a pose at, to rank candidates before measuring the best more closely.
float ScorePeek(const PeekOption& option, const ShooterState& shooter);
// Same, with the current pose given separately.
int ChoosePeek(const std::vector<PeekOption>& options, const ShooterState& shooter,
               const PeekOption& current);

// ---- Which enemy, and where to look or wait for one --------------------------
// All of it from what the actor has seen and heard; nothing here is told more.

// An enemy in view, as far as looking at them tells.
struct ThreatView {
    ActorId id = 0;
    float distance = 0;                 // cm
    float visible = 1;                  // 0..1 of them in sight
    float aimDegrees = 180;             // between where their weapon points and the line to us
    bool armed = true;                  // something to hurt us with in hand
    bool firing = false;                // shooting just now
    bool hurtUs = false;                // their shot or blow has just landed on us
};
// What `threat` weighs; `current` when it is the one already being taken on.
float ThreatScore(const ThreatView& threat, Skill skill, float stress, bool current);
// The index of the one to take on, -1 for none. `current` is that one now (0: nobody).
int ChooseThreat(const std::vector<ThreatView>& threats, ActorId current, Skill skill, float stress);

// Whether, having lost the other side from sight, they go and look for them rather than wait
// where they can watch. `seed` is the actor's own, so the answer only changes with its state.
bool GoesLooking(Skill skill, float stress, float morale, std::uint64_t seed);
// Whether someone who has heard nothing takes up a position on a way in while waiting.
bool SetsUpWaiting(Skill skill, std::uint64_t seed);

// A place to look for someone lost from sight: a doorway, a piece of cover.
struct SearchPlace {
    Vec3 at;                            // on the floor
    bool opening = false;               // a way they may have gone through
};
// The next place to try, -1 when there is nowhere left. `believed` is where they are thought
// to be (on the floor), `heading` the way they were last seen moving (zero: unknown), and
// `tried` the places already looked at.
int NextSearchPlace(const std::vector<SearchPlace>& places, const std::vector<Vec3>& tried, const Vec3& self,
                    const Vec3& believed, const Vec3& heading);
// Which way in to watch, -1 for none: of the doorways within `range` cm, the one on the way
// from where something was heard (`heard`), else the nearest.
int ChooseApproach(const Vec3& self, const std::optional<Vec3>& heard, const std::vector<Vec3>& openings,
                   float range);

}  // namespace neoai
