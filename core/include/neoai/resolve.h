// How hard a suspect is to talk down, by the difficulty the player chose: whether they stand
// firm when told to give up, and what they do about it instead. CASUAL is left exactly as the
// game and NeoAI otherwise play it; STANDARD and HARD suspects hesitate, back away or turn on
// the officer, HARD much more often. Engine-free and deterministic; the numbers are under
// [resolve] in the tuning.
#pragma once

#include <cstdint>
#include <string_view>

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
};

// The chance this suspect does not give in to being told to. 0 on Casual.
float DefianceChance(const DefianceInput& input);
// The odds NeoAI's surprise surrender loses, in log-odds: 0 on Casual.
float SurprisePenalty(Difficulty difficulty);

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
