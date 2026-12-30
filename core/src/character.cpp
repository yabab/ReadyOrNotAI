// Who a character is: factions, skill levels and what is drawn for each of them
// (neoai/character.h).
#include "neoai/character.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <span>

#include "math.h"

namespace neoai {
namespace {

using detail::Clamp;
using detail::Clamp01;
using detail::Uniform;

// Independent draws from one character's seed.
constexpr std::uint64_t kSkill = 201, kDrugs = 203, kWill = 205, kFirm = 207, kCaught = 209, kAimError = 211,
                        kTrail = 213, kSwing = 215, kBuild = 217, kKeep = 219, kRaise = 221, kReach = 223,
                        kSuppressed = 225, kWearsOff = 227, kFall = 229, kShrug = 231, kCharge = 233, kBlind = 235,
                        kAdjust = 237;

bool Same(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
               return std::tolower(x) == std::tolower(y);
           });
}
bool OneOf(std::string_view row, std::initializer_list<std::string_view> names) {
    return std::any_of(names.begin(), names.end(), [&](std::string_view name) { return Same(row, name); });
}

// The index drawn with these chances, -1 if there are none.
int Draw(std::span<const float> chances, float draw) {
    float total = 0;
    for (const float chance : chances) total += std::max(chance, 0.0f);
    if (!(total > 0)) return -1;
    float left = draw * total;
    int last = -1;
    for (std::size_t i = 0; i < chances.size(); ++i) {
        if (!(chances[i] > 0)) continue;
        last = static_cast<int>(i);
        if (left < chances[i]) return last;
        left -= chances[i];
    }
    return last;
}

// One number per level is the middle of a range; each character has their own place in it.
float Vary(float middle, std::uint64_t seed, std::uint64_t stream) {
    return middle * (1.0f + GetTuning().traits.spread * (2.0f * Uniform(seed, stream) - 1.0f));
}
float Between(float low, float high, float draw) { return low + (high - low) * draw; }

}  // namespace

const char* FactionName(Faction faction) {
    constexpr const char* kNames[kFactions] = {
        "unlisted",  "no faction", "meth addicts", "young adults", "cultists",
        "eco terrorists", "street thugs", "biker gang", "mobsters", "pirates",
        "cartel", "foreign terrorists", "private security", "military veterans", "MLO"};
    const int index = static_cast<int>(faction);
    return index >= 0 && index < kFactions ? kNames[index] : kNames[0];
}

Faction FactionOf(std::string_view table, std::string_view row) {
    constexpr std::string_view kPrefix = "AIDataTable_";
    std::string_view level = table;
    for (std::size_t at = 0; at + kPrefix.size() <= table.size(); ++at) {
        if (Same(table.substr(at, kPrefix.size()), kPrefix)) level = table.substr(at + kPrefix.size());
    }
    auto on = [&](std::string_view name) { return Same(level, name); };

    // Levels with more than one.
    if (on("Meth")) return Same(row, "sp_m_meth_rebelsreject") ? Faction::Bikers : Faction::Meth;
    if (on("Beachfront")) return Same(row, "sp_m_importer_guard") ? Faction::Cartel : Faction::Young;
    if (on("Importer")) return Same(row, "sp_m_jackadams") ? Faction::Veterans : Faction::Cartel;
    if (on("Agency")) return Same(row, "sp_agency_brixley") ? Faction::Veterans : Faction::Security;
    if (on("Farm")) return Same(row, "sp_f_raskin_rif") ? Faction::Veterans : Faction::Cultists;
    if (on("Meth_Apartments")) return OneOf(row, {"sp_m_junkie", "sp_f_junkie"}) ? Faction::Meth : Faction::Thugs;
    if (on("Bank")) return Same(row, "sp_m_bankrobber_professional") ? Faction::Mlo : Faction::Thugs;
    if (on("Island")) {
        return OneOf(row, {"sp_m_ganger", "sp_m_ganger_cowardly", "sp_m_ganger_sneaky"}) ? Faction::Pirates
                                                                                         : Faction::Mlo;
    }
    if (on("Valley")) return Same(row, "cv_m_valley_amos") ? Faction::None : Faction::Security;
    if (on("Boat")) return Same(row, "sp_m_oligarch") ? Faction::None : Faction::Security;

    struct Whole {
        std::string_view level;
        Faction faction;
    };
    constexpr Whole kWhole[] = {
        {"Dorms", Faction::Meth},          {"Campus", Faction::Young},       {"Lawmaker", Faction::Eco},
        {"Rig", Faction::Eco},             {"Gas", Faction::Thugs},          {"Streamer", Faction::Thugs},
        {"Lantern", Faction::Thugs},       {"Throttle", Faction::Bikers},    {"Dealer", Faction::Mobsters},
        {"Port", Faction::Mobsters},       {"WetMarket", Faction::Mobsters}, {"Pier", Faction::Pirates},
        {"Coyote", Faction::Cartel},       {"Narcos", Faction::Cartel},      {"FastFood", Faction::Cartel},
        {"Club", Faction::Terrorists},     {"Hospital", Faction::Terrorists}, {"Datacenter", Faction::Security},
        {"Ridgeline", Faction::Veterans},  {"Penthouse", Faction::Veterans}, {"Hotel", Faction::Veterans},
        {"Tower", Faction::Mlo},
    };
    for (const Whole& whole : kWhole) {
        if (on(whole.level)) return whole.faction;
    }
    return Faction::Unlisted;
}

const char* SkillName(Skill skill) {
    constexpr const char* kNames[] = {"untrained", "amateur", "trained", "professional", "elite"};
    return kNames[detail::Index(skill)];
}

const char* WillName(Will will) {
    constexpr const char* kNames[] = {"very low", "low", "medium", "high", "fanatical"};
    return kNames[std::clamp(static_cast<int>(will), 0, 4)];
}

const Tuning::FactionRow& RowOf(Faction faction) {
    const auto& f = GetTuning().factions;
    switch (faction) {
        case Faction::None: return f.none;
        case Faction::Meth: return f.meth;
        case Faction::Young: return f.young;
        case Faction::Cultists: return f.cultists;
        case Faction::Eco: return f.eco;
        case Faction::Thugs: return f.thugs;
        case Faction::Bikers: return f.bikers;
        case Faction::Mobsters: return f.mobsters;
        case Faction::Pirates: return f.pirates;
        case Faction::Cartel: return f.cartel;
        case Faction::Terrorists: return f.terrorists;
        case Faction::Security: return f.security;
        case Faction::Veterans: return f.veterans;
        case Faction::Mlo: return f.mlo;
        default: return f.unlisted;
    }
}

Skill DrawSkill(const PerSkill& chances, std::uint64_t seed, Skill otherwise) {
    const int index = Draw(chances, Uniform(seed, kSkill));
    return index < 0 ? otherwise : static_cast<Skill>(index);
}

Skill DrawSkill(Faction faction, std::uint64_t seed) { return DrawSkill(RowOf(faction).skill, seed); }

Skill DrawOfficerSkill(std::uint64_t seed) {
    return DrawSkill(GetTuning().factions.officers, seed, Skill::Professional);
}

const char* MoodName(Mood mood) {
    constexpr const char* kNames[] = {"content", "anxious", "stressed", "crisis"};
    return kNames[std::clamp(static_cast<int>(mood), 0, 3)];
}

Mood MoodOf(float rosterStress) {
    // Where the game's roster screen draws the lines (BP_RosterSelectionFunctionLibrary).
    if (!(rosterStress >= 0.2f)) return Mood::Content;
    if (rosterStress < 0.5f) return Mood::Anxious;
    return rosterStress < 0.75f ? Mood::Stressed : Mood::Crisis;
}

Skill OfficerSkill(Mood mood) {
    switch (mood) {
        case Mood::Content: return Skill::Elite;
        case Mood::Anxious: return Skill::Professional;
        default: return Skill::Trained;
    }
}

Composure ComposureOf(Skill skill) {
    const auto& s = GetTuning().suppression;
    const std::size_t i = detail::Index(skill);
    return {s.radius[i], s.build[i], s.halfLifeSeconds[i]};
}

Traits DrawTraits(Faction faction, Skill skill, std::uint64_t seed) {
    const Tuning& t = GetTuning();
    const Tuning::FactionRow& row = RowOf(faction);
    const std::size_t i = detail::Index(skill);

    Traits out;
    out.faction = faction;
    out.skill = skill;
    out.drugged = Uniform(seed, kDrugs) * 100.0f < row.drugged;
    const int will = Draw(row.will, Uniform(seed, kWill));
    out.will = will < 0 ? Will::Medium : static_cast<Will>(will);
    const std::size_t w = static_cast<std::size_t>(out.will);
    out.standsFirm = Clamp01(Between(t.resolve.firmLow[w], t.resolve.firmHigh[w], Uniform(seed, kFirm)));
    out.caughtOut = Clamp01(Between(t.resolve.caughtLow[w], t.resolve.caughtHigh[w], Uniform(seed, kCaught)));

    out.aimError = Between(t.accuracy.aimErrorLow[i], t.accuracy.aimErrorHigh[i], Uniform(seed, kAimError));
    // No share goes above all of it.
    out.trail = std::min(Vary(t.accuracy.trail[i], seed, kTrail), std::max(t.accuracy.trail[i], 1.0f));
    out.keep = Clamp01(Vary(t.aim.keep[i], seed, kKeep));
    out.swing = Vary(t.accuracy.swing[i], seed, kSwing);
    out.buildSeconds = Vary(t.aim.buildSeconds[i], seed, kBuild);
    out.raiseSeconds = Vary(t.reaction.raiseSeconds[i], seed, kRaise);
    out.adjustSeconds = Vary(t.peek.adjustSeconds[i], seed, kAdjust);
    const Composure middle = ComposureOf(skill);
    out.composure = {Vary(middle.reachCm, seed, kReach), Vary(middle.build, seed, kSuppressed),
                     Vary(middle.halfLife, seed, kWearsOff)};
    return out;
}

FriendFalls ReactToFall(Faction faction, std::uint64_t seed) {
    const int index = Draw(RowOf(faction).friendFalls, Uniform(seed, kFall));
    return index < 0 ? FriendFalls::LosesHeart : static_cast<FriendFalls>(index);
}

float ApplyFall(float morale, MoraleEvent event, const Traits& traits, std::uint64_t seed) {
    switch (ReactToFall(traits.faction, seed)) {
        case FriendFalls::Unmoved: return Clamp01(morale);
        case FriendFalls::Rallies: return Clamp01(Clamp01(morale) + GetTuning().resolve.rally);
        default: return ApplyMorale(morale, event, traits.skill);
    }
}

bool ShrugsOff(const Traits& traits, float sinceLast, std::uint64_t seed) {
    const auto& d = GetTuning().drugged;
    if (!traits.drugged || (sinceLast >= 0 && sinceLast < d.shrugSeconds)) return false;
    return Uniform(seed, kShrug) < d.shrug;
}

bool Charges(const Traits& traits, std::uint64_t seed) {
    return traits.drugged && Uniform(seed, kCharge) < GetTuning().drugged.rush;
}

bool ShootsBlind(const Traits& traits, std::uint64_t seed) {
    return traits.drugged && Uniform(seed, kBlind) < GetTuning().drugged.blindFire;
}

float AimStress(const Traits& traits, float stress) {
    return traits.drugged ? std::max(Clamp01(stress), GetTuning().drugged.aimStress) : Clamp01(stress);
}

}  // namespace neoai
