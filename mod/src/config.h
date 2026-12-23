// NeoAI.ini, next to the DLL. Re-read while the game runs whenever the file changes.
// The capitalised sections belong to the mod; the lowercase ones are the decision core's
// tuning (core/include/neoai/tuning.h).
#pragma once

#include <string>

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
    bool lean = false;

    // [Mod]
    float overlayRange = 4000.0f;      // cm
    int overlayMaxAgents = 8;
    float sightRange = 6000.0f;        // cm
    float sightHalfAngle = 75.0f;      // degrees

    float surrenderSurprise = 0.4f;    // surprise needed before NeoAI offers surrender

    // [Debug]
    bool trace = false;                // log hook events and every AI shot
    bool survey = false;               // log every AI's raw game state periodically
};

enum class WeaponKind { Pistol, Smg, Rifle, Shotgun, Lmg, Sniper, LessLethal };

void ConfigInit(const std::wstring& path);
// Returns true when the file changed and was read again. Game thread only.
bool ConfigPoll();
const Config& Cfg();

// From [Skills]: the archetype's own entry, else the role's default.
neoai::Skill SkillFor(const std::string& archetype, neoai::Role role);
// From [Weapons], else built-in values per kind of weapon.
neoai::WeaponProfile WeaponDefaults(WeaponKind kind);

}  // namespace mod
