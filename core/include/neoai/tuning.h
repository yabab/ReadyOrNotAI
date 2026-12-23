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
    } accuracy;

    struct Perception {
        // Size of the misjudgement in log-odds, drawn between min and max per seed.
        PerSkill misjudgeMin{0.6f, 0.35f, 0.15f, 0.0f, 0.0f};
        PerSkill misjudgeMax{1.9f, 1.0f, 0.45f, 0.2f, 0.1f};
        PerSkill overconfidence{0.5f, 0.5f, 0.5f, 0.5f, 0.5f};  // share that guess too high
        float stressWidening = 0.5f;            // misjudgement x (1 + f * stress)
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

    struct Fire {
        float minChanceLethal = 0.35f;
        float minChanceLessLethal = 0.45f;
        PerSkill discipline{-0.15f, -0.07f, 0.0f, 0.05f, 0.08f};  // added to the minimum
        PerSkill panic{0.5f, 0.35f, 0.2f, 0.08f, 0.0f};  // minimum x (1 - panic * stress)
        float scarcity = 0.3f;                  // added as ammunition runs out
        float comfortableSpares = 2.0f;         // this many spares = not scarce
        float suppressiveChance = 0.1f;         // minimum while under fire...
        float suppressiveReserve = 0.35f;       // ...if this share of comfortable ammo is left
        float patientChance = 0.65f;            // below this, wait for a much better shot
        float patientGain = 0.2f;
        float minGain = 0.05f;                  // improvement worth waiting for
        float tacticalReloadFraction = 0.35f;   // reload when idle below this magazine share
    } fire;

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
    } peek;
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
