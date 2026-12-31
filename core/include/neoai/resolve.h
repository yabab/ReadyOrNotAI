// Whether a suspect gives up when an officer has them, and what they do if they do not. One
// draw decides it (docs/design-surrender.md): it starts from the will to fight they drew
// (neoai/character.h) and the difficulty the player chose, and what is against them, or for
// them, moves it. The caller sees to it that somebody does have them: an officer with a clear
// line to them and a gun on them. Engine-free and deterministic; the numbers are under
// [resolve] and [factions] in the tuning.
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
// weapon to bear on them. Fake: makes as if to give up, and then fights. Grab: goes for a
// civilian within reach, to hold them hostage.
enum class Defiance { Yield, Stall, Retreat, Fight, Fake, Grab };
const char* DefianceName(Defiance defiance);

// Where an officer stands, by how far off the way the suspect is looking.
enum class From { Front, Side, Behind };
const char* FromName(From from);
From FromOf(float degreesOffView);
// With several officers on them, the one furthest round behind them decides: a gun at their
// back is never overlooked for one in front.
From Worse(From a, From b);

// ---- What a stun leaves behind ---------------------------------------------------------------

// Seconds it takes one to find their feet once it has worn off, each time another.
float RecoverSeconds(Skill skill, std::uint64_t seed);
// 1 while they are in it, down to 0 over those seconds.
float Daze(float sinceOver, float recoverSeconds);
// 0..1: how hard a charge on a door hits somebody this far off, walls counted in.
float BlastFelt(float cm);

struct DrawInput {
    Difficulty difficulty = Difficulty::Standard;
    From from = From::Front;     // the worst of the officers on them
    int officers = 1;            // with a gun on them
    int friends = 0;             // of their own side with them
    float stress = 0;
    float morale = 1;
    bool armed = true;           // a gun in hand with rounds for it
    bool concealed = false;      // ...or none in hand and one tucked away: they pass for unarmed, and are not
    bool told = true;            // yelled at, or hit with something less than lethal; else only a gun on them
    int refused = 0;             // times they already have, this encounter
    bool negotiator = false;     // an officer has the trait
    bool lessLethal = false;     // hit with a beanbag, a pepperball or the like a moment ago
    float stunned = 0;           // 0..1: in a flash, gas, a sting, a taser or pepper spray, or only just out of it
    float blast = 0;             // 0..1: how near they were to a door that has just been blown in
    bool canRetreat = true;      // there is somewhere to back away to
    bool canFake = true;         // they have something to do it with
    bool canGrab = false;        // a civilian within reach, and something to hold to them

    // Who they are: SetCharacter fills these in.
    float standsFirm = 0.75f;    // HARD's chance that they ignore a first yell
    std::array<float, 3> refusing{30, 35, 35};  // stalls, backs away, turns on you
    float fakes = 0;             // percent of HARD's refusals that are a fake surrender
    float grabs = 0;             // ...that are a grab for a hostage, when there is one to be had
    float playsDead = 0;         // percent who play dead when hit, on CASUAL
    bool drugged = false;
};
void SetCharacter(DrawInput& input, const Traits& traits);

// The chance that they give up. Never certain, either way.
float GiveUpChance(const DrawInput& input);

struct Stand {
    Defiance what = Defiance::Yield;
    float seconds = 0;           // for this long nothing talks them down
};
// What they do this time: whether they give in, and if not, what they do about it. The same
// seed and situation always give the same answer.
Stand Confront(const DrawInput& input, std::uint64_t seed);
// The second half of that, for one who has refused: never Yield.
Stand Respond(const DrawInput& input, std::uint64_t seed);

// Whether one who has backed away and got out of sight lies in wait there for whoever follows.
bool LiesInWait(std::uint64_t seed);

// Hit by a round and still on their feet: the chance that they go down with it as if it had been
// the end of them, and lie there until nobody is looking. The same people who would fake giving
// up do it. Nobody does with the officer who shot them, `cmOff` away, near enough to see through it.
float PlayDeadChance(const DrawInput& input, float cmOff);
bool PlaysDead(const DrawInput& input, float cmOff, std::uint64_t seed);

// Yelled at by an officer who does not have them, nobody gives up. What they do instead goes by
// the same draw. Hide: or, with nowhere to, Retreat. Cover: the way the yell came from.
enum class Unseen { Hide, Retreat, Stay, Cover };
const char* UnseenName(Unseen unseen);
Unseen Overlooked(DrawInput input, std::uint64_t seed);

}  // namespace neoai
