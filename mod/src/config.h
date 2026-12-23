// NeoAI.ini, next to the DLL. Re-read while the game runs whenever the file changes.
// The capitalised sections belong to the mod; the lowercase ones are the decision core's
// tuning (core/include/neoai/tuning.h).
#pragma once

#include <string>
#include <vector>

#include <neoai/core.h>

namespace mod {

struct Config {
    // [General]
    bool enabled = true;          // 0: the DLL loads but hooks nothing
    bool overlay = true;          // overlay visible at start
    int overlayKey = 0x77;        // F8
    int masterKey = 0x76;         // F7: turns every behaviour change off and on

    // [Features]
    bool stress = true;
    bool shareStress = true;      // write it into the game's own value, so stock reactions see it
    bool surpriseSurrender = true;
    bool fireDiscipline = true;
    bool aimModel = true;
    bool fireModes = true;        // burst and automatic fire when the odds call for it
    bool lean = false;

    // [Mod]
    float overlayRange = 4000.0f;      // cm
    int overlayMaxAgents = 8;
    float sightRange = 6000.0f;        // cm
    float sightHalfAngle = 75.0f;      // degrees

    float surrenderSurprise = 0.4f;    // surprise needed before NeoAI offers surrender
    int traceBudget = 200;             // line traces NeoAI may spend in one frame
    int decisionsPerFrame = 4;         // engagement decisions in one frame

    // [Debug]
    bool trace = false;                // log hook events and every AI shot
    bool survey = false;               // log every AI's raw game state periodically
};

enum class WeaponKind { Pistol, Smg, Rifle, Shotgun, Lmg, Sniper, LessLethal };

// A recoil block for a weapon the game gives none, in the same terms as the game's own.
struct Recoil {
    std::vector<neoai::AimOffset> pattern;  // kick of each round in degrees, repeating
    float firstShot = 1.0f;                 // FirstShotRecoil
    float ads = 1.0f;                       // ADSRecoilMultiplier
    float growthPitch = 0, growthYaw = 0;   // RecoilMultiplierPitch / Yaw
    float returnShare = 0, returnSpeed = 0;  // RecoilReturnPercentage / InterpSpeed
    bool dropYaw = true;                    // as the game does for assault rifles
};

void ConfigInit(const std::wstring& path);
// Returns true when the file changed and was read again. Game thread only.
bool ConfigPoll();
const Config& Cfg();

// From [Skills]: the archetype's own entry, else the role's default.
neoai::Skill SkillFor(const std::string& archetype, neoai::Role role);
// Fill-ins for what the game leaves unset on a weapon, by its short name ("M249"): a weight
// in kg from [WeaponWeight] (0 = none), a recoil block from [WeaponRecoil.<name>].
float WeightFor(const std::string& weapon);
const Recoil* RecoilFor(const std::string& weapon);
// What a weapon's own numbers do not say, from [WeaponClass], else built-in per kind.
neoai::WeaponProfile WeaponDefaults(WeaponKind kind);

}  // namespace mod
