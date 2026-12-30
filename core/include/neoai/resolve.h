// How hard a suspect is to talk down: whether they stand firm when told to give up, and what
// they do about it instead. Both go by the will to fight they drew and the faction they are of
// (neoai/character.h); the difficulty the player chose makes them softer below HARD.
// Engine-free and deterministic; the numbers are under [resolve] and [factions] in the tuning.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "neoai/character.h"
#include "neoai/core.h"

namespace neoai {

enum class Difficulty { Casual, Standard, Hard };
const char* DifficultyName(Difficulty difficulty);
// The game's difficulty tag, e.g. "Difficulty.Standard.Hard". One it does not know (another
// mod's, or a new one) counts as Standard, the game's own default; `known` is then false.
Difficulty DifficultyFromTag(std::string_view tag, bool* known = nullptr);

// Stall: stays put and does not comply. Retreat: backs away from the officer. Fight: brings the
// weapon to bear on them.
enum class Defiance { Yield, Stall, Retreat, Fight };
const char* DefianceName(Defiance defiance);

struct DefianceInput {
    Difficulty difficulty = Difficulty::Standard;
    float surprise = 0;          // from Memory::Surprise
    float morale = 1;
    float health = 1;
    bool armed = true;           // a gun in hand with rounds for it
    bool canRetreat = true;      // there is somewhere to back away to
    bool behind = false;         // an officer at their back, close
    int officers = 1;            // of the police in view
    int friends = 0;             // of their own side with them
    int stood = 0;               // times they have already stood firm

    // Who they are: SetCharacter fills these in.
    float standsFirm = 0.75f;    // HARD's chance that they ignore a first shout
    std::array<float, 3> refusing{30, 35, 35};  // stalls, backs away, turns on you
    bool drugged = false;
};
void SetCharacter(DefianceInput& input, const Traits& traits);

// The chance this suspect does not give in to being told to.
float DefianceChance(const DefianceInput& input);
// The odds NeoAI's surprise surrender loses on a difficulty, in log-odds: 0 on Casual.
float SurprisePenalty(Difficulty difficulty);
// The odds it loses, or gains, by their will to fight. Goes on top of the other. An amateur
// caught out by one officer with a gun on them then gives up, on HARD, as often as
// Traits::caughtOut says.
float WillPenalty(const Traits& traits);

struct Stand {
    Defiance what = Defiance::Yield;
    float seconds = 0;           // for this long nothing talks them down
};
// What they do this time: whether they give in, and if not, what they do about it. The same
// seed and situation always give the same answer.
Stand Confront(const DefianceInput& input, std::uint64_t seed);
// The second half of that, for one who has already refused: never Yield.
Stand Respond(const DefianceInput& input, std::uint64_t seed);

}  // namespace neoai
