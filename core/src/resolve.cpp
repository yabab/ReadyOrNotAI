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

std::size_t Level(Difficulty difficulty) {
    return static_cast<std::size_t>(std::clamp(static_cast<int>(difficulty), 0, 2));
}

float LogOdds(float chance) {
    const float p = Clamp(chance, 0.001f, 0.999f);
    return std::log(p / (1.0f - p));
}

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
        case Defiance::Fake: return "fake";
        case Defiance::Grab: return "grab";
    }
    return "yield";
}

const char* FromName(From from) {
    switch (from) {
        case From::Front: return "in front";
        case From::Side: return "to the side";
        case From::Behind: return "behind";
    }
    return "in front";
}

const char* UnseenName(Unseen unseen) {
    switch (unseen) {
        case Unseen::Hide: return "hide";
        case Unseen::Retreat: return "retreat";
        case Unseen::Stay: return "stay";
        case Unseen::Cover: return "cover the way in";
    }
    return "stay";
}

From FromOf(float degreesOffView) {
    const auto& r = GetTuning().resolve;
    if (degreesOffView > r.behindDegrees) return From::Behind;
    return degreesOffView > r.sideDegrees ? From::Side : From::Front;
}

From Worse(From a, From b) { return static_cast<int>(a) > static_cast<int>(b) ? a : b; }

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

void SetCharacter(DrawInput& input, const Traits& traits) {
    input.standsFirm = traits.standsFirm;
    input.refusing = RowOf(traits.faction).refusing;
    input.fakes = RowOf(traits.faction).fakes;
    input.grabs = RowOf(traits.faction).grabs;
    input.playsDead = RowOf(traits.faction).playsDead;
    input.drugged = traits.drugged;
}

float GiveUpChance(const DrawInput& input) {
    const auto& r = GetTuning().resolve;
    const std::size_t level = Level(input.difficulty);

    float firm = Clamp01(input.standsFirm);
    if (input.drugged) firm += (1.0f - firm) * GetTuning().drugged.deaf;  // half of it does not get through
    float odds = LogOdds(1.0f - Clamp01(firm * r.firm[level]));

    // Shifts, not factors, so that will still tells when everything is against them.
    if (input.from == From::Behind) odds += r.behind;
    if (input.from == From::Side) odds += r.side;
    odds += r.stress * Clamp01(input.stress);
    odds += r.lostMorale * (1.0f - Clamp01(input.morale));
    odds += r.perOfficer * static_cast<float>(std::clamp(input.officers - 1, 0, 3));
    odds -= r.perFriend * static_cast<float>(std::clamp(input.friends, 0, 3));
    if (!input.armed && !input.concealed) odds += r.unarmed;  // the gun up their shirt is one they know of
    odds += r.toldAgain[level] * static_cast<float>(std::clamp(input.refused, 0, 16));
    if (input.negotiator) odds += r.negotiator;
    // The strongest of them: a beanbag on top of a flash adds nothing.
    odds += std::max({input.lessLethal ? r.lessLethal : 0.0f, r.stunned * Clamp01(input.stunned),
                      r.blast * Clamp01(input.blast)});
    if (!input.told) odds -= r.notTold;
    const float chance = 1.0f / (1.0f + std::exp(-odds));
    return Clamp(chance, r.leastChance, std::max(r.leastChance, r.mostChance));
}

float RecoverSeconds(Skill skill, std::uint64_t seed) {
    const auto& s = GetTuning().stun;
    const float jitter = Clamp01(s.recoverJitter) * (2.0f * detail::Uniform(seed, 17) - 1.0f);
    return std::max(s.recoverSeconds[detail::Index(skill)], 0.0f) * (1.0f + jitter);
}

float Daze(float sinceOver, float recoverSeconds) {
    if (sinceOver <= 0) return 1;
    return recoverSeconds > 0 ? Clamp01(1.0f - sinceOver / recoverSeconds) : 0.0f;
}

float BlastFelt(float cm) {
    const auto& s = GetTuning().stun;
    if (cm <= s.blastNearCm) return 1;
    return s.blastFarCm > s.blastNearCm ? Clamp01((s.blastFarCm - cm) / (s.blastFarCm - s.blastNearCm)) : 0.0f;
}

Stand Confront(const DrawInput& input, std::uint64_t seed) {
    if (detail::Uniform(seed, 11) < GiveUpChance(input)) return {};
    return Respond(input, seed);
}

Stand Respond(const DrawInput& input, std::uint64_t seed) {
    const auto& r = GetTuning().resolve;
    const std::size_t level = Level(input.difficulty);
    const float seconds = r.holdSeconds[level];
    // Blind and deaf, few have it in them to turn on anybody, or to think of a trick.
    const float wits = 1.0f - (1.0f - Clamp01(r.stunnedFight)) * Clamp01(std::max(input.stunned, input.blast));
    if (input.canFake && detail::Uniform(seed, 13) * 100.0f < input.fakes * r.fake[level] * wits) {
        return {Defiance::Fake, seconds};
    }
    if (input.canGrab && detail::Uniform(seed, 14) * 100.0f < input.grabs * r.grab[level] * wits) {
        return {Defiance::Grab, seconds};
    }
    std::array<float, 3> share = input.refusing;
    if (input.drugged) {
        // Too far gone to think of getting away.
        const float kept = Clamp01(GetTuning().drugged.backsAway);
        share[2] += share[1] * (1.0f - kept);
        share[1] *= kept;
    }
    // On the softer difficulties fewer of them turn on you: those freeze instead.
    const float fight = Clamp01(r.fight[level]) * wits;
    share[0] += share[2] * (1.0f - fight);
    share[2] *= fight;
    if (!input.canRetreat || input.from == From::Behind) share[1] = 0;  // nowhere to go, or someone in the way
    if (!input.armed && !input.concealed) share[2] = 0;
    const float total = share[0] + share[1] + share[2];
    const float draw = detail::Uniform(seed, 12) * total;
    Defiance what = Defiance::Stall;
    if (total > 0) {
        if (draw >= share[0] + share[1]) what = Defiance::Fight;
        else if (draw >= share[0]) what = Defiance::Retreat;
    }
    return {what, seconds};
}

float PlayDeadChance(const DrawInput& input, float cmOff) {
    const auto& r = GetTuning().resolve;
    if (cmOff < r.feignCm) return 0;
    return Clamp01(input.playsDead / 100.0f * r.feign[Level(input.difficulty)]);
}

bool PlaysDead(const DrawInput& input, float cmOff, std::uint64_t seed) {
    return detail::Uniform(seed, 16) < PlayDeadChance(input, cmOff);
}

bool LiesInWait(std::uint64_t seed) { return detail::Uniform(seed, 15) < GetTuning().resolve.lurk; }

Unseen Overlooked(DrawInput input, std::uint64_t seed) {
    // Nobody has them: there is no side to be taken from, and nobody to fool or to bargain with.
    input.from = From::Front;
    input.officers = 1;
    input.canFake = input.canGrab = false;
    switch (Confront(input, seed).what) {
        case Defiance::Yield: return Unseen::Hide;
        case Defiance::Retreat: return Unseen::Retreat;
        // One who passes for a civilian goes on doing so: a gun out would give them away.
        case Defiance::Fight: return input.armed ? Unseen::Cover : Unseen::Stay;
        default: return Unseen::Stay;
    }
}

}  // namespace neoai
