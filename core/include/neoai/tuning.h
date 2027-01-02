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
        // x the error of the hands and of moving; each character draws theirs once, between
        // these two (docs/design-factions.md, "Aim"). An untrained shooter's is three times
        // that of somebody trained to a fair standard, an elite one's under theirs.
        PerSkill aimErrorLow{3.0f, 2.25f, 1.5f, 1.05f, 0.6f};
        PerSkill aimErrorHigh{3.0f, 2.55f, 1.95f, 1.35f, 0.9f};
        // The sights trail a target moving across them: x tracking_lag_seconds.
        PerSkill trail{1.0f, 0.9f, 0.75f, 0.6f, 0.5f};
        // Turning the weapon onto a target, and the unsteadiness just after: x their seconds.
        PerSkill swing{1.67f, 1.33f, 1.0f, 0.83f, 0.67f};
        // What the part aimed at adds while no aim has been built on it: a torso or pelvis
        // multiplies the shooter's own error, a head or limb adds degrees to it (in quadrature).
        float torsoFactor = 1.5f;
        float headDegrees = 0.93f;
        float limbDegrees = 0.57f;
        float freeAimShare = 0.25f;             // error per degree the muzzle can float
        float freeAimRest = 0.2f;               // ...share left once it has come to rest
        float freeAimRate = 5.0f;               // 1/s it comes to rest, if the weapon says nothing
        float freeAimTurnRate = 90.0f;          // deg/s of turning that floats it fully again
        float swayAdsMultiplier = 0.6f;         // what moving spoils, felt down the sights
        float zoomExponent = 0.3f;              // hand error / zoom^this, aiming through optics
        float wallFactor = 2.0f;                // x (1 + f * how much the wall crowds the weapon)
        float wallMargin = 50.0f;               // cm the arms and elbows need beyond the muzzle reach
    } accuracy;

    // How aim builds on the person being shot at, and what is shot at (neoai/engage.h).
    struct Aim {
        PerSkill buildSeconds{4.0f, 3.0f, 2.0f, 1.5f, 1.0f};  // from nothing to full
        float slowSpeed = 130.0f;               // cm/s the part moves across at which it takes twice as long
        float forgetSeconds = 2.0f;             // out of sight this long, and all of it is gone
        PerSkill keep{0.0f, 0.25f, 0.5f, 0.7f, 0.85f};  // share kept on switching to another part
        // Each attack: the best shot there is, the head instead, else a limb instead.
        PerSkill bestShot{0.5f, 0.65f, 0.8f, 0.95f, 1.0f};
        PerSkill headInstead{0.2f, 0.15f, 0.1f, 0.05f, 0.0f};
    } aim;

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
        StressSpec nineBang{0.12f, 100, 500};  // each of the nine
        StressSpec stingerOrGas{0.40f, 200, 900};
        StressSpec doorBreached{0.20f, 300, 1500};
        StressSpec allyDown{0.25f, 500, 2000};
        StressSpec surprised{0.30f, 100000, 100000};
        StressSpec stunned{0.10f, 100000, 100000};  // tased, beanbagged, sprayed, flashed
        float aimedAtPerSecond = 0.15f;         // a gun on them that they can see, share of the calm left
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
        PerSkill radius{250.0f, 210.0f, 170.0f, 130.0f, 90.0f};  // cm: rounds passing further off do nothing
        float gain = 0.3f;                      // of a round right past the ear, x the share below
        PerSkill build{1.3f, 1.1f, 1.0f, 0.9f, 0.85f};
        PerSkill halfLifeSeconds{3.0f, 2.5f, 2.0f, 1.5f, 1.0f};
        // Rounds of their own side count only for somebody this far ahead of the muzzle.
        float ownSideAheadCm = 100.0f;
        float noticeCm = 250.0f;                // a round this near is known for what it is, at every level
    } suppression;

    // From seeing an enemy to being able to act on it (neoai/engage.h). HARD's seconds; the
    // other difficulties multiply them.
    struct Reaction {
        PerSkill low{0.70f, 0.50f, 0.35f, 0.25f, 0.18f};
        PerSkill high{1.10f, 0.75f, 0.55f, 0.40f, 0.30f};
        std::array<float, 3> difficulty{2.5f, 1.5f, 1.0f};  // CASUAL, STANDARD, HARD
        float surpriseFactor = 1.5f;            // x (1 + this * surprise)
        float stressFactor = 0.5f;              // x (1 + this * stress)
        float barelyVisible = 1.5f;             // x this when only a head shows
        float barelyShown = 0.1f;               // share of the body in sight that is "only a head"
        float plainlyShown = 0.5f;              // ...and that is as good as all of it
        float ready = 0.75f;                    // x this with the gun already on where they appear
        float floorSeconds = 0.17f;             // nobody is quicker than this
        PerSkill raiseSeconds{0.5f, 0.4f, 0.3f, 0.25f, 0.2f};  // to bring up a lowered gun
        float forgetSeconds = 4.0f;             // off them this long, seeing them again is a new sighting
    } reaction;

    // Getting out from under a gun that is on them (neoai/engage.h).
    struct Dodge {
        PerSkill chance{0.15f, 0.30f, 0.55f, 0.80f, 0.95f};
        PerSkill pauseLow{3.0f, 2.5f, 1.5f, 0.7f, 0.4f};    // s between two, HARD
        PerSkill pauseHigh{5.0f, 4.0f, 2.5f, 1.3f, 0.9f};
        std::array<float, 3> difficulty{2.5f, 1.5f, 1.0f};  // the pause x this: CASUAL, STANDARD, HARD
        float decentShot = 0.5f;                // a shot they give this chance is taken first
        float gunOnDegrees = 6.0f;              // a gun pointed this near them is on them
        float stepCm = 120.0f;                  // how far aside, in the open
        float stepShare = 0.5f;                 // of dodges in the open that are a step, not a lean
        float leanLow = 0.5f;                   // a dodge's lean goes from this share of a full one to all of it
    } dodge;

    // One number per skill level stands for a range this much either way of it, and each
    // character draws their own once.
    struct Traits {
        float spread = 0.2f;
    } traits;

    // Suspects by faction (neoai/character.h), percent. In the order of neoai::Faction.
    struct FactionRow {
        PerSkill skill;                         // untrained, amateur, trained, professional, elite
        float drugged;
        std::array<float, 5> will;              // very low, low, medium, high, fanatical
        std::array<float, 3> friendFalls;       // loses heart, unmoved, rallies
        std::array<float, 3> refusing;          // stalls, backs away, turns on you
        float fakes;                            // percent of HARD's refusals that are a fake surrender
        float grabs;                            // ...that are a grab for a civilian within reach
        float playsDead;                        // percent of those hit and still up who play dead, on CASUAL
    };
    struct Factions {
        // Not in any of the lists: a mod's own level. Skill comes from the mod's [Skills] then.
        FactionRow unlisted{{10, 25, 45, 17, 3}, 0, {10, 20, 40, 20, 10}, {50, 35, 15}, {30, 35, 35}, 5, 10, 7.5f};
        // The two who belong to nobody: a wanted man and an oligarch.
        FactionRow none{{100, 0, 0, 0, 0}, 0, {40, 40, 20, 0, 0}, {70, 25, 5}, {50, 45, 5}, 2, 2, 10};
        FactionRow meth{{70, 20, 7, 2, 1}, 100, {30, 35, 20, 10, 5}, {50, 20, 30}, {34, 33, 33}, 2, 10, 9.5f};
        FactionRow young{{50, 50, 0, 0, 0}, 0, {60, 30, 10, 0, 0}, {85, 15, 0}, {35, 60, 5}, 2, 3, 9.5f};
        FactionRow cultists{{50, 32, 13, 4, 1}, 0, {2, 3, 10, 25, 60}, {10, 60, 30}, {30, 5, 65}, 10, 15, 9};
        FactionRow eco{{30, 45, 18, 6, 1}, 0, {10, 25, 40, 20, 5}, {60, 30, 10}, {60, 25, 15}, 5, 5, 8.5f};
        FactionRow thugs{{25, 45, 22, 6, 2}, 20, {25, 45, 22, 6, 2}, {70, 20, 10}, {30, 50, 20}, 10, 15, 8.5f};
        FactionRow bikers{{15, 45, 28, 10, 2}, 15, {5, 10, 25, 45, 15}, {20, 30, 50}, {20, 15, 65}, 10, 10, 8};
        FactionRow mobsters{{10, 25, 45, 17, 3}, 0, {10, 20, 45, 20, 5}, {55, 35, 10}, {60, 25, 15}, 15, 10, 7.5f};
        FactionRow pirates{{8, 22, 45, 21, 4}, 0, {10, 25, 40, 20, 5}, {55, 30, 15}, {25, 50, 25}, 10, 15, 7.5f};
        FactionRow cartel{{5, 18, 45, 26, 6}, 0, {5, 10, 25, 45, 15}, {30, 50, 20}, {25, 20, 55}, 15, 15, 7};
        FactionRow terrorists{{5, 10, 25, 45, 15}, 0, {2, 3, 10, 25, 60}, {10, 60, 30}, {15, 10, 75}, 15, 20, 6.5f};
        FactionRow security{{0, 0, 30, 55, 15}, 0, {5, 25, 45, 20, 5}, {40, 55, 5}, {35, 50, 15}, 5, 3, 6};
        FactionRow veterans{{0, 0, 15, 60, 25}, 0, {2, 8, 20, 50, 20}, {20, 70, 10}, {20, 55, 25}, 10, 3, 5.5f};
        FactionRow mlo{{0, 0, 10, 30, 60}, 0, {0, 0, 10, 30, 60}, {5, 70, 25}, {20, 15, 65}, 10, 5, 5};
        PerSkill officers{0, 0, 30, 55, 15};    // SWAT AI outside Commander Mode
    } factions;

    // What being drugged does, on top of the skill level (docs/design-factions.md, "Drugged").
    struct Drugged {
        float swing = 2.0f;                     // each sighting, the reaction x 1/this to x this
        float aimStress = 0.45f;                // aim reads at least this much stress
        float shrug = 0.5f;                     // chance one less-lethal hit does not stop them
        float shrugSeconds = 10.0f;             // ...but a second within this always does
        float deaf = 0.4f;                      // share of the shouts that would work that do not
        float backsAway = 0.5f;                 // of backing away kept; the rest turns on you
        float rush = 0.15f;                     // chance, each time they meet somebody, to charge
        float rushSeconds = 6.0f;               // ...for this long
        float blindFire = 0.5f;                 // of those who would brace for a runner, who shoot instead
        float blindRounds = 6.0f;               // ...this many rounds
    } drugged;

    // Civilians giving up to an officer they are looking at (neoai/civilian.h), under [surrender].
    // From `gun` to `notTold` in log odds. Twos are from and to, drawn each time.
    struct Surrender {
        // The chance on a first yell: complier, freezer, hider, runner, defiant.
        std::array<float, 5> firstYell{0.85f, 0.55f, 0.55f, 0.40f, 0.12f};
        float gun = 0.5f;               // an officer they look at has a gun on them
        float stress = 1.0f;            // fully stressed
        float injury = 2.0f;            // nearly dead
        float lostMorale = 1.0f;        // no morale left
        float eachOfficer = 0.3f;       // each they are looking at after the first, 3 at most
        float toldAgain = 0.9f;         // each time they have refused in this encounter
        float lessLethal = 0.8f;        // hit with a beanbag, a pepperball or a rubber ball...
        float stunned = 2.5f;           // in a flash, gas, a sting, a taser or pepper spray...
        float blast = 1.5f;             // next to a door blown in...
        float lessLethalSeconds = 10.0f;  // ...or it is this lately over
        float notTold = 1.5f;           // taken off with only a gun on them, and no yell
        float leastChance = 0.02f, mostChance = 0.95f;
        float lookDegrees = 45.0f;      // their body this near to facing an officer is looking at them
        float turnSeconds = 3.0f;       // one who cannot turn round is let off after this
        std::array<float, 2> turnSpeed{150, 300};       // degrees a second they come round to an officer
        std::array<float, 2> toldSeconds{0.8f, 2.5f};   // of looking, before they answer a yell
        std::array<float, 2> gunSeconds{3.0f, 7.0f};    // ...or a gun on them, with no yell
        std::array<float, 2> againSeconds{1.5f, 4.0f};  // having refused, deaf to more for this long
        float overSeconds = 10.0f;      // no officer and no yell for this long: the encounter is over
        float behind = 0.6f;            // they had their back to the officer who began it
        // What those do who will not, by temperament: hesitate, argue, back away, bolt.
        std::array<std::array<float, 4>, 5> refusing{{{70, 5, 20, 5},       // complier
                                                      {80, 3, 14, 3},       // freezer
                                                      {35, 5, 40, 20},      // hider
                                                      {20, 10, 25, 45},     // runner
                                                      {15, 55, 15, 15}}};   // defiant
        // Of arguing and bolting, how much is left: with a gun on them, for each officer after the
        // first, just hit with something less than lethal, and with an officer this close.
        float holdGun = 0.7f, holdOfficer = 0.7f, holdLessLethal = 0.5f, holdClose = 0.7f;
        float closeCm = 300.0f;
        float holdLeast = 0.15f;        // ...and never less than this
        std::array<float, 2> boltSeconds{4.0f, 8.0f};   // running for it before they can be told again
        std::array<float, 2> backSeconds{2.5f, 5.0f};   // backing away
        float halfUp = 0.7f;            // how many put their hands half up while they take it in
    } surrender;

    // Whether a suspect an officer has gives up (neoai/resolve.h). Threes are CASUAL, STANDARD,
    // HARD; fives are by will to fight, very low to fanatical, and give HARD's chances. What
    // follows `firm` is in log odds.
    struct Resolve {
        std::array<float, 5> firmLow{0.30f, 0.50f, 0.65f, 0.80f, 0.90f};   // ignores a first yell...
        std::array<float, 5> firmHigh{0.50f, 0.70f, 0.85f, 0.90f, 0.97f};  // ...each draws their own
        std::array<float, 3> firm{0.35f, 0.6f, 1.0f};      // that chance, x this
        float behind = 1.2f;                               // an officer at their back
        float side = 0.6f;
        float stress = 1.5f;                               // at full stress
        float lostMorale = 1.5f;                           // with no morale left
        float perOfficer = 0.3f;                           // each beyond the first with a gun on them, 3 at most
        float perFriend = 0.6f;                            // off, for each of their own with them, 3 at most
        float unarmed = 1.5f;                              // no gun, or none with rounds
        std::array<float, 3> toldAgain{1.2f, 0.9f, 0.6f};  // each time they have refused, this encounter
        float negotiator = 0.8f;
        float lessLethal = 0.8f;                           // hit with a beanbag, a pepperball or a rubber ball...
        float stunned = 2.5f;                              // in a flash, gas, a sting, a taser or pepper spray...
        float blast = 1.5f;                                // next to a door blown in...
        float lessLethalSeconds = 10.0f;                   // ...or it is this lately over
        float stunnedFight = 0.35f;                        // of those who would turn on you, fake or grab, by then
        float notTold = 1.0f;                              // off, with only a gun on them and nobody yelling
        float leastChance = 0.02f, mostChance = 0.95f;
        float behindDegrees = 110.0f, sideDegrees = 60.0f;  // off the way they are looking
        std::array<float, 3> fight{0.25f, 0.5f, 1.0f};     // the share that turns on you, x this
        std::array<float, 3> fake{0.25f, 0.5f, 1.0f};      // the share that fakes it, x this
        std::array<float, 3> grab{0.25f, 0.5f, 1.0f};      // ...that goes for a hostage, x this
        std::array<float, 3> feign{1.0f, 0.8f, 0.6f};      // the share that plays dead when hit, x this
        float feignCm = 700.0f;                            // ...by somebody no nearer than this
        float grabCm = 1000.0f;                            // a civilian this near is within reach
        float lurk = 0.5f;                                 // of those who back away and are lost sight of, who lie in wait
        std::array<float, 3> holdSeconds{3.0f, 5.0f, 8.0f};  // for this long nothing talks them down
        float aimedRangeCm = 2500.0f;                      // a gun further off does not have them
        float gunSeconds = 1.5f;                           // a gun on them this long makes them think, unasked
        float overSeconds = 10.0f;                         // no gun on them this long: the encounter is over
        std::array<float, 2> fakeSeconds{1.2f, 3.1f};      // of laying the gun down, before it comes back up
        float placeNear = 0.95f;                           // only just talked into it: lays the gun down...
        float placeFar = 0.25f;                            // ...and this far past that, in log odds, or further
        float placeMargin = 2.5f;
        float placeStunned = 0.3f;                         // stunned: x this
        std::array<float, 2> placeSpeed{1.0f, 1.25f};      // of the game's animation of it
        float fakeSidearm = 0.5f;                          // who could do either fakes it with the sidearm
        std::array<float, 2> reachWait{1.5f, 5.0f};        // s on their knees before they think of reaching
        PerSkill reachWatched{0.3f, 0.25f, 0.2f, 0.15f, 0.1f};  // a second, with one gun on them that they see
        PerSkill reachUnwatched{0.4f, 0.6f, 0.8f, 1.1f, 1.5f};  // ...with none
        float reachNearCm = 150.0f;                        // not with an officer this near
        float reachPatience = 15.0f;                       // s without a moment for it, and they leave it at that
        float reachYelled = 0.35f;                         // ...as do this many when yelled at again
        float rally = 0.25f;                               // morale a friend's fall gives one who rallies
    } resolve;

    // What a stun leaves behind (neoai/resolve.h), for every AI.
    struct Stun {
        PerSkill recoverSeconds{3.5f, 3.0f, 2.5f, 2.0f, 1.5f};  // to find their feet once it is over
        float recoverJitter = 0.3f;                        // x (1 -+ this), each time another
        float blastNearCm = 300.0f, blastFarCm = 1200.0f;  // a charge on a door is felt in full, and no more
    } stun;

    // Hiding spots (neoai/hiding.h). Twos are from and to; each time they hide draws its own.
    struct Hiding {
        float radiusCm = 2500.0f;                          // a spot no further than this on foot
        std::array<float, 2> staySeconds{45.0f, 120.0f};   // in it at most
        std::array<float, 2> quietSeconds{12.0f, 30.0f};   // hearing nobody this long, they come out
        float lookDegrees = 35.0f;                         // an officer looking this near them sees them
        float gunCm = 800.0f;                              // a gun on the spot counts from no further than this
    } hiding;

    struct Fire {
        float minChanceLethal = 0.15f;
        float minChanceLessLethal = 0.45f;
        PerSkill discipline{-0.05f, -0.03f, 0.0f, 0.0f, 0.0f};  // added to the minimum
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
        PerSkill discipline{-0.15f, -0.07f, 0.0f, 0.05f, 0.08f};  // added to it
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
        // How far to lean (neoai/engage.h, LeanDraw). The chance that they judge at all how far
        // it takes; then they go this much past it, cm of the head's way. The others lean
        // anything from guessLow of a full lean to all of it.
        PerSkill judgeChance{0.1f, 0.4f, 0.75f, 0.95f, 1.0f};
        PerSkill pastLowCm{-15.0f, -10.0f, -4.0f, 0.0f, 0.0f};
        PerSkill pastHighCm{30.0f, 20.0f, 12.0f, 6.0f, 2.0f};
        float guessLow = 0.3f;
        PerSkill adjustSeconds{2.5f, 1.5f, 0.8f, 0.45f, 0.25f};  // between two looks at whether it still does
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
        PerSkill pullAjar{0.1f, 0.2f, 0.35f, 0.5f, 0.6f};      // of a peek: the door pulled, not pushed
        PerSkill pullOpen{0.05f, 0.1f, 0.2f, 0.3f, 0.35f};     // of opening it to go in
        PerSkill pullLook{0.1f, 0.35f, 0.65f, 0.9f, 0.97f};    // of seeing that a friend is in its way
        PerSkill kickBlocked{0.3f, 0.35f, 0.45f, 0.5f, 0.55f};  // of kicking a door held shut, not pulling it
        PerSkill blockedSeconds{1.4f, 1.1f, 0.8f, 0.6f, 0.5f};  // to set about that, give or take 40%
        float kickStunLow = 0.8f;               // s: who a door kicked open hits is stunned from this...
        float kickStunHigh = 2.2f;              // ...to this, less near the hinge
        float kickShove = 280.0f;               // cm/s: and thrown back
        float disarmLow = 0.25f;                // of taking their own trap off a door to go through, with
        float disarmHigh = 0.85f;               // no drive to get at the enemy, and with all of it
        PerSkill disarmDetourCm{1500, 2000, 3000, 3500, 4000};  // they go round if it is no further, +-30%
        PerSkill disarmPace{0.7f, 0.8f, 0.95f, 1.05f, 1.15f};   // x an officer's, +-12%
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
        float followUncertaintyCm = 225.0f;     // seen within the window and heard since: this sure
        float kickedDoorSeconds = 4.0f;         // the game's own fire at a door kicked in: this soon after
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
        PerSkill breakOff{0.2f, 0.3f, 0.45f, 0.55f, 0.65f};  // chance, for each time they lose
                                                // someone, to stop on their way and fire
        float officerMarginCm = 200.0f;         // friend_margin_cm for an officer
    } cover;

    // Speed, getting down and room for others (neoai/movement.h), under [movement].
    struct Movement {
        float walkShare = 0.75f;        // of the player's run speed: with a gun up on someone
        float walkPace = 170.0f;        // cm/s: a walk asked for
        float hurryPace = 320.0f;       // cm/s: a hurry asked for
        float civilianCalm = 170.0f;    // cm/s: a civilian with nothing to hurry about
        float escortFactor = 1.0f;      // escorting someone: no slower for it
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

    // Suspects who come for a VIP under escort (neoai/hunt.h), under [hunt].
    struct Hunt {
        float thresholdLeast = 0.2f;    // share of the tabled suspects below which they come
        float thresholdMost = 0.4f;
        float sizeLeast = 0.5f;         // share of the tabled suspects that come
        float sizeMost = 0.8f;
        float policeCm = 2000.0f;       // they come in no nearer to the police than this
        float walkCm = 2500.0f;         // ...nor to the VIP, on foot
        float easeSeconds = 30.0f;      // with nowhere that far off, both shrink over this long
        float easeLeast = 0.5f;         // ...to this share
        float exitCm = 1200.0f;         // ...and rather not this near to the way out
        float apartCm = 3000.0f;        // between one's way in and the next's, where there is room
        float stopCm = 350.0f;          // the least from one place looked at to the next
        float revisitSeconds = 120.0f;  // a place looked at is left alone this long
        float lookLeast = 1.5f;         // s looking round at each
        float lookMost = 4.0f;
        float attendedCm = 800.0f;      // police this near the VIP are with them
        float knownSeconds = 6.0f;      // ...this long after they were last seen or heard
        float doubtLeast = 1.0f;        // s of making sure nobody is with the VIP
        float doubtMost = 2.5f;
    } hunt;

    // Suspects who fire at random round them on the levels that have it (neoai/aimless.h), under
    // [random_fire].
    struct RandomFire {
        PerSkill chance{0.6f, 0.55f, 0.5f, 0.4f, 0.3f};  // that a suspect is one who does it
        float burstLeast = 1.0f;        // s one burst lasts, bringing the gun round included
        float burstMost = 2.0f;
        float pauseLeast = 15.0f;       // s between their bursts as a rule, drawn once for each
        float pauseMost = 60.0f;
        float pauseSpread = 0.5f;       // each pause is up to this share shorter or longer
        float calmSeconds = 3.0f;       // nothing against it for this long before they begin
        float reachLeastCm = 250.0f;    // the point they fire at is this far off
        float reachMostCm = 500.0f;
        float roomCm = 150.0f;          // clear before the gun, or another way is drawn
        float spareCm = 150.0f;         // friends and civilians they know of are this far beside
        float spareDegrees = 25.0f;     // ...the line, and this far round from it
    } randomFire;

    // Where officers' grenades go when thrown through a door before going in (neoai/throwing.h),
    // under [throwing].
    struct Throwing {
        float nearestCm = 200.0f;       // from the doorway: nearer than this is the game's own throw
        float farthestCm = 1000.0f;
        float friendCm = 700.0f;        // not this near an officer or you, once beyond the door
        float doubtCm = 1500.0f;        // a suspect who may be this far off is still aimed at
        float togetherCm = 400.0f;      // suspects this near one another are aimed at as one
        float besideCm = 500.0f;        // from the suspects at most, or it goes for the middle
        float tries = 12.0f;            // places it is tried at, the nearest to the best one first
        // Flash and 9-bang: deeper only if nobody is known to hold the door.
        float freshSeconds = 12.0f;     // what was seen this long ago still holds
        float sweptShare = 0.85f;       // of what is by the door inside, seen by somebody
        float holdingCm = 400.0f;       // a suspect this near the doorway is holding it
        float watchingDegrees = 30.0f;  // ...and so is one further off, facing this near to it
    } throwing;

    // Whom a C2 charge on a door hurts besides those the game's blast found (neoai/charge.h), under
    // [charge].
    struct Charge {
        float reachCm = 300.0f;  // from the middle of the door; as far as the game's blast goes
        float chestCm = 130.0f;  // the lines start this far above the foot of the door
        float offCm = 20.0f;     // ...and this far off its far face
        float parts = 2.0f;      // of five of the body that must be in the open
        float bodyCm = 18.0f;    // somebody else this near to a line is in its way
    } charge;

    // What civilians do (neoai/civilian.h), under [civilians]. Weights in the order
    // complier, freezer, hider, runner, defiant.
    struct Civilians {
        std::array<float, 5> commonWeights{35, 25, 20, 15, 5};
        std::array<float, 5> hostileWeights{10, 10, 15, 10, 55};
        float holdSeconds = 3.0f;       // a state is kept at least this long
        float shoutSeconds = 6.0f;      // a shout still counts
        float policeAimCm = 800.0f;     // police aiming within this address them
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
        // Tear gas: breathing it for somewhere between these, they make for the way out of it,
        // to a place this far clear of the cloud.
        std::array<float, 2> gasSeconds{0.5f, 2.0f};
        float gasClearCm = 200.0f;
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

    // How well a sound carries (neoai/hearing.h), under [hearing].
    struct Hearing {
        // In the open each is heard plainly as far off as this, cm...
        // Steps, in the order of the speeds (SoundKind): walking crouched, the same at low ready,
        // walking upright, at low ready; jogging crouched, at low ready, upright, at low ready.
        // The walks are not heard through any wall.
        std::array<float, 8> stepsCm{150, 200, 300, 350, 400, 450, 800, 1200};
        float doorCm = 1000.0f;         // opened or shut, or its handle tried
        float loudCm = 2000.0f;         // shouts, screams, shots: further off it is somebody else's
        float faint = 1.5f;             // ...and faintly this many times as far
        // With every wall, floor and ceiling in between it sounds this many times further off
        // (neoai/walls.h says what is one)...
        float wall = 2.0f;
        float wallLoud = 1.5f;          // ...a shot, a blast or a door broken in this many
        float shutDoor = 1.0f;          // a shut door is as much as this many walls
        float floor = 1.5f;             // steps and doors: this much more for every floor
        float outside = 1.5f;           // ...and once from outdoors to indoors, or out
        // Loud music round them: beside the speakers everything sounds this many times as far off
        // (1: it covers nothing), less and less from the one distance to the other, cm.
        float music = 2.5f;
        float musicNearCm = 1000.0f;
        float musicFarCm = 6000.0f;
        // A shot, and a shout with nothing in the way, this near are heard over any music.
        float overMusicCm = 1000.0f;
    } hearing;

    // Suspects who hear the fastest jog close by (SoundKind::StandJogLow) bracing for whoever it is,
    // under [brace].
    struct Brace {
        std::array<float, 3> chance{0.15f, 0.5f, 0.95f};  // CASUAL, STANDARD, HARD
        float quietSeconds = 15.0f;   // of no such steps, and the next are a new episode
        float holdSeconds = 8.0f;     // they stay braced this long after the last of it
    } brace;
    // The officers' rules of engagement (roe.h), under [roe].
    struct Roe {
        float gunOnDegrees = 15.0f;   // a gun this near to someone is on them
        float advanceSpeed = 50.0f;   // cm/s towards an officer, gun up, is coming at them...
        float advanceDegrees = 45.0f;  // ...if they are headed this near to straight at them
        float bladeCm = 700.0f;       // coming with a blade counts from no further than this
        float forceSeconds = 4.0f;    // an attack with bare hands counts this long (the score's own)
        float threatLasts = 2.0f;     // once a threat, one for this long unless they give up
        // The chance to give up: this long after a yell, or with only a gun on them.
        std::array<float, 2> chanceSeconds{1.0f, 2.0f};
        float breakOffSeconds = 3.0f;  // in view, gun on nobody and doing nothing: the fight is over
        float quietSeconds = 10.0f;    // ...and out of view
        float hostageChance = 0.9f;    // of hitting one who holds a hostage, as the officer sees it
        float shoutSeconds = 1.5f;    // in view and not complying before less-lethal is used
    } roe;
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
