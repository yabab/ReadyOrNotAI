// Who a suspect is: factions, levels and what is drawn for each of them.
#include <array>
#include <cmath>

#include "harness.h"
#include "neoai/character.h"

using namespace neoai;

namespace {

constexpr int kMany = 20000;

std::uint64_t Seed(int i) { return MixSeed(static_cast<std::uint64_t>(i), 77); }

}  // namespace

TEST(character, every_roster_of_the_game_has_its_faction) {
    struct Case {
        const char* table;
        const char* row;
        Faction faction;
    };
    const Case cases[] = {
        {"AIDataTable_Dorms", "sp_m_wolf", Faction::Meth},
        {"AIDataTable_Meth", "sp_m_meth_cook", Faction::Meth},
        {"AIDataTable_Meth", "sp_m_meth_rebelsreject", Faction::Bikers},
        {"AIDataTable_Meth_Apartments", "sp_f_junkie", Faction::Meth},
        {"AIDataTable_Meth_Apartments", "sp_f_lookout", Faction::Thugs},
        {"AIDataTable_Campus", "sp_m_shooter_a", Faction::Young},
        {"AIDataTable_Hotel", "sp_m_shooter_a", Faction::Veterans},
        {"AIDataTable_Beachfront", "sp_m_thao", Faction::Young},
        {"AIDataTable_Beachfront", "sp_m_importer_guard", Faction::Cartel},
        {"AIDataTable_Importer", "sp_m_importer_guard", Faction::Cartel},
        {"AIDataTable_Importer", "sp_m_jackadams", Faction::Veterans},
        {"AIDataTable_Farm", "sp_m_mlo_sentry", Faction::Cultists},
        {"AIDataTable_Farm", "sp_f_raskin_rif", Faction::Veterans},
        {"AIDataTable_Lawmaker", "sp_m_mark_cross", Faction::Eco},
        {"AIDataTable_Rig", "sp_f_radical_sg", Faction::Eco},
        {"AIDataTable_Gas", "Suspect_01_Shotgun", Faction::Thugs},
        {"AIDataTable_Streamer", "sp_m_streamer_accomplice2", Faction::Thugs},
        {"AIDataTable_Lantern", "sp_lantern_vip", Faction::Thugs},
        {"AIDataTable_Throttle", "sp_throttle_president", Faction::Bikers},
        {"AIDataTable_Dealer", "sp_m_dealer_mechanic", Faction::Mobsters},
        {"AIDataTable_Port", "sp_m_vitali", Faction::Mobsters},
        {"AIDataTable_WetMarket", "sp_wetmarket_VIP", Faction::Mobsters},
        {"DT_AIDataTable_Pier", "sp_m_activeshooter", Faction::Pirates},
        {"AIDataTable_Island", "sp_m_ganger_sneaky", Faction::Pirates},
        {"AIDataTable_Island", "sp_m_hired_pro", Faction::Mlo},
        {"AIDataTable_Coyote", "sp_m_llp", Faction::Cartel},
        {"AIDataTable_Narcos", "sp_eduardo", Faction::Cartel},
        {"AIDataTable_FastFood", "sp_fastfood_heavy", Faction::Cartel},
        {"AIDataTable_Club", "cv_m_club_dj", Faction::Terrorists},
        {"AIDataTable_Hospital", "sp_hospital_qadamah", Faction::Terrorists},
        {"AIDataTable_Datacenter", "sp_datacenter_guard", Faction::Security},
        {"AIDataTable_Valley", "sp_valley_levi_shanks", Faction::Security},
        {"AIDataTable_Valley", "cv_m_valley_amos", Faction::None},
        {"AIDataTable_Boat", "sp_m_securityheavy", Faction::Security},
        {"AIDataTable_Boat", "sp_m_oligarch", Faction::None},
        {"AIDataTable_Agency", "sp_agency_agent_b", Faction::Security},
        {"AIDataTable_Agency", "sp_agency_brixley", Faction::Veterans},
        {"AIDataTable_Ridgeline", "RidgelineSuspect_Gerard", Faction::Veterans},
        {"AIDataTable_Penthouse", "sp_m_penthouse_lmg", Faction::Veterans},
        {"DT_AIDataTable_Tower", "sp_blacksentinel", Faction::Mlo},
        {"DT_AIDataTable_Bank", "sp_m_bankrobber_professional", Faction::Mlo},
        {"DT_AIDataTable_Bank", "sp_m_looter_cowardly", Faction::Thugs},
        // The game's names keep their case, but nothing depends on it, nor on a path before them.
        {"/game/blueprints/aidatatable_meth", "SP_M_METH", Faction::Meth},
        {"AIDataTable_SomebodysMod", "sp_m_meth", Faction::Unlisted},
        {"", "", Faction::Unlisted},
    };
    for (const Case& c : cases) {
        if (FactionOf(c.table, c.row) != c.faction)
            harness::Fail(__FILE__, __LINE__, std::string(c.table) + " " + c.row + " is " + FactionName(FactionOf(c.table, c.row)));
    }
}

TEST(character, levels_come_out_as_often_as_the_faction_says) {
    for (int f = 1; f < kFactions; ++f) {
        const Faction faction = static_cast<Faction>(f);
        std::array<int, 5> seen{};
        for (int i = 0; i < kMany; ++i) ++seen[static_cast<std::size_t>(DrawSkill(faction, Seed(i)))];
        const PerSkill& wanted = RowOf(faction).skill;
        for (std::size_t k = 0; k < 5; ++k) {
            CHECK_NEAR(100.0 * seen[k] / kMany, wanted[k], 1.2);
            if (wanted[k] == 0) CHECK_OP(seen[k], ==, 0);
        }
    }
    CHECK(DrawSkill(PerSkill{0, 0, 0, 0, 0}, 5, Skill::Trained) == Skill::Trained);
}

TEST(character, officers_are_never_less_than_trained) {
    std::array<int, 5> seen{};
    for (int i = 0; i < kMany; ++i) ++seen[static_cast<std::size_t>(DrawOfficerSkill(Seed(i)))];
    CHECK_OP(seen[0] + seen[1], ==, 0);
    CHECK_NEAR(100.0 * seen[2] / kMany, 30, 1.2);
    CHECK_NEAR(100.0 * seen[3] / kMany, 55, 1.2);
    CHECK_NEAR(100.0 * seen[4] / kMany, 15, 1.2);

    CHECK(OfficerSkill(MoodOf(0.0f)) == Skill::Elite);
    CHECK(MoodOf(0.19f) == Mood::Content);
    CHECK(OfficerSkill(MoodOf(0.2f)) == Skill::Professional);
    CHECK(MoodOf(0.49f) == Mood::Anxious);
    CHECK(OfficerSkill(MoodOf(0.5f)) == Skill::Trained);
    CHECK(MoodOf(0.74f) == Mood::Stressed);
    CHECK(MoodOf(0.75f) == Mood::Crisis);
    CHECK(OfficerSkill(MoodOf(1.0f)) == Skill::Trained);
}

TEST(character, the_same_seed_is_the_same_person_and_another_is_not) {
    const Traits a = DrawTraits(Faction::Thugs, Skill::Trained, 42), b = DrawTraits(Faction::Thugs, Skill::Trained, 42);
    CHECK_OP(a.aimError, ==, b.aimError);
    CHECK_OP(a.standsFirm, ==, b.standsFirm);
    CHECK(a.drugged == b.drugged && a.will == b.will);
    const Traits c = DrawTraits(Faction::Thugs, Skill::Trained, 43);
    CHECK_OP(std::fabs(a.aimError - c.aimError) + std::fabs(a.raiseSeconds - c.raiseSeconds), >, 0.0f);
}

TEST(character, everyone_has_their_own_share_of_what_the_level_gives) {
    const float low[] = {3.0f, 2.25f, 1.5f, 1.05f, 0.6f}, high[] = {3.0f, 2.55f, 1.95f, 1.35f, 0.9f};
    const float raise[] = {0.5f, 0.4f, 0.3f, 0.25f, 0.2f};
    for (int k = 0; k < 5; ++k) {
        float least = 100, most = 0, slowest = 0, quickest = 100;
        for (int i = 0; i < 4000; ++i) {
            const Traits t = DrawTraits(Faction::Cartel, static_cast<Skill>(k), Seed(i));
            least = std::min(least, t.aimError);
            most = std::max(most, t.aimError);
            quickest = std::min(quickest, t.raiseSeconds);
            slowest = std::max(slowest, t.raiseSeconds);
            CHECK_OP(t.trail, <=, 1.0f);
            CHECK_OP(t.keep, <=, 1.0f);
            CHECK_OP(t.standsFirm, <=, 0.97f);
        }
        CHECK_NEAR(least, low[k], 0.02);
        CHECK_NEAR(most, high[k], 0.02);
        CHECK_NEAR(quickest, raise[k] * 0.8f, 0.01);
        CHECK_NEAR(slowest, raise[k] * 1.2f, 0.01);
    }
}

TEST(character, drugs_and_will_go_by_faction) {
    auto share = [](Faction faction, auto&& what) {
        int n = 0;
        for (int i = 0; i < kMany; ++i) n += what(DrawTraits(faction, Skill::Amateur, Seed(i)));
        return 100.0 * n / kMany;
    };
    auto drugged = [](const Traits& t) { return t.drugged; };
    CHECK_OP(share(Faction::Meth, drugged), ==, 100.0);
    CHECK_NEAR(share(Faction::Thugs, drugged), 20, 1.2);
    CHECK_NEAR(share(Faction::Bikers, drugged), 15, 1.2);
    CHECK_OP(share(Faction::Mobsters, drugged), ==, 0.0);
    CHECK_NEAR(share(Faction::Cultists, [](const Traits& t) { return t.will == Will::Fanatical; }), 60, 1.2);
    CHECK_OP(share(Faction::Mlo, [](const Traits& t) { return t.will < Will::Medium; }), ==, 0.0);
    CHECK_NEAR(share(Faction::Young, [](const Traits& t) { return t.will == Will::VeryLow; }), 60, 1.2);
}

TEST(character, a_friend_falling_breaks_some_and_steels_others) {
    auto after = [](Faction faction) {
        std::array<int, 3> n{};
        for (int i = 0; i < kMany; ++i) ++n[static_cast<std::size_t>(ReactToFall(faction, Seed(i)))];
        return n;
    };
    const auto young = after(Faction::Young), bikers = after(Faction::Bikers);
    CHECK_NEAR(100.0 * young[0] / kMany, 85, 1.2);
    CHECK_OP(young[2], ==, 0);
    CHECK_NEAR(100.0 * bikers[2] / kMany, 50, 1.2);

    const Traits t = DrawTraits(Faction::Bikers, Skill::Amateur, 1);
    int up = 0, down = 0, same = 0;
    for (int i = 0; i < 2000; ++i) {
        const float morale = ApplyFall(0.5f, MoraleEvent::AllyDown, t, Seed(i));
        up += morale > 0.5f;
        down += morale < 0.5f;
        same += morale == 0.5f;
    }
    CHECK_OP(up, >, same);
    CHECK_OP(same, >, down);
    CHECK_OP(down, >, 0);
}

TEST(character, only_the_drugged_shrug_charge_and_shoot_blind) {
    Traits sober, drugged;
    drugged.drugged = true;
    int shrugged = 0, charged = 0, blind = 0;
    for (int i = 0; i < kMany; ++i) {
        CHECK(!ShrugsOff(sober, -1, Seed(i)));
        CHECK(!Charges(sober, Seed(i)));
        CHECK(!ShootsBlind(sober, Seed(i)));
        CHECK(!ShrugsOff(drugged, 3, Seed(i)));  // the second in a row always stops them
        shrugged += ShrugsOff(drugged, -1, Seed(i));
        charged += Charges(drugged, Seed(i));
        blind += ShootsBlind(drugged, Seed(i));
    }
    CHECK_NEAR(100.0 * shrugged / kMany, 50, 1.2);
    CHECK_NEAR(100.0 * charged / kMany, 15, 1.2);
    CHECK_NEAR(100.0 * blind / kMany, 50, 1.2);
    CHECK_OP(AimStress(sober, 0.1f), ==, 0.1f);
    CHECK_OP(AimStress(drugged, 0.1f), ==, 0.45f);
    CHECK_OP(AimStress(drugged, 0.8f), ==, 0.8f);
}
