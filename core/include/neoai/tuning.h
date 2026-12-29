// Every tunable constant of the decision core, and the ini parser for hot reloading.
//
//   neoai::Tuning tuning;                  // the defaults
//   std::vector<std::string> errors;
//   neoai::ParseTuning(fileText, tuning, &errors);
//   neoai::SetTuning(tuning);              // game thread only
//
// FormatTuning(neoai::Tuning{}) writes a complete, ready-to-edit ini file.
#pragma once

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace neoai {

// One value per Skill: untrained, amateur, trained, professional, elite.
using PerSkill = std::array<float, 5>;
// Stress event: gain (0..1 of the remaining headroom), full-effect radius, zero radius (cm).
using StressSpec = std::array<float, 3>;
// A body part: width, height, centre above the chest, centre of each limb beside the middle (cm).
using PartSpec = std::array<float, 4>;

struct Tuning {
    struct Accuracy {
        float targetWidth = 40.0f;              // cm, effective silhouette
        float targetHeightStanding = 150.0f;
        float targetHeightCrouched = 100.0f;
        float spreadToSigma = 0.5f;             // cone half-angle -> standard deviation
        float handErrorDegrees = 1.0f;          // human wobble from the hip
        float handAdsMultiplier = 0.45f;        // ...down the sights
        float fullSpeed = 400.0f;               // cm/s where the moving multiplier is reached
        float crouchMultiplier = 0.85f;
        float sideLeanMultiplier = 1.1f;
        float verticalLeanMultiplier = 1.05f;
        float diagonalLeanMultiplier = 1.15f;
        float stressFactor = 1.5f;              // x (1 + f * stress^2)
        float injuryFactor = 0.75f;             // x (1 + f * (1 - health))
        float suppressionFactor = 1.0f;         // x (1 + f * suppression)
        float impairmentFactor = 8.0f;          // x (1 + f * impairment)
        float settleFactor = 1.5f;              // x (1 + f * exp(-secondsOnTarget / settle))
        float recoilShotCap = 8.0f;             // recoil stops building after this many
        float trackingLagSeconds = 0.1f;        // lag behind a target moving across
        float pelletSpreadDegrees = 2.5f;       // shotgun default, cone half-angle
        PerSkill skillAimMultiplier{1, 1, 1, 1, 1};  // 1 = experience never changes true odds
        float freeAimShare = 0.25f;             // error per degree the muzzle can float
        float freeAimRest = 0.2f;               // ...share left once it has come to rest
        float freeAimRate = 5.0f;               // 1/s it comes to rest, if the weapon says nothing
        float freeAimTurnRate = 90.0f;          // deg/s of turning that floats it fully again
        float swayAdsMultiplier = 0.6f;         // what moving spoils, felt down the sights
        float zoomExponent = 0.3f;              // hand error / zoom^this, aiming through optics
        float wallFactor = 2.0f;                // x (1 + f * how much the wall crowds the weapon)
        float wallMargin = 50.0f;               // cm the arms and elbows need beyond the muzzle reach
    } accuracy;

    // What the game's weapon numbers mean. The first group converts units; docs/design.md
    // says which are confirmed. The second describes the carbine everything is compared to.
    // (Spread, velocity spread and recoil pattern are confirmed to be degrees.)
    struct Handling {
        float weightToKg = 1.0f;                // ItemWeight and AttachmentWeight
        float spreadToDegrees = 1.0f;           // SpreadPattern component -> half range, degrees
        float velocitySpreadToDegrees = 1.0f;   // VelocitySpreadMultiplier, per cm/s
        float ammoSpreadToDegrees = 1.0f;       // ammunition SpreadPattern -> half range
        float recoilPitchToDegrees = 1.0f;      // RecoilPattern pitch -> degrees of muzzle rise
        float recoilYawToDegrees = 1.0f;        // RecoilPattern yaw
        float recoilApplyRate = 7.0f;           // 1/s at which the game feeds a kick into the view
        float recoilReturnInterpToRate = 1.0f;  // RecoilReturnInterpSpeed -> 1/s
        float spreadReturnToRate = 1.0f;        // SpreadReturnRate -> 1/s
        float freeAimToDegrees = 1.0f;          // FreeAimLimit, FreeAimLimitADS
        float freeAimInterpToRate = 1.0f;       // FreeAimInterpSpeed -> 1/s
        float dragToLagSeconds = 0.022f;        // InertiaDragAimRotation -> seconds behind the view
        float strafeToDegrees = 20.0f;          // InertiaDragStrafeRotation -> degrees at full strafe
        float stillKickScale = 0.5f;            // the game kicks this much less when standing

        // Heft, which sets swing, settle and wobble. The game has no accuracy code that reads
        // ItemWeight and leaves it unset on many guns, so heft comes from what it does author:
        // length, inertia drag and free aim. Weight is an extra of ours; 0 switches it off.
        float referenceReachCm = 55.0f;         // muzzle reach of a carbine
        float referenceDrag = 1.0f;             // InertiaDragAimRotation that means "carbine"
        float referenceFreeAim = 2.0f;          // FreeAimLimit that means "carbine", degrees
        float referenceWeightKg = 3.5f;
        float lengthExponent = 1.5f;            // heft ~ (reach / reference)^this
        float dragExponent = 0.5f;              // ... x (drag / reference)^this
        float freeAimExponent = 0.25f;          // ... x ((reference + free aim) / 2 reference)^this
        float weightExponent = 0.5f;            // ... x (weight / reference)^this, when known
        float swingSecondsPer90 = 0.35f;        // carbine, 90 degrees onto a target
        float swingExponent = 0.4f;             // swing time ~ heft^this
        float settleExponent = 0.25f;           // settle time ~ heft^this
        float holdExponent = 0.08f;             // hand wobble ~ heft^this
        float sightRadiusExponent = 0.25f;      // hand wobble ~ (reference / reach)^this
        float lagSeconds = 0.022f;              // no drag value: carbine muzzle behind the view
        float swayDegrees = 0.8f;               // carbine, at a full run
        float strafeDegrees = 8.0f;             // no drag value: carbine swing at full strafe
        float climbPerRecoilDegree = 1.0f;      // no RecoilPattern: climb per class recoil degree
        // The MovementSpeed*Scale values that mean "like the carbine". What they do in the
        // game is not known, so 0: ignored, and sway follows heft.
        float movementScaleReference = 0.0f;
        float movementRotationReference = 0.0f;
    } handling;

    // Standing and crouched: head, torso, pelvis, one arm, one leg.
    // Sizes measured off the game's own characters (scripts/tests/silhouette.ps1: head with
    // helmet, arms as they are held round a gun, legs to the floor).
    struct Body {
        PartSpec head{19, 28, 35, 0};
        PartSpec torso{34, 48, 0, 0};
        PartSpec pelvis{32, 20, -34, 0};
        PartSpec arm{16, 30, -6, 21.5f};
        PartSpec leg{14, 87, -85, 8};
        PartSpec headCrouched{19, 28, 31, 0};
        PartSpec torsoCrouched{34, 40, 0, 0};
        PartSpec pelvisCrouched{34, 18, -29, 0};
        PartSpec armCrouched{16, 28, -2, 21.5f};
        PartSpec legCrouched{16, 65, -58, 9};
        float sideDepth = 0.85f;                // torso depth / width: what a side-on body shows
    } body;

    // Holding the muzzle down.
    struct Recoil {
        PerSkill control{0.2f, 0.35f, 0.55f, 0.7f, 0.8f};  // share of the climb cancelled
        float gripShare = 0.5f;                 // ...of which stance and grip act at once
        float reactionSeconds = 0.2f;           // and the rest takes this long to react
        float stressLoss = 0.5f;                // control x (1 - f * stress)
        float crouchClimb = 1.0f;               // climb x this when crouched (the game: none)
        float jitter = 0.3f;                    // random share of each kick
    } recoil;

    // Burst and automatic fire.
    struct Modes {
        float aimCorrelation = 0.93f;           // share of the aiming error rounds have in common
        // How far the shooter counts each round as a fresh chance (they are not).
        float roundPrice = 0.03f;               // gain an extra round must bring
        float scarcityPrice = 2.0f;             // x (1 + f * how short of ammunition)
        PerSkill sprayReach{4000, 2000, 1200, 1500, 1500};  // cm, price x (1 + (d / this)^4)
        float minGain = 0.05f;                  // less than this is not worth a longer string
        PerSkill maxAutoRounds{15, 10, 6, 5, 5};
        PerSkill riskWeight{0, 1, 2, 3, 4};     // cost per chance of hitting a bystander
        PerSkill maxRisk{1.0f, 0.2f, 0.08f, 0.04f, 0.02f};  // never accept more than this
    } modes;

    struct Perception {
        // The most a shooter's idea of a chance is off from the true one, as points of chance
        // (0.05: a true 63% is seen as 58..68). Theirs is drawn evenly from -band to +band, so
        // it is as often too low as too high. Near 0 and 1 the band narrows to what fits on
        // both sides.
        PerSkill band{0.30f, 0.20f, 0.10f, 0.05f, 0.03f};
        float stressWidening = 0.5f;            // the band is x (1 + f * stress), both ways
    } perception;

    struct Memory {
        float sightRadius = 25.0f;              // cm of uncertainty for a fresh sighting
        float damageRadius = 300.0f;
        float footstepRadius = 150.0f;
        float voiceRadius = 150.0f;
        float shoutRadius = 200.0f;
        float doorRadius = 100.0f;
        float gunshotRadius = 300.0f;
        float explosionRadius = 500.0f;
        float otherNoiseRadius = 200.0f;
        float hearingDistanceError = 0.1f;      // extra radius per cm of distance
        float hearingScatter = 0.7f;            // share of that radius a sound is misplaced by
        float reportRadius = 200.0f;            // extra radius on an ally's report
        float uncertaintyGrowth = 100.0f;       // cm per second unobserved
        float maxUncertainty = 2000.0f;
        float forgetSeconds = 120.0f;
    } memory;

    struct Surprise {
        float reactionSeconds = 0.6f;           // information younger than this did not help
        float recencySeconds = 10.0f;           // e-folding time of expectation
        float baseToleranceDegrees = 30.0f;     // how far off the expected bearing is fine
        float maxToleranceDegrees = 75.0f;
        float falloffDegrees = 45.0f;
        float frontDegrees = 60.0f;             // within this of facing: not "behind"
        float behindDegrees = 150.0f;           // beyond this: fully behind
        float unknownInFront = 0.6f;            // surprise at a stranger you are looking toward
        float knownBehind = 0.3f;               // surprise at an expected threat behind you
        float alertSeconds = 20.0f;             // e-folding time of being on edge
        float alertRelief = 0.25f;              // share of surprise removed when on edge
        // Caught within this long of the first sign of the other side (or of being flashed or
        // stunned), they are still surprised; after it they are braced for whoever they face.
        float musterSeconds = 3.0f;
        float standDownSeconds = 30.0f;         // this long without a sign and they relax again
    } surprise;

    struct Stress {
        StressSpec shoutedAt{0.10f, 300, 1500};
        StressSpec screamNearby{0.08f, 300, 1500};
        StressSpec gunshotNearby{0.08f, 500, 3000};
        StressSpec shotAt{0.18f, 3000, 8000};
        StressSpec wounded{0.35f, 100000, 100000};
        StressSpec flashbangNearby{0.45f, 300, 1200};
        StressSpec stingerOrGas{0.40f, 200, 900};
        StressSpec doorBreached{0.20f, 300, 1500};
        StressSpec allyDown{0.25f, 500, 2000};
        StressSpec surprised{0.30f, 100000, 100000};
        PerSkill susceptibility{1.3f, 1.1f, 0.85f, 0.65f, 0.5f};
        PerSkill halfLifeSeconds{45, 35, 25, 18, 12};
    } stress;

    struct Morale {
        float allyDown = -0.25f;
        float allySurrendered = -0.2f;
        float wounded = -0.2f;
        float flashed = -0.1f;
        float outOfAmmo = -0.15f;
        float enemyDown = 0.2f;
        float allyArrived = 0.1f;
        float recoveryHalfLifeSeconds = 120.0f;
    } morale;

    // Others of their own side about while they are in contact with the police.
    struct Company {
        float nearCm = 600.0f;                  // this near with a clear line: together
        float awareCm = 2000.0f;                // or this near...
        float seenSeconds = 10.0f;              // ...and seen this recently
        float contactSeconds = 10.0f;           // the police seen or heard this recently
        float most = 3.0f;                      // no more than this many count
        float arrivalRelief = 0.2f;             // share of stress gone as one joins them
        float stressHalfLifeSeconds = 30.0f;    // per companion, on top of the usual wearing off
        float moraleHalfLifeSeconds = 30.0f;    // per companion, on top of the usual recovery
        float forgetSeconds = 60.0f;            // out of contact this long, a companion is new again
    } company;

    struct Suppression {
        float radius = 250.0f;                  // rounds passing further than this do nothing
        float gain = 0.3f;
        float halfLifeSeconds = 2.0f;
    } suppression;

    struct Reaction {
        PerSkill baseSeconds{0.7f, 0.55f, 0.45f, 0.35f, 0.28f};
        float surpriseFactor = 1.5f;
        float stressFactor = 0.5f;
    } reaction;

    struct Surrender {
        // Log-odds. Positive weights push toward giving up.
        PerSkill suspectBase{-2.0f, -2.5f, -3.2f, -4.0f, -5.0f};
        float civilianBase = 0.5f;
        float surprise = 3.0f;
        float behind = 1.2f;
        float stress = 1.5f;
        float injury = 2.0f;
        float perThreat = 0.3f;
        float perAlly = 0.6f;
        float aimedAt = 0.7f;
        float outOfAmmo = 2.5f;
        float lostMorale = 1.5f;
    } surrender;

    // Suspects above CASUAL hold out (neoai/resolve.h). The pairs are STANDARD, HARD; CASUAL
    // is left exactly as it was.
    struct Resolve {
        std::array<float, 2> surprisePenalty{0.5f, 1.4f};  // log-odds off the surprise surrender
        std::array<float, 2> standFirm{0.45f, 0.8f};       // chance of not giving in to being told
        std::array<float, 2> holdSeconds{5.0f, 8.0f};      // for this long nothing talks them down
        std::array<float, 2> again{0.6f, 0.75f};           // the chance times this each time after
        std::array<float, 3> standardChoice{0.55f, 0.3f, 0.15f};  // stall, back away, turn on them
        std::array<float, 3> hardChoice{0.3f, 0.35f, 0.35f};
        float surpriseLoss = 0.7f;                         // share of the chance full surprise takes
        float behindKeeps = 0.5f;                          // share left with an officer at their back
        float woundLoss = 0.6f;                            // share taken by no health at all
        float moraleLoss = 0.6f;                           // share taken by no morale at all
        float unarmedKeeps = 0.7f;
        float perFriend = 0.05f;                           // added for each of their own with them
        float perOfficer = 0.05f;                          // taken for each officer beyond the first
    } resolve;

    struct Fire {
        float minChanceLethal = 0.35f;
        float minChanceLessLethal = 0.45f;
        PerSkill discipline{-0.15f, -0.07f, 0.0f, 0.05f, 0.08f};  // added to the minimum
        // The minimum, and the chance below which they wait for a better shot, x
        // (1 - panic * stress): the more stressed, the poorer the shot they take.
        PerSkill panic{0.75f, 0.6f, 0.45f, 0.3f, 0.2f};
        float scarcity = 0.3f;                  // added as ammunition runs out
        float comfortableSpares = 2.0f;         // this many spares = not scarce
        float suppressiveChance = 0.1f;         // minimum while under fire...
        float suppressiveReserve = 0.35f;       // ...if this share of comfortable ammo is left
        float patientChance = 0.65f;            // below this, wait for a much better shot
        float patientGain = 0.2f;
        float minGain = 0.05f;                  // improvement worth waiting for
        float tacticalReloadFraction = 0.35f;   // reload when idle below this magazine share
    } fire;

    // A suspect's or civilian's swing (docs/design.md, "Melee"). The game sweeps a ball
    // forward from the attacker when the animation reaches its notify; these are that sweep,
    // the animations as measured in game, and when the AI takes a swing.
    struct Melee {
        using Pair = std::array<float, 2>;      // the two animations each set can play
        float reachCm = 150.0f;                 // the sweep's length
        float ballCm = 10.0f;                   // ...and the radius of its ball
        // A body as the sweep meets it, round: the ball touches when its way passes within
        // `halfWidth` of the middle and comes within `front` of it, less the further off to
        // one side it passes.
        float front = 23.0f;
        float halfWidth = 32.0f;
        // Seconds to the notify, cm the animation has carried the attacker forward by then
        // and, bare-handed, to the right.
        Pair bareSeconds{0.448f, 0.604f}, bareLungeCm{72.0f, 81.0f}, bareSideCm{-23.0f, 0.0f};
        Pair rifleSeconds{0.442f, 0.497f}, rifleLungeCm{60.5f, 46.4f};
        Pair pistolSeconds{0.458f, 0.618f}, pistolLungeCm{44.0f, 75.0f};
        Pair knifeSeconds{0.379f, 0.281f};      // no lunge: the attacker keeps its own pace
        float gapCm = 75.0f;                    // closer together than this the bodies collide
        // What cannot be told in advance: standard deviations of where the target will be.
        float sigmaAlongCm = 3.0f, sigmaSideCm = 5.0f;
        float motionUncertainty = 0.15f;        // plus this share of how far a moving one goes
        // The decision.
        float minChance = 0.5f;                 // as the AI perceives it, else it waits
        float injuryMisjudge = 0.5f;            // a wound misjudges like this much stress
    } melee;

    struct Peek {
        float see = 1.0f;                       // x sqrt(targetVisible)
        float exposure = 0.8f;                  // x selfExposed
        PerSkill awareness{0.5f, 0.7f, 1.0f, 1.2f, 1.3f};  // how much exposure is noticed
        float caution = 0.6f;                   // stress, injury, suppression raise exposure cost
        float reloadExposure = 2.5f;            // exposure cost with an empty magazine
        float travelPerMetre = 0.08f;
        float leanBonus = 0.1f;
        float crouchBonus = 0.03f;
        float margin = 0.08f;                   // a move must beat staying put by this
        float leanCover = 0.7f;                 // lean_bonus only when no more than this shows
        float peekOnly = 0.4f;                  // x see when the muzzle is blocked
        float lookSee = 0.5f;                   // what a mere look is worth (civilians)
        float lookEnough = 0.3f;                // share of the target that satisfies a look
        float lookExposure = 2.0f;              // x exposure cost for someone only looking
    } peek;

    // Which enemy to take on, and where to look or wait for one that is not in view.
    struct Tactics {
        float nearCm = 500.0f;                  // at this distance closeness counts half
        float nearWeight = 1.5f;
        float aimWeight = 1.0f;                 // their weapon on us...
        float aimOnDegrees = 10.0f;             // ...fully, within this
        float aimWideDegrees = 45.0f;           // ...not at all, beyond this
        PerSkill reading{0.3f, 0.5f, 0.8f, 1.0f, 1.0f};  // how much of that is picked out
        float armedWeight = 1.0f;
        float firingWeight = 0.6f;
        float hurtWeight = 0.8f;
        float visibleWeight = 0.3f;
        float keepWeight = 0.35f;               // x (1 + stress), for the one already taken on
        PerSkill searchShare{0.3f, 0.35f, 0.45f, 0.55f, 0.6f};  // who goes to look for one lost
        PerSkill waitShare{0.25f, 0.35f, 0.6f, 0.8f, 0.9f};     // who sets up on a way in unprompted
        float searchRadius = 900.0f;            // cm from where they are thought to be
        float triedRadius = 200.0f;             // cm: this near a place looked at is looked at
        float headingWeight = 0.5f;             // the way they were going
        float openingWeight = 0.3f;             // a doorway they may have gone through
        float travelWeight = 0.25f;             // per searchRadius of walking
        float approachMin = 250.0f;             // cm: a doorway nearer than this is no place to watch
    } tactics;

    // Suspects moving, doors, throwing and staying together (neoai/tactics.h). Written
    // under [tactics] as well. Per skill: untrained to elite.
    struct Maneuver {
        // How much they want to close with the enemy: base, spread of temperaments,
        // and what moves it.
        PerSkill driveBase{0.35f, 0.4f, 0.5f, 0.55f, 0.6f};
        PerSkill driveJitter{0.25f, 0.2f, 0.12f, 0.08f, 0.05f};
        float moraleWeight = 0.3f;
        float stressWeight = 0.3f;
        float suppressionWeight = 0.4f;
        float injuryWeight = 0.5f;
        float friendWeight = 0.08f;             // per armed friend seen, up to three
        float outnumberedWeight = 0.15f;        // per enemy more than us
        float lowAmmoShare = 0.25f;
        float lowAmmoWeight = 0.25f;
        float unarmedFarCm = 400.0f;
        float unarmedWeight = 0.4f;             // no gun and the enemy beyond that
        float advanceDrive = 0.55f;             // go at them from here up
        float holdDrive = 0.3f;                 // below this, give ground
        PerSkill contactAge{3, 6, 12, 20, 20};  // s: an older contact is not acted on
        PerSkill commitSeconds{3, 4, 6, 8, 8};  // a chosen posture is held at least this
        float flankChance = 0.3f;               // of going round with no particular reason
        float flankSuppression = 0.3f;          // ...above this suppression, always
        float flankPathRatio = 2.0f;            // the way round may be this much longer
        float buddySeconds = 10.0f;             // seen within this to be stayed with
        float buddyCm = 1500.0f;
        float followBehindCm = 150.0f;
        float followSideCm = 80.0f;
        float followers = 2.0f;
        float kickDrive = 0.5f;                 // kicks a locked door from here up
        float recklessDrive = 0.6f;             // the unpractised kick an unlocked one
        float peekAge = 5.0f;                   // s: a contact this old, the best peek first
        float throwCooldown = 8.0f;
        PerSkill throwAge{2, 4, 8, 8, 8};
        PerSkill throwChance{0.25f, 0.35f, 0.6f, 0.8f, 0.8f};  // per time it is weighed
        float throwUncertaintyCm = 250.0f;
        float throwRoomUncertaintyCm = 500.0f;  // ahead of going through a door: a flash fills the room
        float throwMinCm = 600.0f;
        float throwMinUntrainedCm = 300.0f;
        float throwMaxCm = 2000.0f;
        float launcherMinCm = 800.0f;
        float launcherMaxCm = 4000.0f;
        float friendBlastCm = 500.0f;           // a friend or civilian this near the point
        float clusterCm = 500.0f;               // contacts this close are worth one grenade
    } maneuver;

    // Firing at where someone is believed to be, through what is in between.
    struct Cover {
        PerSkill window{1, 1.5f, 3, 4, 4};      // s after losing them (untrained: only panicking)
        float heardUncertaintyCm = 150.0f;      // practised: heard, and this sure of where
        float sprayStress = 0.6f;               // the untrained fire through walls above this
        float sprayRounds = 8.0f;
        float killRounds = 3.0f;
        float killValue = 0.02f;                // chance x damage share worth a string
        float suppressRounds = 4.0f;
        float suppressAge = 2.0f;
        float suppressInterval = 4.0f;
        float gapSeconds = 1.0f;                // between any two strings through cover
        float reserveShare = 0.4f;              // of a magazine, kept back
        float friendMarginCm = 100.0f;          // plus the spread, from the line of fire
        float pastTargetCm = 300.0f;            // and this far beyond the point aimed at
    } cover;

    // Speed, getting down and room for others (neoai/movement.h), under [movement].
    struct Movement {
        float walkShare = 0.75f;        // of the player's run speed: with a gun up on someone
        float walkPace = 170.0f;        // cm/s: a walk asked for
        float hurryPace = 320.0f;       // cm/s: a hurry asked for
        float civilianCalm = 170.0f;    // cm/s: a civilian with nothing to hurry about
        float escortFactor = 0.6f;      // escorting or carrying someone
        float fireMaxSpeed = 260.0f;    // cm/s: faster than this is running, no shooting...
        float fireSettleSeconds = 0.25f;  // ...nor until the gun has come back up
        float duckAt = 0.45f;           // suppression that puts them down
        float riseBelow = 0.2f;         // below this for riseSeconds they get up
        float riseSeconds = 1.5f;
        float downSeconds = 1.5f;       // down at least this long
        float upSeconds = 0.5f;         // up at least this long
        float crouchOnMove = 1.0f;      // 0: only those standing still are put down
        float stillSpeed = 20.0f;       // cm/s: slower than this is standing
        float doorSeconds = 1.5f;       // standing in a doorway this long, they step out
        float doorDepth = 50.0f;        // cm either side of the door that is the doorway
        float corridorAhead = 250.0f;   // cm in front of the player that is their way
        float corridorHalf = 60.0f;     // and this far either side of their heading
        float lineMargin = 45.0f;       // cm either side of a line of fire
        float lineAhead = 150.0f;       // cm of their own walk looked at for one
        float lineLength = 1500.0f;     // cm a line of fire reaches when nothing stops it
        float waitSeconds = 1.5f;       // for a line to clear, then round behind the shooter
        float spacing = 90.0f;          // cm from others of a spot NeoAI picks
    } movement;

    // What civilians do (neoai/civilian.h), under [civilians]. Weights in the order
    // complier, freezer, hider, runner, defiant.
    struct Civilians {
        std::array<float, 5> commonWeights{35, 25, 20, 15, 5};
        std::array<float, 5> hostileWeights{10, 10, 15, 10, 55};
        float holdSeconds = 3.0f;       // a state is kept at least this long
        float shoutSeconds = 3.0f;      // a shout still counts
        float policeAimCm = 800.0f;     // police aiming within this address them
        float surrenderStress = 0.6f;   // anyone this stressed may give up when addressed
        float runFromPoliceCm = 500.0f;  // a runner not aimed at may still leave from here
        float gunmanCloseCm = 400.0f;   // a gunman within this freezes them
        float freezeStress = 0.85f;     // with danger near: frozen, whatever the temperament
        float nearCm = 1000.0f;         // danger within this is close
        float freshSeconds = 10.0f;     // a shot or a gunman this recent is current
        float watchSeconds = 5.0f;      // police or a gunman seen this recently
        float quietSeconds = 30.0f;     // of nothing before they ease up
        float shakenSeconds = 60.0f;    // and then no strolling for this long
        float thinkSeconds = 0.2f;
        float refugeTries = 16.0f;      // spots weighed before one is chosen
        float refugeKeepOffCm = 500.0f;  // the way to a refuge stays this far from the danger
    } civilians;

    // Suspects setting up for a fight they have heard (neoai/ambush.h), under [ambush].
    struct Ambush {
        // Each episode of trouble, a suspect who hears it and is not in it goes with this
        // chance, after a delay between the two below.
        PerSkill joinChance{0.3f, 0.4f, 0.55f, 0.65f, 0.7f};
        float delayMin = 1.0f, delayMax = 8.0f;
        float quietSeconds = 120.0f;    // of nothing, and the next noise is a new episode
        // How far each noise carries in the open, cm, and what a wall in the way does to it.
        float gunshotCm = 6000.0f;
        float suppressedCm = 1500.0f;
        float explosionCm = 8000.0f;
        float breachCm = 3000.0f;
        float shoutCm = 2500.0f;
        float screamCm = 3000.0f;
        float wallDivisor = 1.5f;
        float awayCm = 800.0f;          // nearer the noise than this they are in it
        float fightSeconds = 20.0f;     // seen an enemy or shot at within this: in it too
        float walkMaxCm = 1800.0f;      // how far they will go to set up
        float chokeFromNoiseCm = 300.0f;  // a doorway this near the noise is already lost
        float spotMinCm = 200.0f;       // from the doorway to where they wait
        float spotIdealCm = 500.0f;
        float spotMaxCm = 1200.0f;
        float spotMaxShown = 0.75f;     // at most this share of them seen from the doorway
        float giveUpSeconds = 240.0f;   // of nothing heard, and they stop waiting
        float sprungSeconds = 8.0f;     // they keep their place this long once it starts
        // The game walks nobody far from the player. 1: their walk is counted off and they are
        // put in place at the end of it, out of anyone's sight; 0: they wait until woken.
        float moveUnseen = 1.0f;
    } ambush;

    // Suspects who hear running close by bracing for whoever it is, under [brace].
    struct Brace {
        std::array<float, 3> chance{0.15f, 0.5f, 0.95f};  // CASUAL, STANDARD, HARD
        float runSpeed = 295.0f;      // cm/s: faster is running (a walk is 240, gun lowered 288)
        float hearCm = 1200.0f;       // how far running carries in the open; half through walls
        float quietSeconds = 15.0f;   // of no running, and the next is a new episode
        float holdSeconds = 8.0f;     // they stay braced this long after the last of it
    } brace;
    // The officers' rules of engagement (roe.h), under [roe].
    struct Roe {
        float gunOnDegrees = 15.0f;   // a gun this near to someone is on them
        float forceSeconds = 4.0f;    // an attack this recent makes a threat (the score's own)
        float threatLasts = 2.0f;     // once a threat, one for this long unless they give up
        float shoutSeconds = 1.5f;    // in view and not complying before less-lethal is used
    } roe;

    // NeoAI's own trigger.
    struct Trigger {
        // s a suspect takes to open on an enemy newly come to see. The spread is the game's own
        // AI's, measured over 122 ambush springs: most are quick, one in five waits much
        // longer. Each difficulty then cuts it short at its longest (CASUAL, STANDARD, HARD).
        float quickMin = 0.2f, quickMax = 1.9f;
        float slowShare = 0.2f, slowMax = 8.0f;  // the share that waits past quickMax
        std::array<float, 3> longest{8.0f, 3.5f, 1.0f};
        float forgetSeconds = 4.0f;   // off them this long, seeing them again is a new first sight
    } trigger;
};

// Applies `key = value` lines under `[section]` headers to `tuning`; `;` or `#` start a
// comment; per-skill values are comma separated. Good lines are applied even when others
// are bad. Returns false (and describes why in `errors`) if any line was rejected or a
// value had to be clamped. With `skipForeignSections`, sections the core does not own are
// ignored without complaint, so the tuning can share a file with other settings.
bool ParseTuning(std::string_view text, Tuning& tuning, std::vector<std::string>* errors = nullptr,
                 bool skipForeignSections = false);

// The whole of `tuning` as ini text that ParseTuning accepts.
std::string FormatTuning(const Tuning& tuning);

const Tuning& GetTuning();
void SetTuning(const Tuning& tuning);

}  // namespace neoai
