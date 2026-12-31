#include "neoai/aimless.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>

#include "neoai/names.h"
#include "neoai/tuning.h"

namespace neoai::aimless {
namespace {

// The game's levels (Blueprints\Data\LevelData\LD_*). Whose table has the active shooter, and what
// the order on the yacht is, scripts\research\random_fire.py checks against the game's files.
constexpr Level kLevels[] = {
    {"Thank You, Come Again", "Gas"},
    {"23 Megabytes a Second", "Streamer"},
    {"Twisted Nerve", "Meth"},
    {"The Spider", "Agency"},
    {"A Lethal Obsession", "Ridgeline"},
    {"Ides of March", "Penthouse"},
    {"Sinuous Trail", "DataCenter"},
    {"Ends of the Earth", "Beachfront"},
    {"Greased Palms", "Importer"},
    {"Valley of the Dolls", "Valley"},
    {"Elephant", "Campus", true},
    {"Rust Belt", "Coyote"},
    {"Sins of the Father", "Sins"},
    {"Neon Tomb", "Club"},
    {"Buy Cheap, Buy Twice", "Dealer"},
    {"Carriers of the Vine", "Farm"},
    {"Relapse", "Hospital"},
    {"Hide and Seek", "Port"},
    {"Dorms", "Dorms"},
    {"Narcos", "Narcos"},
    {"Lawmaker", "Lawmaker"},
    {"Mirage at Sea", "Boat", false, true},
    {"Leviathan", "Rig"},
    {"3 Letter Triad", "Island"},
    {"Hunger Strike", "FastFood"},
    {"Stolen Valor", "Meth_Apartments"},
    {"All Gods Burn", "Bank"},
    {"No Good Deed", "Pier", true},
    {"A New America", "Tower"},
    {"No Reservations", "Lantern"},
    {"Overdrive", "Throttle", true},
    {"Exodus", "WetMarket"},
};

constexpr std::size_t kMostCommas = 2;  // in one level's name, with some to spare
constexpr float kDegrees = 57.29578f;

float Share(std::uint64_t seed, std::uint64_t what) {
    return static_cast<float>(MixSeed(seed, what) >> 40) / static_cast<float>(1ull << 24);
}

float Between(float least, float most, float share) {
    return least + (std::max(most, least) - least) * share;
}

// Letters and digits only, all small.
std::string Key(std::string_view text) {
    std::string key;
    for (const char c : text) {
        if (std::isalnum(static_cast<unsigned char>(c))) key += names::Lower(c);
    }
    return key;
}

// A level's file name without what they all begin with.
std::string_view Bare(std::string_view world) { return names::Starts(world, "RoN_") ? world.substr(4) : world; }

// Whether the level called `world` goes by `key`: "RoN_Meth_Apartments_Core" goes by "meth" and by
// "methapartments", and "RoN_Boathouse" does not go by "boat".
bool GoesBy(std::string_view world, std::string_view key) {
    if (key.empty()) return false;
    std::string so_far;
    for (std::string_view rest = Bare(world); !rest.empty();) {
        const std::size_t end = rest.find('_');
        so_far += Key(rest.substr(0, end));
        if (so_far == key) return true;
        if (end == std::string_view::npos || so_far.size() > key.size()) return false;
        rest.remove_prefix(end + 1);
    }
    return false;
}

}  // namespace

std::span<const Level> Levels() { return kLevels; }

const Level* LevelOf(std::string_view world) {
    const Level* best = nullptr;
    std::size_t longest = 0;
    for (const Level& level : kLevels) {
        const std::string key = Key(level.code);
        if (key.size() <= longest || !GoesBy(world, key)) continue;
        best = &level;
        longest = key.size();
    }
    return best;
}

Listed ReadLevels(const std::vector<std::string>& entries) {
    Listed listed;
    for (std::size_t at = 0; at < entries.size();) {
        std::size_t used = 0;
        const Level* found = nullptr;
        for (std::size_t count = std::min(kMostCommas + 1, entries.size() - at); count > 0 && !found; --count) {
            std::string written;
            for (std::size_t i = 0; i < count; ++i) written += entries[at + i] + " ";
            const std::string key = Key(written), code = Key(Bare(written));
            const auto level = std::find_if(std::begin(kLevels), std::end(kLevels), [&](const Level& l) {
                return Key(l.name) == key || (count == 1 && Key(l.code) == code);
            });
            if (level == std::end(kLevels)) continue;
            found = level;
            used = count;
        }
        if (!found) {  // the whole of a file name, perhaps
            if (names::Starts(entries[at], "RoN_")) found = LevelOf(entries[at]);
            used = 1;
        }
        if (!found && Key(entries[at]) == "none") {
            ++at;
            continue;
        }
        auto& list = found ? listed.codes : listed.others;
        const std::string entry = found ? found->code : entries[at];
        if (!Key(entry).empty() && std::find(list.begin(), list.end(), entry) == list.end()) list.push_back(entry);
        at += used;
    }
    return listed;
}

Rule RuleOf(std::string_view world, const Listed& listed) {
    if (const Level* level = LevelOf(world)) {
        const bool here = std::any_of(listed.codes.begin(), listed.codes.end(),
                                      [&](const std::string& code) { return names::Is(code, level->code); });
        if (!here) return {};
        return {level->gamesOwn ? Source::Game : Source::Added, level->afterOrder};
    }
    const bool here = std::any_of(listed.others.begin(), listed.others.end(),
                                  [&](const std::string& other) { return GoesBy(world, Key(Bare(other))); });
    return {here ? Source::Added : Source::Nobody, false};
}

bool HasGamesOwn(std::string_view archetype) { return names::Is(archetype, "Suspect_ActiveShooter"); }

bool MayBeOne(std::string_view archetype) {
    if (archetype.empty() || HasGamesOwn(archetype)) return false;
    for (const char* never : {"VIP", "Bomber", "Cowardly", "Noncompliant", "Hostage", "Prisoner", "Disguised", "Sneaky",
                              "Training", "Civilian"}) {
        if (names::Has(archetype, never)) return false;
    }
    return true;
}

bool DrawIsOne(Skill skill, std::uint64_t seed) {
    return Share(seed, 0x646f6573ull) < GetTuning().randomFire.chance[static_cast<std::size_t>(skill)];
}

float DrawHabit(std::uint64_t seed) {
    const auto& t = GetTuning().randomFire;
    return Between(t.pauseLeast, t.pauseMost, Share(seed, 0x6861626974ull));
}

float DrawFirst(float habit, std::uint64_t seed) { return habit * Share(seed, 0x6669727374ull); }

float DrawPause(float habit, std::uint64_t seed) {
    const float spread = GetTuning().randomFire.pauseSpread;
    return habit * Between(1.0f - spread, 1.0f + spread, Share(seed, 0x7061757365ull));
}

float DrawBurst(std::uint64_t seed) {
    const auto& t = GetTuning().randomFire;
    return Between(t.burstLeast, t.burstMost, Share(seed, 0x6275727374ull));
}

std::optional<Vec3> DrawPlace(const Vec3& from, const std::vector<Vec3>& known, std::uint64_t seed) {
    const auto& t = GetTuning().randomFire;
    const float turn = Share(seed, 0x7475726eull) * 360.0f / kDegrees;
    const float x = std::cos(turn), y = std::sin(turn);
    for (const Vec3& one : known) {
        const float dx = one.x - from.x, dy = one.y - from.y;
        const float off = std::hypot(dx, dy);
        const float ahead = dx * x + dy * y;
        if (off < 1.0f) return std::nullopt;
        // Beside or behind the gun nobody is in its way, however near.
        if (ahead <= 0) continue;
        const float aside = std::fabs(dx * y - dy * x);
        if (aside < t.spareCm || std::atan2(aside, ahead) * kDegrees < t.spareDegrees) return std::nullopt;
    }
    const float reach = Between(t.reachLeastCm, t.reachMostCm, Share(seed, 0x7265616368ull));
    return Vec3{from.x + x * reach, from.y + y * reach, from.z};
}

const char* AgainstName(Against against) {
    switch (against) {
        case Against::Nothing: return "nothing";
        case Against::NoOrder: return "not ordered yet, or not here";
        case Against::Unfit: return "down, given up, hiding, stunned or fleeing";
        case Against::OnGuard: return "on their guard";
        case Against::Knows: return "know of somebody, or were just frightened";
        case Against::Busy: return "busy";
        case Against::Moving: return "on the move";
        case Against::Unarmed: return "no loaded gun in hand";
    }
    return "?";
}

Against WhatIsAgainst(const Moment& m) {
    if (!m.allowed) return Against::NoOrder;
    if (!m.fit) return Against::Unfit;
    if (!m.unaware) return Against::OnGuard;
    if (m.knows) return Against::Knows;
    if (m.busy) return Against::Busy;
    if (m.moving) return Against::Moving;
    if (!m.armed) return Against::Unarmed;
    return Against::Nothing;
}

}  // namespace neoai::aimless
