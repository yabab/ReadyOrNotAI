// Suspects who fire at random round them: on which levels, who, how often and where to.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

#include "harness.h"
#include "neoai/aimless.h"
#include "neoai/names.h"
#include "neoai/tuning.h"

using namespace neoai;
using namespace neoai::aimless;

namespace {

std::vector<std::string> Split(const std::string& line) {
    std::vector<std::string> out;
    std::stringstream in(line);
    for (std::string item; std::getline(in, item, ',');) {
        const auto first = item.find_first_not_of(' ');
        if (first != std::string::npos) out.push_back(item.substr(first, item.find_last_not_of(" \r") - first + 1));
    }
    return out;
}

// The list as it ships.
Listed Shipped() {
    std::ifstream file(NEOAI_INI);
    bool here = false;
    for (std::string line; std::getline(file, line);) {
        if (!line.empty() && line.front() == '[') here = line.rfind("[RandomFire]", 0) == 0;
        if (here && line.rfind("Levels=", 0) == 0) return ReadLevels(Split(line.substr(7)));
    }
    return {};
}

std::string WorldOf(const std::string& code) { return "RoN_" + code + "_BarricadedSuspects_Core"; }
Source On(const std::string& code, const Listed& listed) { return RuleOf(WorldOf(code), listed).source; }

float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

}  // namespace

TEST(aimless, six_levels_and_no_other_have_it_as_shipped) {
    const Listed shipped = Shipped();
    CHECK_OP(shipped.codes.size(), ==, std::size_t{6});
    CHECK(shipped.others.empty());
    const std::set<std::string> games{"Campus", "Pier"}, added{"Club", "Hospital", "Lantern", "Boat"};
    for (const Level& level : Levels()) {
        const Rule rule = RuleOf(WorldOf(level.code), shipped);
        const Source wanted = games.contains(level.code)   ? Source::Game
                              : added.contains(level.code) ? Source::Added
                                                           : Source::Nobody;
        CHECK(rule.source == wanted);
        CHECK(rule.afterOrder == (std::string(level.code) == "Boat"));
    }
    CHECK(On("Throttle", shipped) == Source::Nobody);
    CHECK(On("Station", shipped) == Source::Nobody);
}

TEST(aimless, only_the_yacht_waits_for_the_order) {
    int waiting = 0;
    for (const Level& level : Levels()) waiting += level.afterOrder;
    CHECK_OP(waiting, ==, 1);
    CHECK(LevelOf("RoN_Boat_BarricadedSuspects_Core") && LevelOf("RoN_Boat_BarricadedSuspects_Core")->afterOrder);
    CHECK(LevelOf("RoN_Boat_Core") && LevelOf("RoN_Boat_Core")->afterOrder);
}

TEST(aimless, a_level_is_known_by_its_file_whatever_the_capitals) {
    CHECK(LevelOf("RON_Throttle_BarricadedSuspects_Core") && names::Is(LevelOf("RON_Throttle_Core")->name, "Overdrive"));
    CHECK(LevelOf("Ron_Agency_BarricadedSuspects_Core") && names::Is(LevelOf("Ron_Agency_Core")->name, "The Spider"));
    CHECK(LevelOf("ron_datacenter_core") && names::Is(LevelOf("ron_datacenter_core")->name, "Sinuous Trail"));
    // One level's file name begins with another's.
    CHECK(names::Is(LevelOf("RoN_Meth_BarricadedSuspects_Core")->name, "Twisted Nerve"));
    CHECK(names::Is(LevelOf("RoN_Meth_Apartments_BarricadedSuspects_Core")->name, "Stolen Valor"));
    CHECK(!LevelOf("RoN_Boathouse_Core"));
    CHECK(!LevelOf("RoN_Station_Core"));
    CHECK(!LevelOf(""));
}

TEST(aimless, levels_may_be_written_as_the_menus_or_the_files_have_them) {
    const Listed listed = ReadLevels({"ELEPHANT", "no good deed", "Club", "RoN_Hospital", "RoN_Lantern_BarricadedSuspects_Core",
                                      "Mirage At Sea", "elephant"});
    CHECK(listed.others.empty());
    CHECK((listed.codes == std::vector<std::string>{"Campus", "Pier", "Club", "Hospital", "Lantern", "Boat"}));
    CHECK(ReadLevels({}).codes.empty());
    CHECK(ReadLevels({"", " ", "?", "None"}).codes.empty() && ReadLevels({"", " ", "?", "None"}).others.empty());
}

TEST(aimless, every_level_can_be_listed_by_either_name) {
    for (const Level& level : Levels()) {
        const Listed byName = ReadLevels(Split(level.name)), byCode = ReadLevels({level.code});
        CHECK((byName.codes == std::vector<std::string>{level.code}));
        CHECK((byCode.codes == std::vector<std::string>{level.code}));
        CHECK(byName.others.empty() && byCode.others.empty());
        CHECK(On(level.code, byName) != Source::Nobody);
    }
}

TEST(aimless, a_name_with_a_comma_is_put_together_among_others) {
    const Listed listed = ReadLevels(Split("Dorms, Buy Cheap, Buy Twice, Thank You, Come Again, Relapse"));
    CHECK(listed.others.empty());
    CHECK((listed.codes == std::vector<std::string>{"Dorms", "Dealer", "Gas", "Hospital"}));
}

TEST(aimless, a_name_that_is_no_level_is_said_and_may_be_a_mods) {
    const Listed listed = ReadLevels({"Elephnt", "MyMall", "RoN_Old_Mill"});
    CHECK(listed.codes.empty());
    CHECK_OP(listed.others.size(), ==, std::size_t{3});
    CHECK(RuleOf("RoN_MyMall_Core", listed).source == Source::Added);
    CHECK(RuleOf("RoN_Old_Mill_BarricadedSuspects_Core", listed).source == Source::Added);
    CHECK(RuleOf("RoN_Old_Barn_Core", listed).source == Source::Nobody);
    CHECK(On("Campus", listed) == Source::Nobody);
}

TEST(aimless, who_may_be_one_where_it_is_added) {
    for (const char* may : {"Suspect_Common", "Suspect_Irrational", "Suspect_Tactical", "Suspect_Professional",
                            "Default_Suspect_ActiveShooter"}) {
        CHECK(MayBeOne(may));
    }
    for (const char* never : {"Suspect_VIP", "Club_Suspect_Bomber", "Suspect_Cowardly", "Suspect_Noncompliant",
                              "Suspect_Hostage", "Suspect_Disguised", "Suspect_Sneaky", "Suspect_Training",
                              "Civilian_Prisoner", "suspect_vip", ""}) {
        CHECK(!MayBeOne(never));
    }
    // They have the game's own: not both.
    CHECK(HasGamesOwn("Suspect_ActiveShooter") && !MayBeOne("Suspect_ActiveShooter"));
    CHECK(!HasGamesOwn("Default_Suspect_ActiveShooter") && !HasGamesOwn("Suspect_RoamingShooter"));
}

TEST(aimless, some_do_it_and_the_practised_less_often) {
    int does[5] = {};
    for (int skill = 0; skill < 5; ++skill) {
        for (std::uint64_t seed = 1; seed <= 4000; ++seed) does[skill] += DrawIsOne(static_cast<Skill>(skill), seed);
        const float share = static_cast<float>(does[skill]) / 4000.0f;
        CHECK(std::fabs(share - GetTuning().randomFire.chance[static_cast<std::size_t>(skill)]) < 0.03f);
    }
    CHECK(does[0] > does[2] && does[2] > does[4]);
    CHECK(DrawIsOne(Skill::Amateur, 77) == DrawIsOne(Skill::Amateur, 77));
}

TEST(aimless, bursts_are_short_and_pauses_vary) {
    const auto& t = GetTuning().randomFire;
    float shortest = 1e9f, longest = 0, least = 1e9f, most = 0;
    for (std::uint64_t seed = 1; seed <= 4000; ++seed) {
        const float burst = DrawBurst(seed), habit = DrawHabit(seed), pause = DrawPause(habit, seed + 9000);
        CHECK(burst >= t.burstLeast && burst <= t.burstMost);
        CHECK(habit >= t.pauseLeast && habit <= t.pauseMost);
        CHECK(pause >= habit * (1 - t.pauseSpread) - 0.01f && pause <= habit * (1 + t.pauseSpread) + 0.01f);
        const float first = DrawFirst(habit, seed);
        CHECK(first >= 0 && first <= habit);
        shortest = std::min(shortest, burst), longest = std::max(longest, burst);
        least = std::min(least, pause), most = std::max(most, pause);
    }
    CHECK(shortest < 1.05f && longest > 1.95f);
    CHECK(least < 12 && most > 80);
    // One and the same suspect does not keep time.
    CHECK(std::fabs(DrawPause(30, 1) - DrawPause(30, 2)) > 0.01f);
}

TEST(aimless, it_goes_a_few_metres_off_any_way_round_at_their_own_height) {
    const auto& t = GetTuning().randomFire;
    const Vec3 from{1000, -500, 340};
    int quarter[4] = {};
    for (std::uint64_t seed = 1; seed <= 4000; ++seed) {
        const auto at = DrawPlace(from, {}, seed);
        CHECK(at.has_value());
        if (!at) continue;
        CHECK(Flat(from, *at) >= t.reachLeastCm - 1 && Flat(from, *at) <= t.reachMostCm + 1);
        CHECK_OP(at->z, ==, from.z);
        ++quarter[(at->x > from.x ? 1 : 0) + (at->y > from.y ? 2 : 0)];
    }
    for (const int count : quarter) CHECK(count > 850 && count < 1150);
}

TEST(aimless, it_never_goes_past_somebody_they_know_to_be_there) {
    const auto& t = GetTuning().randomFire;
    const Vec3 from{};
    const std::vector<Vec3> known{{300, 0, 0}, {0, 2000, 0}, {-50, -60, 0}};
    int found = 0;
    for (std::uint64_t seed = 1; seed <= 4000; ++seed) {
        const auto at = DrawPlace(from, known, seed);
        if (!at) continue;
        ++found;
        const float length = Flat(from, *at), x = at->x / length, y = at->y / length;
        for (const Vec3& one : known) {
            if (one.x * x + one.y * y <= 0) continue;
            CHECK(std::fabs(one.x * y - one.y * x) >= t.spareCm - 0.5f);
        }
    }
    CHECK(found > 400);
    // Shut in on all sides, they leave it.
    std::vector<Vec3> ring;
    for (int i = 0; i < 12; ++i) ring.push_back({400 * std::cos(i * 0.5236f), 400 * std::sin(i * 0.5236f), 0});
    for (std::uint64_t seed = 1; seed <= 500; ++seed) CHECK(!DrawPlace(from, ring, seed));
}

TEST(aimless, anything_that_matters_is_against_it) {
    CHECK(WhatIsAgainst({}) == Against::Nothing);
    const auto with = [](auto change) {
        Moment moment;
        change(moment);
        return WhatIsAgainst(moment);
    };
    CHECK(with([](Moment& m) { m.allowed = false; }) == Against::NoOrder);
    CHECK(with([](Moment& m) { m.fit = false; }) == Against::Unfit);
    CHECK(with([](Moment& m) { m.unaware = false; }) == Against::OnGuard);
    CHECK(with([](Moment& m) { m.knows = true; }) == Against::Knows);
    CHECK(with([](Moment& m) { m.busy = true; }) == Against::Busy);
    CHECK(with([](Moment& m) { m.moving = true; }) == Against::Moving);
    CHECK(with([](Moment& m) { m.armed = false; }) == Against::Unarmed);
    // The order comes before all else.
    CHECK(with([](Moment& m) { m.allowed = m.fit = m.unaware = false; }) == Against::NoOrder);
    std::set<std::string> names;
    for (int i = 0; i < kAgainst; ++i) names.insert(AgainstName(static_cast<Against>(i)));
    CHECK_OP(names.size(), ==, static_cast<std::size_t>(kAgainst));
}
