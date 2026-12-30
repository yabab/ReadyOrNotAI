#include "harness.h"
#include "neoai/tactics.h"

using namespace neoai;

namespace {

PostureInput Facing(Skill skill, std::uint64_t seed = 1) {
    PostureInput in;
    in.skill = skill;
    in.seed = seed;
    in.morale = 0.5f;
    in.contactAge = 1;
    in.enemyDistance = 800;
    in.threats = 1;
    return in;
}

PostureDecision Once(const PostureInput& in) {
    PostureState state;
    return DecidePosture(in, state, 100);
}

ThrowInput ReadyToThrow(Skill skill, std::uint64_t seed = 1) {
    ThrowInput in;
    in.skill = skill;
    in.seed = seed;
    in.now = 100;
    in.contactAge = 1;
    in.uncertaintyRadius = 80;
    in.distance = 1000;
    return in;
}

// How often the dice let it go, the rules allowing.
float ThrowShare(ThrowInput in) {
    int thrown = 0;
    for (int i = 0; i < 4000; ++i) {
        in.seed = MixSeed(i, 99);
        thrown += DecideThrow(in).use;
    }
    return thrown / 4000.0f;
}

BuddyCandidate Friend(ActorId id, float distance, int followers = 0) {
    BuddyCandidate c;
    c.id = id;
    c.distance = distance;
    c.lastSeen = 99;
    c.armed = c.active = true;
    c.followers = followers;
    return c;
}

}  // namespace

TEST(maneuver, the_untrained_neither_flank_nor_follow) {
    for (std::uint64_t seed = 0; seed < 600; ++seed) {
        for (const Skill skill : {Skill::Untrained, Skill::Amateur}) {
            PostureInput in = Facing(skill, seed);
            in.flankRoute = in.buddy = in.fartherRoom = in.enemyWatchingWay = true;
            in.suppression = (seed % 2) * 0.6f;
            in.contactAge = static_cast<double>(seed % 7);
            const Posture p = Once(in).posture;
            CHECK(p != Posture::Flank && p != Posture::Follow && p != Posture::Hold);
        }
    }
}

TEST(maneuver, the_practised_go_round_when_watched) {
    PostureInput in = Facing(Skill::Elite);
    in.morale = 1;
    in.friendsSeen = 2;
    in.flankRoute = true;
    in.enemyWatchingWay = true;
    CHECK(Once(in).posture == Posture::Flank);
    in.flankRoute = false;
    CHECK(Once(in).posture == Posture::Advance);
}

TEST(maneuver, hurt_and_pinned_gives_ground) {
    PostureInput in = Facing(Skill::Trained);
    in.health = 0.3f;
    in.stress = 0.6f;
    in.suppression = 0.6f;
    in.fartherRoom = true;
    CHECK(Once(in).posture == Posture::FallBack);
    in.fartherRoom = false;
    CHECK(Once(in).posture == Posture::Stock);
}

TEST(maneuver, an_old_contact_is_not_acted_on) {
    for (int s = 0; s < 5; ++s) {
        PostureInput in = Facing(static_cast<Skill>(s));
        in.contactAge = 100;
        CHECK(Once(in).posture == Posture::Stock);
        in.contactAge = -1;
        CHECK(Once(in).posture == Posture::Stock);
        in.buddy = true;
        CHECK(Once(in).posture == (Practised(in.skill) ? Posture::Follow : Posture::Stock));
    }
}

TEST(maneuver, a_choice_is_held_until_something_happens) {
    PostureInput bold = Facing(Skill::Professional);
    bold.morale = 1;
    bold.friendsSeen = 3;
    PostureState state;
    CHECK(DecidePosture(bold, state, 100).posture == Posture::Advance);
    PostureInput scared = bold;
    scared.stress = 1;
    scared.morale = 0.2f;
    scared.friendsSeen = 0;
    scared.health = 0.3f;
    scared.fartherRoom = true;
    CHECK(DecidePosture(scared, state, 101).posture == Posture::Advance);  // committed
    PostureState broken = state;
    scared.interrupted = true;
    CHECK(DecidePosture(scared, broken, 101).posture == Posture::FallBack);
    scared.interrupted = false;
    CHECK(DecidePosture(scared, state, 120).posture == Posture::FallBack);  // time ran out
}

TEST(maneuver, a_commitment_that_cannot_be_kept_is_dropped) {
    PostureInput in = Facing(Skill::Trained);
    in.buddy = true;
    in.contactAge = -1;
    PostureState state;
    CHECK(DecidePosture(in, state, 100).posture == Posture::Follow);
    in.buddy = false;
    CHECK(DecidePosture(in, state, 101).posture == Posture::Stock);
}

TEST(maneuver, shot_through_cover_moves_the_practised) {
    PostureInput in = Facing(Skill::Trained);
    in.fartherRoom = true;
    PostureState state;
    CHECK(DecidePosture(in, state, 100).posture == Posture::Hold);
    in.shotThroughCover = true;
    CHECK(DecidePosture(in, state, 101).posture == Posture::FallBack);
    PostureInput green = Facing(Skill::Amateur);
    green.fartherRoom = true;
    green.shotThroughCover = true;
    CHECK(Once(green).posture != Posture::FallBack);
}

TEST(maneuver, one_suspect_decides_the_same_way_every_time) {
    for (std::uint64_t seed = 0; seed < 100; ++seed) {
        PostureInput in = Facing(Skill::Amateur, seed);
        in.fartherRoom = true;
        CHECK(Once(in).posture == Once(in).posture);
        CHECK_NEAR(Drive(in), Drive(in), 0);
    }
}

TEST(maneuver, doors_by_the_table) {
    EntryInput in;
    in.skill = Skill::Trained;
    CHECK(DecideEntry(in) == Entry::Open);
    in.canThrow = true;
    CHECK(DecideEntry(in) == Entry::FlashThenEnter);
    in.canThrow = false;
    in.locked = true;
    in.drive = 0.6f;
    CHECK(DecideEntry(in) == Entry::Kick);
    in.drive = 0.2f;
    CHECK(DecideEntry(in) == Entry::Hold);
    in.locked = false;
    in.skill = Skill::Untrained;
    in.drive = 0.7f;
    CHECK(DecideEntry(in) == Entry::Kick);
    in.drive = 0.4f;
    CHECK(DecideEntry(in) == Entry::Open);
    in.skill = Skill::Professional;
    in.contactAge = 9;
    CHECK(DecideEntry(in) == Entry::Peek);
    in.contactAge = 1;
    CHECK(DecideEntry(in) == Entry::Open);
}

TEST(maneuver, locked_doors_go_by_their_kind) {
    EntryInput in;
    in.skill = Skill::Trained;
    in.locked = true;
    in.drive = 0.6f;
    in.kicker = false;  // not of a kind that kicks: they stay this side of it
    CHECK(DecideEntry(in) == Entry::Hold);
    in.shooter = true;  // one with a shotgun shoots the lock out
    CHECK(DecideEntry(in) == Entry::Shoot);
    in.kicker = true;
    CHECK(DecideEntry(in) == Entry::Shoot);
    in.drive = 0.2f;    // and not without the drive for it
    CHECK(DecideEntry(in) == Entry::Hold);
    in.locked = false;  // nobody shoots, or wrongly kicks, a door that opens
    in.drive = 0.7f;
    in.skill = Skill::Untrained;
    in.kicker = false;
    CHECK(DecideEntry(in) == Entry::Open);
    in.kicker = true;
    CHECK(DecideEntry(in) == Entry::Kick);
}

TEST(maneuver, throws_only_with_reason_and_range) {
    CHECK_NEAR(ThrowShare(ReadyToThrow(Skill::Elite)), 0.8, 0.03);
    CHECK_NEAR(ThrowShare(ReadyToThrow(Skill::Untrained)), 0.25, 0.03);
    ThrowInput in = ReadyToThrow(Skill::Trained);
    in.distance = 300;
    CHECK_NEAR(ThrowShare(in), 0, 0);  // too close
    in.throughDoor = true;
    CHECK_OP(ThrowShare(in), >, 0.5f);  // ...but not through a door
    in = ReadyToThrow(Skill::Trained);
    in.friendNear = true;
    CHECK_NEAR(ThrowShare(in), 0, 0);
    in = ReadyToThrow(Skill::Trained);
    in.enemyVisible = true;
    CHECK_NEAR(ThrowShare(in), 0, 0);  // shoot instead
    in.clustered = true;
    CHECK_OP(ThrowShare(in), >, 0.5f);
    in = ReadyToThrow(Skill::Trained);
    in.arcClear = false;
    CHECK_NEAR(ThrowShare(in), 0, 0);
    in = ReadyToThrow(Skill::Trained);
    in.lastThrow = in.now - 2;
    CHECK_NEAR(ThrowShare(in), 0, 0);
    in = ReadyToThrow(Skill::Trained);
    in.uncertaintyRadius = 400;
    CHECK_NEAR(ThrowShare(in), 0, 0);
    in.throughDoor = true;
    CHECK_OP(ThrowShare(in), >, 0.5f);  // a room to flash is a bigger mark
    in.uncertaintyRadius = 600;
    CHECK_NEAR(ThrowShare(in), 0, 0);
    in = ReadyToThrow(Skill::Amateur);
    in.contactAge = 6;
    CHECK_NEAR(ThrowShare(in), 0, 0);  // stale for them, not for the trained
    in.skill = Skill::Trained;
    CHECK_OP(ThrowShare(in), >, 0.5f);
    in = ReadyToThrow(Skill::Trained);
    in.launcher = true;
    in.distance = 700;
    CHECK_NEAR(ThrowShare(in), 0, 0);
    in.distance = 3000;
    CHECK_OP(ThrowShare(in), >, 0.5f);
}

TEST(maneuver, the_throw_lands_within_half_the_doubt) {
    const Vec3 floor{10, 20, 0};
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
        const Vec3 p = ThrowPoint(floor, 200, seed);
        CHECK_OP(std::hypot(p.x - floor.x, p.y - floor.y), <=, 100.01f);
    }
}

TEST(maneuver, buddies_form_no_circles) {
    const std::vector<BuddyCandidate> friends{Friend(3, 400), Friend(7, 200), Friend(12, 100)};
    CHECK_OP(PickBuddy(Skill::Trained, 9, friends, 100), ==, ActorId{7});   // nearest of the lower ids
    CHECK_OP(PickBuddy(Skill::Trained, 7, friends, 100), ==, ActorId{3});
    CHECK_OP(PickBuddy(Skill::Trained, 3, friends, 100), ==, ActorId{0});   // the leader
    CHECK_OP(PickBuddy(Skill::Amateur, 20, friends, 100), ==, ActorId{0});
}

TEST(maneuver, a_leader_takes_two_and_only_fresh_armed_friends_count) {
    CHECK_OP(PickBuddy(Skill::Elite, 9, {Friend(3, 400, 2)}, 100), ==, ActorId{0});
    CHECK_OP(PickBuddy(Skill::Elite, 9, {Friend(3, 400, 1)}, 100), ==, ActorId{3});
    CHECK_OP(PickBuddy(Skill::Elite, 9, {Friend(3, 400)}, 120), ==, ActorId{0});   // not seen lately
    CHECK_OP(PickBuddy(Skill::Elite, 9, {Friend(3, 2000)}, 100), ==, ActorId{0});  // too far
    BuddyCandidate down = Friend(3, 400);
    down.active = false;
    CHECK_OP(PickBuddy(Skill::Elite, 9, {down}, 100), ==, ActorId{0});
}

TEST(maneuver, followers_stand_behind_and_apart) {
    const Vec3 leader{0, 0, 0}, ahead{1, 0, 0};
    const Vec3 first = FollowPoint(leader, ahead, 0), second = FollowPoint(leader, ahead, 1);
    CHECK_NEAR(first.x, -150, 0.01);
    CHECK_NEAR(second.x, -150, 0.01);
    CHECK_NEAR(first.y, -second.y, 0.01);
    CHECK_OP(std::fabs(first.y), >, 50.0f);
}

namespace {

// Rooms 0-1-2 in a row, a second way from 0 to 2 through 3, and a dead end 4 off 0.
std::vector<Portal> House() {
    return {{0, 1, {500, 0, 0}},     {1, 2, {1000, 0, 0}},    {0, 3, {0, 500, 0}},
            {3, 2, {1000, 500, 0}},  {4, 0, {-500, 0, 0}}};
}

}  // namespace

TEST(maneuver, routes_take_the_shortest_way_and_a_second_one_round) {
    const std::vector<Portal> house = House();
    const Vec3 from{100, 0, 0}, to{1200, 0, 0};
    const Route direct = FindRoute(house, 0, from, 2, to);
    CHECK(direct.found);
    CHECK_OP(direct.portals.size(), ==, 2u);
    CHECK_OP(direct.portals.back(), ==, 1);
    const Route round = FindRoute(house, 0, from, 2, to, direct.portals.back());
    CHECK(round.found);
    CHECK_OP(round.portals.back(), ==, 3);
    CHECK_OP(round.length, >, direct.length);
    const Route same = FindRoute(house, 1, from, 1, to);
    CHECK(same.found && same.portals.empty());
    CHECK(!FindRoute(house, 0, from, 9, to).found);
}

TEST(maneuver, a_toll_sends_them_round_unless_that_is_further) {
    const std::vector<Portal> house = House();
    const Vec3 from{100, 0, 0}, to{1200, 0, 0};
    const Route direct = FindRoute(house, 0, from, 2, to);
    const Route round = FindRoute(house, 0, from, 2, to, 1);
    const float further = round.length - direct.length;
    std::vector<float> tolls(house.size(), 0.0f);
    tolls[1] = further - 10;
    const Route through = FindRoute(house, 0, from, 2, to, -1, tolls);
    CHECK_OP(through.portals.back(), ==, 1);
    CHECK_NEAR(through.length, direct.length + tolls[1], 0.1);
    tolls[1] = further + 10;
    CHECK_OP(FindRoute(house, 0, from, 2, to, -1, tolls).portals.back(), ==, 3);
    // The first door of a way costs as much as a later one.
    tolls = std::vector<float>(house.size(), 0.0f);
    tolls[0] = further + 10;
    CHECK_OP(FindRoute(house, 0, from, 2, to, -1, tolls).portals.front(), ==, 2);
}

TEST(maneuver, a_barred_way_is_never_taken) {
    const std::vector<Portal> house = House();
    const Vec3 from{100, 0, 0}, to{1200, 0, 0};
    std::vector<float> tolls(house.size(), 0.0f);
    tolls[1] = -1;
    CHECK_OP(FindRoute(house, 0, from, 2, to, -1, tolls).portals.back(), ==, 3);
    tolls[2] = -1;
    CHECK(!FindRoute(house, 0, from, 2, to, -1, tolls).found);
    // Nor to give ground: the dead end is shut, so it is the room on the other way round.
    tolls = std::vector<float>(house.size(), 0.0f);
    tolls[4] = -1;
    CHECK_OP(FartherRoom(house, 0, {100, 0, 0}, 1), ==, 4);
    CHECK_OP(FartherRoom(house, 0, {100, 0, 0}, 1, tolls), ==, 3);
}

TEST(maneuver, gives_ground_away_from_the_enemy_and_not_through_them) {
    const std::vector<Portal> house = House();
    // Enemy in room 2: from room 1 the farthest reachable without entering 2 is the dead end.
    CHECK_OP(FartherRoom(house, 1, {800, 0, 0}, 2), ==, 4);
    // Enemy in room 1: room 4 (two ways off) beats room 3 (one more way in).
    CHECK_OP(FartherRoom(house, 0, {100, 0, 0}, 1), ==, 4);
    // Already in the farthest room there is.
    CHECK_OP(FartherRoom(house, 4, {-600, 0, 0}, 2), ==, -1);
    CHECK_OP(FartherRoom(house, 2, {0, 0, 0}, 2), ==, -1);
}
