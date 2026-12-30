// A gunfight as one shooter goes through it: how long until they act on what they see, how
// their aim comes on, what each attack is aimed at, and getting out from under the other
// one's gun. The same rules for suspects and SWAT AI. docs/design-factions.md, sections 5 to
// 7; numbers under [reaction], [aim] and [dodge] in the tuning.
#pragma once

#include <cstdint>
#include <functional>

#include "neoai/character.h"
#include "neoai/core.h"
#include "neoai/resolve.h"

namespace neoai {

// ---- Reaction -----------------------------------------------------------------

struct Sighting {
    Difficulty difficulty = Difficulty::Hard;
    Skill skill = Skill::Amateur;
    float surprise = 0;             // from Memory::Surprise
    float stress = 0;
    float shown = 1;                // share of the other in sight
    bool ready = false;             // the gun was already on where they appeared
    bool drugged = false;
};
// s from seeing somebody to being able to act on it. Drawn afresh for every sighting: hand it
// another seed each time. Raising and turning the gun come on top.
float ReactionDelay(const Sighting& sighting, std::uint64_t seed);

// ---- Aim coming on ------------------------------------------------------------

// Aim built up on one person, 0 (they have only just begun) to 1.
struct AimBuild {
    ActorId target = 0;
    int part = -1;                  // the BodyPart it was built on
    float built = 0;
};
// `seconds` of having the sights on `target`, at body part `part` of them (-1: the one it is on
// already). `speedAcross` is how fast that part moves across the shooter's view, cm/s, and
// their own lean or crouch counts too. Another target starts from nothing, another part keeps
// a share.
void BuildAim(AimBuild& aim, ActorId target, int part, float speedAcross, float seconds, const Traits& traits);
// `seconds` with them out of sight.
void LoseAim(AimBuild& aim, float seconds);
// Puts the aim, and what is this shooter's own, into the state the odds are worked out from.
void ApplyAim(ShooterState& shooter, const AimBuild& aim, ActorId target, const Traits& traits);

// What the next attack is aimed at. Another seed for every attack.
AimChoice ChooseTarget(const Traits& traits, std::uint64_t seed);

// ---- Dodging ------------------------------------------------------------------

struct GunOnMe {
    bool seen = false;              // whoever it is, is in view
    float seconds = 0;              // how long their gun has stayed on them
    float reaction = 0.3f;          // their own delay (ReactionDelay)
    float shot = 0;                 // the chance they give their next shot, 0 when they have none ready
};
// Whether there is a gun on them they have had time to take in, and nothing better to do
// about it than get out of its way.
bool ShouldDodge(const GunOnMe& gun);
// Whether they do, this time. Another seed for every occasion.
bool WillDodge(Skill skill, std::uint64_t seed);
// s until the next, dodged or not.
float DodgePause(Difficulty difficulty, Skill skill, std::uint64_t seed);

// How far a dodge's lean goes, of a full one. Another seed for every dodge.
float DodgeLean(std::uint64_t seed);

enum class DodgeWay { None, Duck, Lean, Step };
const char* DodgeWayName(DodgeWay way);
// Into cover if they are at some. In the `open`, aside or to another lean, as drawn; else
// another lean. The other one of the two when only that can be done.
DodgeWay ChooseDodge(bool cover, bool open, bool canLean, bool canStep, std::uint64_t seed);

// ---- How far to lean ----------------------------------------------------------

// How somebody goes about one look round, or over, what hides them, or about getting back
// behind it. Drawn for each: hand it another seed every time. Numbers under [peek].
struct LeanDraw {
    bool judges = true;             // they see how far it takes; if not they just lean
    float pastCm = 0;               // judging: how much further than that they go (negative: short of it)
    float guess = 1;                // not judging: how far they go, of a full lean
};
LeanDraw DrawLean(const Traits& traits, std::uint64_t seed);
// Where one who judges it ends up between hidden (0) and as far out as that lean goes (1).
// `enough` is the least that will do, and `cmAt` how far the head has gone at a share of the way:
// never back, but not evenly either.
float LeanTo(const LeanDraw& draw, float enough, const std::function<float(float)>& cmAt);

}  // namespace neoai
