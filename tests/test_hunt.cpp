// Suspects who come for a VIP under escort: when, how many, from where, and whom they shoot.
#include <algorithm>
#include <cmath>
#include <set>

#include "harness.h"
#include "neoai/hunt.h"
#include "neoai/tuning.h"

using namespace neoai;
using namespace neoai::hunt;

namespace {

int Total(const std::vector<Side>& sides) {
    int total = 0;
    for (const Side& side : sides) total += side.count;
    return total;
}

int Of(const std::vector<Side>& sides, Faction faction) {
    for (const Side& side : sides) {
        if (side.faction == faction) return side.count;
    }
    return 0;
}

Entry Good(float x, float y = 0) {
    Entry entry;
    entry.at = {x, y, 0};
    entry.walk = entry.police = 6000;
    return entry;
}

float Apart(const Entry& a, const Entry& b) { return std::hypot(a.at.x - b.at.x, a.at.y - b.at.y); }

}  // namespace

TEST(hunt, the_threshold_is_drawn_between_a_fifth_and_two_fifths) {
    float least = 1, most = 0;
    for (std::uint64_t seed = 0; seed < 2000; ++seed) {
        const float share = DrawThreshold(seed);
        least = std::min(least, share);
        most = std::max(most, share);
    }
    CHECK(least >= 0.20f && least < 0.21f);
    CHECK(most <= 0.40f && most > 0.39f);
    CHECK(DrawThreshold(7) == DrawThreshold(7));
}

TEST(hunt, they_come_once_order_is_brought_or_few_are_left) {
    CHECK(Decide({12, 0}, 0.2f) == Answer::Fresh);
    CHECK(Decide({12, 2}, 0.2f) == Answer::Everyone);  // 2 of the 2.4
    CHECK(Decide({12, 3}, 0.2f) == Answer::Nothing);
    CHECK(Decide({12, 4}, 0.4f) == Answer::Everyone);
    CHECK(Decide({12, 5}, 0.4f) == Answer::Nothing);
    CHECK(Decide({10, 4}, 0.4f) == Answer::Nothing);   // at the threshold is not below it
    CHECK(Decide({0, 0}, 0.3f) == Answer::Fresh);      // the table could not be read
    CHECK(Decide({0, 1}, 0.3f) == Answer::Nothing);
}

TEST(hunt, as_many_come_as_the_level_calls_for) {
    const auto& t = GetTuning().hunt;
    std::set<int> sizes;
    for (std::uint64_t seed = 0; seed < 500; ++seed) {
        const int size = DrawSize(12, 2, seed);
        CHECK(size >= static_cast<int>(12 * t.sizeLeast) && size <= static_cast<int>(12 * t.sizeMost + 0.5f));
        sizes.insert(size);
    }
    CHECK(sizes.size() > 1);
    CHECK(DrawSize(2, 3, 1) >= 3);  // one of each faction at the least
    CHECK(DrawSize(0, 0, 1) == 1);
}

TEST(hunt, the_factions_come_in_the_level_s_proportions) {
    const auto even = Muster({{Faction::Mobsters, 9}, {Faction::Cartel, 3}}, 8);
    CHECK(Of(even, Faction::Mobsters) == 6);
    CHECK(Of(even, Faction::Cartel) == 2);

    const auto one = Muster({{Faction::Thugs, 11}}, 7);
    CHECK(one.size() == 1 && Total(one) == 7);

    // A lone one of a faction still sends somebody.
    const auto few = Muster({{Faction::Mobsters, 20}, {Faction::Cartel, 1}}, 6);
    CHECK(Of(few, Faction::Cartel) == 1);
    CHECK(Total(few) == 6);

    CHECK(Muster({}, 5).empty());
    CHECK(Muster({{Faction::Thugs, 0}}, 5).empty());
}

TEST(hunt, a_muster_adds_up_whatever_the_level) {
    for (int a = 1; a <= 9; ++a) {
        for (int b = 1; b <= 9; ++b) {
            for (int size = 1; size <= 14; ++size) {
                const auto sides = Muster({{Faction::Mobsters, a}, {Faction::Cartel, b}, {Faction::Thugs, 2}}, size);
                CHECK(Total(sides) == size);
                CHECK(static_cast<int>(sides.size()) == std::min(size, 3));
            }
        }
    }
}

TEST(hunt, nobody_appears_in_view_near_the_police_or_cut_off) {
    CHECK(MayEnter(Good(0)));
    Entry entry = Good(0);
    entry.seen = true;
    CHECK(!MayEnter(entry));
    entry = Good(0);
    entry.police = 500;
    CHECK(!MayEnter(entry));
    entry = Good(0);
    entry.walk = -1;  // no way to the VIP
    CHECK(!MayEnter(entry));
    CHECK(ChooseEntry({entry}, {}, 1) == -1);
    CHECK(ChooseEntry({}, {}, 1) == -1);
}

TEST(hunt, they_come_in_scattered_over_the_whole_level) {
    // 80 by 80 m with a way in every 10 m, and ten of them, as came all through one door before.
    std::vector<Entry> entries;
    for (int x = 0; x < 9; ++x) {
        for (int y = 0; y < 9; ++y) entries.push_back(Good(x * 1000.0f, y * 1000.0f));
    }
    std::set<int> firsts;
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
        std::vector<Vec3> taken;
        std::vector<Entry> chosen;
        std::set<int> quarters;
        for (std::uint64_t one = 0; one < 10; ++one) {
            const int way = ChooseEntry(entries, taken, MixSeed(seed, one));
            CHECK(way >= 0);
            if (way < 0) return;
            const Entry& entry = entries[static_cast<std::size_t>(way)];
            if (taken.empty()) firsts.insert(way);
            for (const Entry& other : chosen) CHECK(Apart(entry, other) >= 1900);
            chosen.push_back(entry);
            taken.push_back(entry.at);
            quarters.insert((entry.at.x > 4000 ? 1 : 0) + (entry.at.y > 4000 ? 2 : 0));
        }
        CHECK(quarters.size() == 4);  // from every side
    }
    CHECK(firsts.size() > 40);  // and from somewhere else each time
}

TEST(hunt, nobody_comes_in_on_top_of_the_way_out_with_anywhere_else_to) {
    std::vector<Entry> entries{Good(0), Good(4000), Good(8000)};
    entries[1].exit = 100;
    for (std::uint64_t seed = 0; seed < 50; ++seed) CHECK(ChooseEntry(entries, {}, seed) != 1);
    CHECK(ChooseEntry({entries[1]}, {}, 3) == 0);
    // Fewer ways in than there are of them: one is used again rather than nobody coming.
    CHECK(ChooseEntry({Good(0)}, {{0, 0, 0}}, 3) == 0);
}

TEST(hunt, a_party_works_its_way_over_the_whole_level) {
    std::vector<Stop> stops;
    for (int x = 0; x < 6; ++x) {
        for (int y = 0; y < 4; ++y) stops.push_back({{x * 700.0f, y * 700.0f, 0}, -1});
    }
    Vec3 at{0, 0, 0}, heading{};
    double now = 0;
    std::set<int> looked;
    for (int leg = 0; leg < 24; ++leg) {
        const int next = NextStop(stops, at, heading, now, static_cast<std::uint64_t>(leg));
        CHECK(next >= 0);
        if (next < 0) return;
        Stop& stop = stops[static_cast<std::size_t>(next)];
        heading = {stop.at.x - at.x, stop.at.y - at.y, 0};
        at = stop.at;
        now += 4;
        stop.lookedAt = now;
        looked.insert(next);
    }
    CHECK(looked.size() >= 22);
    CHECK(NextStop({}, at, {}, now, 1) == -1);
}

TEST(hunt, the_police_come_first_and_a_vip_left_alone_is_killed) {
    View view;
    CHECK(Choose(view, 1) == Prey::None);  // no VIP in view
    view.vip = true;
    view.alone = 5;
    CHECK(Choose(view, 1) == Prey::Vip);
    view.police = true;
    CHECK(Choose(view, 1) == Prey::None);
    view.police = false;
    view.held = true;                      // somebody has them by the arm
    CHECK(Choose(view, 1) == Prey::Wait);
    view.held = false;
    view.knownPolice = 200;                // ...or was seen beside them
    CHECK(Choose(view, 1) == Prey::Wait);
    view.knownPolice = 5000;
    view.alone = 0.5f;                     // not sure of it yet
    CHECK(Choose(view, 1) == Prey::Wait);
}

TEST(hunt, police_seen_long_ago_or_far_off_are_not_with_the_vip) {
    const auto& t = GetTuning().hunt;
    CHECK(Attended(100, 0));
    CHECK(!Attended(t.attendedCm + 1, 0));
    CHECK(!Attended(100, t.knownSeconds + 1));
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
        CHECK(DrawDoubt(seed) >= t.doubtLeast && DrawDoubt(seed) <= t.doubtMost);
        CHECK(LookSeconds(seed) >= t.lookLeast && LookSeconds(seed) <= t.lookMost);
    }
}

TEST(hunt, a_vip_lost_leaves_the_mission_open_until_the_player_asks_out) {
    CHECK(!StaysOpen(0, false));
    CHECK(StaysOpen(1, false));
    CHECK(!StaysOpen(1, true));
}

TEST(hunt, on_a_small_level_the_distances_ease_but_never_into_view) {
    const auto& t = GetTuning().hunt;
    CHECK_NEAR(DistanceShare(0), 1, 0.001);
    CHECK_NEAR(DistanceShare(t.easeSeconds * 0.5), (1 + t.easeLeast) / 2, 0.001);
    CHECK_NEAR(DistanceShare(t.easeSeconds * 10), t.easeLeast, 0.001);
    Entry entry = Good(0);
    entry.police = t.policeCm * 0.6f;
    entry.walk = t.walkCm * 0.6f;
    CHECK(ChooseEntry({entry}, {}, 1) == -1);
    CHECK(ChooseEntry({entry}, {}, 1, DistanceShare(1000)) == 0);
    entry.seen = true;
    CHECK(ChooseEntry({entry}, {}, 1, DistanceShare(1000)) == -1);
    // One never measured, or with no way to the VIP, is no way in however long they wait.
    entry.seen = false;
    entry.walk = -1;
    CHECK(ChooseEntry({entry}, {}, 1, 0) == -1);
}
