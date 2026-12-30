// Who a character is: the faction a suspect belongs to, by the roster row they were spawned
// from, and everything that is drawn once for each of them. docs/design-factions.md is the
// design; the chances are under [factions], [traits] and [drugged] in the tuning.
//
// Every draw comes from the character's own seed, so asking again gives the same person, and a
// change to the tuning changes them as little as it can.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "neoai/core.h"

namespace neoai {

enum class Faction {
    Unlisted,       // a roster NeoAI does not know: another mod's level
    None,           // belongs to nobody (Amos Voll, Sah'id): always untrained
    Meth, Young, Cultists, Eco, Thugs, Bikers, Mobsters, Pirates, Cartel, Terrorists, Security, Veterans, Mlo
};
constexpr int kFactions = 15;
const char* FactionName(Faction faction);
// The faction of a row in a roster table, by their names in the game's data: "AIDataTable_Meth"
// (with or without what the game puts before it) and "sp_m_meth_cook". Case does not matter.
Faction FactionOf(std::string_view table, std::string_view row);

const char* SkillName(Skill skill);

// How much it takes to make them give up.
enum class Will { VeryLow, Low, Medium, High, Fanatical };
const char* WillName(Will will);

// One of a level, drawn with these chances (of whatever total). A row of zeros: `otherwise`.
Skill DrawSkill(const PerSkill& chances, std::uint64_t seed, Skill otherwise = Skill::Amateur);
// The level a suspect of this faction is, and a SWAT officer outside Commander Mode.
Skill DrawSkill(Faction faction, std::uint64_t seed);
Skill DrawOfficerSkill(std::uint64_t seed);

// Commander Mode: an officer's level follows their mood, which the game's roster screen draws
// from their stress. Content: elite. Anxious: professional. Stressed or in crisis: trained.
enum class Mood { Content, Anxious, Stressed, Crisis };
const char* MoodName(Mood mood);
Mood MoodOf(float rosterStress);
Skill OfficerSkill(Mood mood);

struct Traits {
    Faction faction = Faction::Unlisted;
    Skill skill = Skill::Amateur;
    bool drugged = false;
    Will will = Will::Medium;
    float standsFirm = 0.75f;       // HARD's chance that they ignore a first shout
    float caughtOut = 0.5f;         // HARD's chance that an amateur like this, caught out, gives up

    // Their own share of what the level gives.
    float aimError = 1;             // see ShooterState
    float trail = 1;
    float swing = 1;
    float buildSeconds = 2;         // to build aim from nothing to full
    float keep = 0.5f;              // of it, on switching to another part
    float raiseSeconds = 0.3f;      // to bring up a lowered gun
    float adjustSeconds = 1;        // to see that a lean no longer serves (neoai/engage.h)
    Composure composure;
};
// The character this seed is, being of that faction and level. Officers and the player have a
// level only: pass Faction::None.
Traits DrawTraits(Faction faction, Skill skill, std::uint64_t seed);

// The numbers of a faction, as the tuning has them.
const Tuning::FactionRow& RowOf(Faction faction);

// What it does to a suspect that one of their own falls or gives up. Drawn each time.
enum class FriendFalls { LosesHeart, Unmoved, Rallies };
FriendFalls ReactToFall(Faction faction, std::uint64_t seed);
// Their morale after it (AllyDown or AllySurrendered).
float ApplyFall(float morale, MoraleEvent event, const Traits& traits, std::uint64_t seed);

// Whether one hit of something less than lethal fails to stop somebody drugged. `sinceLast`:
// s since the last one, negative if there was none.
bool ShrugsOff(const Traits& traits, float sinceLast, std::uint64_t seed);
// Whether somebody drugged charges whoever they have just met.
bool Charges(const Traits& traits, std::uint64_t seed);
// Whether somebody drugged who hears running shoots at the way in rather than waiting for them.
bool ShootsBlind(const Traits& traits, std::uint64_t seed);
// The stress their aim reads: their own, and no less than the drugs give.
float AimStress(const Traits& traits, float stress);

}  // namespace neoai
