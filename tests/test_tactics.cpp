#include "harness.h"

using namespace neoai;

namespace {

// One officer 3 m off looking elsewhere, another 8 m off with their weapon on us.
std::vector<ThreatView> NearAndAiming() {
    ThreatView near, aiming;
    near.id = 1;
    near.distance = 300;
    near.aimDegrees = 90;
    aiming.id = 2;
    aiming.distance = 800;
    aiming.aimDegrees = 3;
    return {near, aiming};
}

ThreatView At(ActorId id, float distance) {
    ThreatView threat;
    threat.id = id;
    threat.distance = distance;
    threat.aimDegrees = 90;
    return threat;
}

float SearchShare(Skill skill, float stress, float morale) {
    int go = 0;
    for (int i = 0; i < 4000; ++i) go += GoesLooking(skill, stress, morale, MixSeed(i, 41));
    return go / 4000.0f;
}

SearchPlace Door(float x, float y, float z = 0) {
    SearchPlace place;
    place.at = {x, y, z};
    place.opening = true;
    return place;
}

SearchPlace Cover(float x, float y) {
    SearchPlace place;
    place.at = {x, y, 0};
    return place;
}

}  // namespace

TEST(tactics, the_practised_eye_takes_the_weapon_on_it) {
    const auto threats = NearAndAiming();
    CHECK_OP(ChooseThreat(threats, 0, Skill::Professional, 0), ==, 1);
    CHECK_OP(ChooseThreat(threats, 0, Skill::Elite, 0), ==, 1);
    // The untrained go for whoever is nearest.
    CHECK_OP(ChooseThreat(threats, 0, Skill::Untrained, 0), ==, 0);
}

TEST(tactics, the_one_taken_on_is_kept_until_another_is_clearly_worse) {
    const std::vector<ThreatView> close{At(1, 500), At(2, 450)};
    CHECK_OP(ChooseThreat(close, 0, Skill::Trained, 0), ==, 1);
    CHECK_OP(ChooseThreat(close, 1, Skill::Trained, 0), ==, 0);
    const std::vector<ThreatView> clear{At(1, 1500), At(2, 150)};
    CHECK_OP(ChooseThreat(clear, 1, Skill::Trained, 0), ==, 1);
}

TEST(tactics, armed_before_unarmed_and_the_one_hurting_us_first) {
    std::vector<ThreatView> threats{At(1, 200), At(2, 600)};
    threats[0].armed = false;
    CHECK_OP(ChooseThreat(threats, 0, Skill::Amateur, 0), ==, 1);
    threats[0].hurtUs = true;
    CHECK_OP(ChooseThreat(threats, 0, Skill::Amateur, 0), ==, 0);
    CHECK_OP(ChooseThreat({}, 0, Skill::Amateur, 0), ==, -1);
}

TEST(tactics, firing_draws_the_eye) {
    std::vector<ThreatView> threats{At(1, 500), At(2, 600)};
    threats[1].firing = true;
    CHECK_OP(ChooseThreat(threats, 0, Skill::Untrained, 0), ==, 1);
}

TEST(tactics, few_go_looking_and_none_who_panic) {
    CHECK_OP(SearchShare(Skill::Untrained, 0, 1), >, 0.25f);
    CHECK_OP(SearchShare(Skill::Untrained, 0, 1), <, 0.35f);
    CHECK_OP(SearchShare(Skill::Elite, 0, 1), >, 0.55f);
    CHECK_OP(SearchShare(Skill::Elite, 0, 1), <, 0.65f);
    CHECK_OP(SearchShare(Skill::Elite, 0.5f, 1), <, SearchShare(Skill::Elite, 0, 1));
    CHECK_OP(SearchShare(Skill::Elite, 0.8f, 1), ==, 0.0f);
    CHECK_OP(SearchShare(Skill::Elite, 0, 0.2f), ==, 0.0f);
    // Stable for one actor while nothing about them changes.
    CHECK(GoesLooking(Skill::Trained, 0.2f, 0.9f, 7) == GoesLooking(Skill::Trained, 0.2f, 0.9f, 7));
}

TEST(tactics, the_trained_set_up_on_a_way_in_more_often) {
    int untrained = 0, professional = 0;
    for (int i = 0; i < 4000; ++i) {
        untrained += SetsUpWaiting(Skill::Untrained, MixSeed(i, 5));
        professional += SetsUpWaiting(Skill::Professional, MixSeed(i, 5));
    }
    CHECK_OP(untrained, >, 800);
    CHECK_OP(untrained, <, 1200);
    CHECK_OP(professional, >, 3000);
}

TEST(tactics, search_follows_the_way_they_went) {
    const Vec3 self{-600, 0, 0}, believed{0, 0, 0};
    const std::vector<SearchPlace> places{Door(0, -300), Door(300, 0)};
    CHECK_OP(NextSearchPlace(places, {}, self, believed, {0, -200, 0}), ==, 0);
    CHECK_OP(NextSearchPlace(places, {}, self, believed, {200, 0, 0}), ==, 1);
    // Looked at: the other one. Both: nowhere.
    CHECK_OP(NextSearchPlace(places, {{0, -300, 0}}, self, believed, {0, -200, 0}), ==, 1);
    CHECK_OP(NextSearchPlace(places, {{0, -300, 0}, {310, 10, 0}}, self, believed, {0, -200, 0}), ==, -1);
}

TEST(tactics, search_keeps_near_and_on_the_floor) {
    const Vec3 self{0, 0, 0}, believed{0, 0, 0};
    CHECK_OP(NextSearchPlace({Cover(2000, 0), Door(300, 0, 400)}, {}, self, believed, {}), ==, -1);
    // With nothing to tell them apart a doorway comes before a piece of cover.
    CHECK_OP(NextSearchPlace({Cover(300, 0), Door(-300, 0)}, {}, self, believed, {}), ==, 1);
}

TEST(tactics, the_way_in_to_watch) {
    const Vec3 self{0, 0, 0};
    const std::vector<Vec3> doors{{400, 0, 0}, {-700, 0, 0}, {100, 0, 0}, {500, 0, 600}};
    // Nothing heard: the nearest that is far enough to watch.
    CHECK_OP(ChooseApproach(self, std::nullopt, doors, 1500), ==, 0);
    // Heard beyond the other one: that is the way they would come.
    CHECK_OP(ChooseApproach(self, Vec3{-1500, 0, 0}, doors, 1500), ==, 1);
    CHECK_OP(ChooseApproach(self, std::nullopt, doors, 300), ==, -1);
    CHECK_OP(ChooseApproach(self, std::nullopt, {}, 1500), ==, -1);
}
