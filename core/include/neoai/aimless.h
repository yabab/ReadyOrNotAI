// Suspects who fire at random round them while they know of nobody: on which levels, who of them
// does it, how often, for how long and where to, and what keeps them from it. The game has this for
// one kind of suspect on a few levels ("Fire Randomly", docs/stock-ai/tactics.md, 5); elsewhere it
// is the mod's to carry out. It is never fire at somebody: where it goes is drawn without asking
// who is there. Numbers: Tuning::randomFire, under [random_fire]. docs/design-tactics.md.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "neoai/core.h"

namespace neoai::aimless {

struct Level {
    const char* name;          // as the game's menus have it
    const char* code;          // as its files do: RoN_<code>_BarricadedSuspects_Core
    bool gamesOwn = false;     // its own table sends out suspects who have the game's action
    bool afterOrder = false;   // only once the civilians have been ordered killed
};
std::span<const Level> Levels();
// The level that goes by this name in the engine; null for one that is not the game's.
const Level* LevelOf(std::string_view world);

// A list of levels as somebody wrote it down, split at the commas. A name may be the one in the
// menus or the one in the files; capitals, spaces and punctuation do not matter, and a name with
// a comma of its own ("Buy Cheap, Buy Twice") is put together again.
struct Listed {
    std::vector<std::string> codes;
    std::vector<std::string> others;  // no level of the game's: a mod's perhaps, by its file name
};
Listed ReadLevels(const std::vector<std::string>& entries);

enum class Source {
    Nobody,   // no random fire here, not from the game's own action either
    Game,     // as the game has it, and nothing is added
    Added,    // the game has none: NeoAI's
};
struct Rule {
    Source source = Source::Nobody;
    bool afterOrder = false;
};
Rule RuleOf(std::string_view world, const Listed& listed);

// Whether the game's own action comes with this archetype...
bool HasGamesOwn(std::string_view archetype);
// ...and whether one of it may do it where it is added: not a VIP, a bomber, a coward, a
// hanger-on who will not fight, a hostage, or one who lies low or passes for somebody else.
bool MayBeOne(std::string_view archetype);

// Whether this one does it at all, and how long there is between their bursts as a rule, s.
bool DrawIsOne(Skill skill, std::uint64_t seed);
float DrawHabit(std::uint64_t seed);
// Until the first burst; from one to the next; and how long one lasts, s.
float DrawFirst(float habit, std::uint64_t seed);
float DrawPause(float habit, std::uint64_t seed);
float DrawBurst(std::uint64_t seed);

// Where to, from the middle of somebody at `from`: a few metres off in any direction, at that
// same height, but not past one of `known`, the friends and civilians they know to be there.
// Nothing when this direction will not do: another is drawn with another seed.
std::optional<Vec3> DrawPlace(const Vec3& from, const std::vector<Vec3>& known, std::uint64_t seed);

// What there is to be said against it now, the first of these that holds.
enum class Against {
    Nothing,
    NoOrder,    // the civilians have not been ordered killed
    Unfit,      // down, given up, hiding, stunned, running away, with a hostage
    OnGuard,    // no longer unaware
    Knows,      // of somebody who matters, or was frightened just now
    Busy,       // at something, whoever's doing it is
    Moving,
    Unarmed,    // no loaded gun in hand
};
constexpr int kAgainst = 8;
const char* AgainstName(Against against);
struct Moment {
    bool allowed = true;  // by the level, and the order if it takes one
    bool fit = true;
    bool unaware = true;
    bool knows = false;
    bool busy = false;
    bool moving = false;
    bool armed = true;
};
Against WhatIsAgainst(const Moment& moment);

}  // namespace neoai::aimless
