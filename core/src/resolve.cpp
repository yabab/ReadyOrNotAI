// How hard a suspect is to talk down (neoai/resolve.h).
#include "neoai/resolve.h"

#include <algorithm>
#include <cctype>
#include <string>

#include "math.h"
#include "neoai/tuning.h"

namespace neoai {
namespace {

using detail::Clamp;
using detail::Clamp01;

// Standard and Hard have numbers of their own; Casual has none.
std::size_t Level(Difficulty difficulty) { return difficulty == Difficulty::Hard ? 1 : 0; }

}  // namespace

const char* DifficultyName(Difficulty difficulty) {
    switch (difficulty) {
        case Difficulty::Casual: return "casual";
        case Difficulty::Standard: return "standard";
        case Difficulty::Hard: return "hard";
    }
    return "standard";
}

const char* DefianceName(Defiance defiance) {
    switch (defiance) {
        case Defiance::Yield: return "yield";
        case Defiance::Stall: return "stall";
        case Defiance::Retreat: return "retreat";
        case Defiance::Fight: return "fight";
    }
    return "yield";
}

Difficulty DifficultyFromTag(std::string_view tag, bool* known) {
    // The last part of the tag says which: Difficulty.Standard.Casual, Difficulty.Standard,
    // Difficulty.Standard.Hard. "Easy" is what the game's older settings call Casual.
    const std::size_t dot = tag.rfind('.');
    std::string last(dot == std::string_view::npos ? tag : tag.substr(dot + 1));
    std::transform(last.begin(), last.end(), last.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (known) *known = true;
    if (last == "casual" || last == "easy") return Difficulty::Casual;
    if (last == "hard") return Difficulty::Hard;
    if (known) *known = last == "standard";
    return Difficulty::Standard;
}

float SurprisePenalty(Difficulty difficulty) {
    if (difficulty == Difficulty::Casual) return 0;
    return GetTuning().resolve.surprisePenalty[Level(difficulty)];
}

float DefianceChance(const DefianceInput& input) {
    if (input.difficulty == Difficulty::Casual) return 0;
    const auto& r = GetTuning().resolve;
    const std::size_t level = Level(input.difficulty);

    float chance = r.standFirm[level];
    // Caught out, hurt or shaken, anyone folds more readily; with friends about, less.
    chance *= 1.0f - r.surpriseLoss * Clamp01(input.surprise);
    if (input.behind) chance *= r.behindKeeps;
    chance *= 1.0f - r.woundLoss * (1.0f - Clamp01(input.health));
    chance *= 1.0f - r.moraleLoss * (1.0f - Clamp01(input.morale));
    if (!input.armed) chance *= r.unarmedKeeps;
    chance += r.perFriend * static_cast<float>(std::clamp(input.friends, 0, 3));
    chance -= r.perOfficer * static_cast<float>(std::clamp(input.officers - 1, 0, 3));
    // Every time they have already stood firm wears them down: telling them again works.
    for (int i = 0; i < std::min(input.stood, 16); ++i) chance *= r.again[level];
    return Clamp(chance, 0, 0.95f);
}

Stand Confront(const DefianceInput& input, std::uint64_t seed) {
    // A draw of its own for each time: one who gave in once may not the next, and back.
    const std::uint64_t stream = static_cast<std::uint64_t>(std::max(input.stood, 0)) * 2;
    if (detail::Uniform(seed, 11 + stream) >= DefianceChance(input)) return {};
    return Respond(input, seed);
}

Stand Respond(const DefianceInput& input, std::uint64_t seed) {
    const std::uint64_t stream = static_cast<std::uint64_t>(std::max(input.stood, 0)) * 2;
    const auto& r = GetTuning().resolve;
    const std::size_t level = Level(input.difficulty);
    std::array<float, 3> share = input.difficulty == Difficulty::Hard ? r.hardChoice : r.standardChoice;
    if (!input.canRetreat || input.behind) share[1] = 0;  // nowhere to go, or someone in the way
    if (!input.armed) share[2] = 0;
    const float total = share[0] + share[1] + share[2];
    float draw = detail::Uniform(seed, 12 + stream) * total;
    Defiance what = Defiance::Stall;
    if (total > 0) {
        if (draw >= share[0] + share[1]) what = Defiance::Fight;
        else if (draw >= share[0]) what = Defiance::Retreat;
    }
    return {what, r.holdSeconds[level]};
}

}  // namespace neoai
