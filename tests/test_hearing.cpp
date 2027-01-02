#include "harness.h"
#include "neoai/hearing.h"
#include "neoai/tuning.h"

using namespace neoai;

namespace {

// The slowest way to go first.
constexpr SoundKind kSteps[] = {SoundKind::CrouchWalk, SoundKind::CrouchWalkLow, SoundKind::StandWalk,
                                SoundKind::StandWalkLow, SoundKind::CrouchJog, SoundKind::CrouchJogLow,
                                SoundKind::StandJog, SoundKind::StandJogLow};
constexpr SoundKind kWalks[] = {SoundKind::CrouchWalk, SoundKind::CrouchWalkLow, SoundKind::StandWalk,
                                SoundKind::StandWalkLow};
constexpr SoundKind kJogs[] = {SoundKind::CrouchJog, SoundKind::CrouchJogLow, SoundKind::StandJog,
                               SoundKind::StandJogLow};
constexpr SoundKind kSlight[] = {SoundKind::CrouchWalk, SoundKind::CrouchWalkLow, SoundKind::StandWalk,
                                 SoundKind::StandWalkLow, SoundKind::CrouchJog, SoundKind::CrouchJogLow,
                                 SoundKind::StandJog, SoundKind::StandJogLow, SoundKind::Landing, SoundKind::Door};
constexpr SoundKind kAll[] = {SoundKind::CrouchWalk, SoundKind::CrouchWalkLow, SoundKind::StandWalk,
                              SoundKind::StandWalkLow, SoundKind::CrouchJog, SoundKind::CrouchJogLow,
                              SoundKind::StandJog, SoundKind::StandJogLow, SoundKind::Landing, SoundKind::Door,
                              SoundKind::Voice, SoundKind::Break, SoundKind::Bang};

SoundPath Open(float distance) {
    SoundPath path;
    path.distance = distance;
    return path;
}

SoundPath Walled(float distance, int walls = 1) {
    SoundPath path = Open(distance);
    path.clear = false;
    path.walls = walls;
    return path;
}

// Nothing but a floor in between.
SoundPath Upstairs(float distance) {
    SoundPath path = Walled(distance, 0);
    path.floors = 1;
    path.otherFloor = true;
    return path;
}

SoundPath FromOutside(float distance) {
    SoundPath path = Walled(distance);
    path.outside = true;
    return path;
}

bool Plain(SoundKind kind, const SoundPath& path) { return HowHeard(kind, path).how == Hearing::Plain; }
bool Nothing(SoundKind kind, const SoundPath& path) { return HowHeard(kind, path).how == Hearing::Nothing; }

}  // namespace

TEST(hearing, steps_in_the_same_room_are_heard_and_fade) {
    const Heard near = HowHeard(SoundKind::StandJog, Open(700));
    CHECK(near.how == Hearing::Plain);
    CHECK(near.known);
    CHECK(near.placed);
    CHECK_OP(near.distance, ==, 700.0f);
    const Heard far = HowHeard(SoundKind::StandJog, Open(1000));
    CHECK(far.how == Hearing::Faint);
    CHECK(!far.known);
    CHECK(!far.placed);
    CHECK(Nothing(SoundKind::StandJog, Open(1300)));
    CHECK(Nothing(SoundKind::CrouchJog, Open(700)));
    CHECK(Plain(SoundKind::CrouchJog, Open(350)));
}

TEST(hearing, the_faster_they_go_the_further_off_their_steps_are_heard) {
    // As the game has the speeds: cm/s, the walk key held or not, crouched or not, at low ready or not.
    struct Way {
        float speed;
        bool walking, crouched, low;
    };
    constexpr Way kWays[] = {{48, true, true, false},   {57.6f, true, true, true},  {96, true, false, false},
                             {115.2f, true, false, true}, {120, false, true, false}, {144, false, true, true},
                             {240, false, false, false}, {288, false, false, true}};
    for (std::size_t i = 0; i < std::size(kWays); ++i) {
        const Way& way = kWays[i];
        const SoundKind kind = StepKind(way.crouched, way.low, way.speed, way.walking);
        CHECK(kind == kSteps[i]);
        CHECK(IsWalk(kind) == way.walking);
        const SoundReach reach = ReachThrough(kind, Open(0));
        CHECK_OP(reach.plain, >, 0.0f);
        CHECK_OP(reach.faint, >, reach.plain);
        if (i == 0) continue;
        CHECK_OP(way.speed, >, kWays[i - 1].speed);
        const SoundReach slower = ReachThrough(kSteps[i - 1], Open(0));
        CHECK_OP(reach.plain, >, slower.plain);
        CHECK_OP(reach.faint, >, slower.faint);
    }
    // Slowed by a wound, or just setting off, it is still a jog: the key says so, not the speed.
    CHECK(StepKind(false, false, 60, false) == SoundKind::StandJog);
}

TEST(hearing, of_the_ai_their_speed_tells_how_they_go) {
    CHECK(StepKind(false, false, 150) == SoundKind::StandWalk);   // the game's walk, with a rifle
    CHECK(StepKind(false, false, 200) == SoundKind::StandWalk);   // ...sidestepping
    CHECK(StepKind(false, true, 170) == SoundKind::StandWalkLow);
    CHECK(StepKind(false, false, 240) == SoundKind::StandJog);    // held to your jog, gun up
    CHECK(StepKind(false, false, 300) == SoundKind::StandJogLow);
    CHECK(StepKind(false, false, 416) == SoundKind::StandJogLow);
    CHECK(StepKind(true, false, 75) == SoundKind::CrouchWalk);
    CHECK(StepKind(true, false, 120) == SoundKind::CrouchJog);
    CHECK(StepKind(true, false, 150) == SoundKind::CrouchJogLow);
}

TEST(hearing, a_walk_is_not_heard_through_any_wall_and_every_jog_through_one) {
    for (const SoundKind kind : kWalks) {
        for (float distance = 0; distance < 600; distance += 10) {
            SoundPath door = Walled(distance, 0);
            door.doors = 1;
            for (const SoundPath& path : {Walled(distance), Walled(distance, 2), Upstairs(distance), door}) {
                CHECK(Nothing(kind, path));
                CHECK(!HowHeard(kind, path).known);
            }
            // Furniture is no wall.
            CHECK(HowHeard(kind, Walled(distance, 0)).how == HowHeard(kind, Open(distance)).how);
        }
        CHECK_OP(ReachThrough(kind, Walled(0)).faint, ==, 0.0f);
    }
    float last = 0;
    for (const SoundKind kind : kJogs) {
        const SoundReach reach = ReachThrough(kind, Walled(0));
        CHECK_OP(reach.plain, >, last);  // the faster, the further
        CHECK(Plain(kind, Walled(reach.plain - 1)));
        last = reach.plain;
    }
}

TEST(hearing, the_fastest_jog_in_the_next_room_still_counts) {
    const Heard next = HowHeard(SoundKind::StandJogLow, Walled(590));
    CHECK(next.how == Hearing::Plain);
    CHECK(next.known);
    CHECK(next.placed);
    CHECK_NEAR(next.distance, 1180, 0.01);
}

TEST(hearing, steps_outside_the_house_are_not_next_door) {
    // Jogging past, three metres from the wall.
    CHECK(!HowHeard(SoundKind::StandJog, FromOutside(400)).known);
    CHECK(Nothing(SoundKind::StandJog, FromOutside(500)));
    // At low ready: heard at the wall, a rumour further off, nothing across the yard.
    CHECK(Plain(SoundKind::StandJogLow, FromOutside(390)));
    CHECK(HowHeard(SoundKind::StandJogLow, FromOutside(550)).how == Hearing::Faint);
    CHECK(Nothing(SoundKind::StandJogLow, FromOutside(700)));
}

TEST(hearing, nobody_can_place_a_step_beyond_a_floor_or_an_outer_wall) {
    for (const SoundKind kind : kSlight) {
        for (float distance = 0; distance < 1500; distance += 50) {
            CHECK(!HowHeard(kind, Upstairs(distance)).placed);
            CHECK(!HowHeard(kind, FromOutside(distance)).placed);
        }
    }
    // Through an open door or a stairwell there is nothing in the way.
    SoundPath seen = Upstairs(300);
    seen.outside = true;
    seen.clear = true;
    CHECK(HowHeard(SoundKind::StandJogLow, seen).placed);
}

TEST(hearing, more_in_between_never_brings_it_nearer) {
    for (const SoundKind kind : kAll) {
        for (float distance = 0; distance < 8000; distance += 100) {
            SoundPath both = Upstairs(distance);
            both.outside = true;
            both.walls = 1;
            const float open = SoundDistance(kind, Open(distance)), wall = SoundDistance(kind, Walled(distance));
            CHECK_OP(open, <=, wall);
            CHECK_OP(wall, <=, SoundDistance(kind, Upstairs(distance)));
            CHECK_OP(wall, <=, SoundDistance(kind, FromOutside(distance)));
            CHECK_OP(SoundDistance(kind, Upstairs(distance)), <=, SoundDistance(kind, both));
        }
    }
}

TEST(hearing, with_nothing_in_the_way_a_shot_or_a_door_broken_in_is_known_however_far) {
    for (const SoundKind kind : {SoundKind::Break, SoundKind::Bang}) {
        const Heard far = HowHeard(kind, Open(9000));
        CHECK(far.known);
        CHECK(far.how == Hearing::Faint);
        CHECK(!far.placed);
        CHECK_OP(far.distance, ==, 9000.0f);
        CHECK(Plain(kind, Open(1900)));
    }
}

TEST(hearing, a_shot_goes_through_a_wall_or_two_and_a_kicked_door_less_far) {
    CHECK(Plain(SoundKind::Bang, Walled(1300)));
    CHECK(Plain(SoundKind::Break, Walled(1300)));
    const Heard shot = HowHeard(SoundKind::Bang, Walled(2500, 2));
    CHECK(shot.how == Hearing::Faint);
    CHECK(shot.known);
    CHECK(Nothing(SoundKind::Bang, Walled(2700, 2)));
    // A door going in the other end of the house: they are wary, and no more.
    const Heard kick = HowHeard(SoundKind::Break, Walled(1200, 2));
    CHECK(kick.how == Hearing::Faint);
    CHECK(!kick.known);
    CHECK(Nothing(SoundKind::Break, Walled(1400, 2)));
}

TEST(hearing, every_further_wall_and_floor_takes_more_until_nothing_is_left) {
    int last = 0;
    for (const SoundKind kind : {SoundKind::CrouchWalk, SoundKind::StandWalkLow, SoundKind::CrouchJog,
                                 SoundKind::StandJog, SoundKind::StandJogLow, SoundKind::Voice, SoundKind::Break,
                                 SoundKind::Bang}) {
        int silent = 0;
        for (int walls = 1; walls <= 20; ++walls) {
            const auto one = [walls](float distance) { return walls > 1 ? Walled(distance, walls - 1) : Open(distance); };
            const SoundReach before = ReachThrough(kind, one(0)), now = ReachThrough(kind, Walled(0, walls));
            CHECK_OP(SoundDistance(kind, Walled(500, walls)), >, SoundDistance(kind, one(500)));
            if (now.faint > 0) {
                CHECK_OP(silent, ==, 0);
                CHECK_OP(now.plain, <, before.plain);
                CHECK_OP(now.faint, <, before.faint);
                CHECK(Plain(kind, Walled(now.plain - 1, walls)));
                CHECK(!Plain(kind, Walled(now.plain + 1, walls)));
                CHECK(!Nothing(kind, Walled(now.faint - 1, walls)));
                CHECK(Nothing(kind, Walled(now.faint + 1, walls)));
            } else {
                if (silent == 0) silent = walls;
                CHECK(Nothing(kind, Walled(0, walls)));  // not even right behind them
            }
        }
        CHECK_OP(silent, >, 0);
        CHECK_OP(silent, >=, last);  // the louder, the more it takes
        last = silent;
    }
    CHECK(Nothing(SoundKind::StandWalkLow, Walled(50)));
    CHECK(Nothing(SoundKind::CrouchJog, Walled(50, 2)));
    CHECK(Nothing(SoundKind::StandJog, Walled(50, 3)));
    CHECK(!Nothing(SoundKind::Bang, Walled(50, 3)));
    CHECK(Nothing(SoundKind::Bang, Walled(50, 9)));
}

TEST(hearing, a_floor_is_no_less_than_a_wall) {
    for (const SoundKind kind : kAll) {
        SoundPath two = Upstairs(300);
        two.floors = 2;
        CHECK_OP(SoundDistance(kind, Upstairs(300)), >=, SoundDistance(kind, Walled(300)));
        CHECK_OP(SoundDistance(kind, two), >, SoundDistance(kind, Upstairs(300)));
        // The storey itself is not charged for a second time.
        SoundPath stairwell = Walled(300);
        stairwell.otherFloor = true;
        CHECK_OP(SoundDistance(kind, stairwell), ==, SoundDistance(kind, Walled(300)));
    }
}

TEST(hearing, nobody_places_what_comes_through_two_walls_or_a_floor) {
    for (const SoundKind kind : kAll) {
        for (float distance = 0; distance < 2500; distance += 50) {
            for (int walls = 2; walls < 6; ++walls) CHECK(!HowHeard(kind, Walled(distance, walls)).placed);
            CHECK(!HowHeard(kind, Upstairs(distance)).placed);
            SoundPath wallAndDoor = Walled(distance);
            wallAndDoor.doors = 1;
            CHECK(!HowHeard(kind, wallAndDoor).placed);
            SoundPath guessed = Walled(distance);
            guessed.guessed = true;
            CHECK(!HowHeard(kind, guessed).placed);
            CHECK(HowHeard(kind, guessed).how == HowHeard(kind, Walled(distance)).how);
        }
        // Through one, a jog, a door or a voice; what carries from far away through walls is not, and a
        // walk is not heard.
        const bool loud = kind == SoundKind::Break || kind == SoundKind::Bang;
        CHECK(HowHeard(kind, Walled(100)).placed == (!loud && !IsWalk(kind)));
        CHECK(HowHeard(kind, Open(100)).placed);
        CHECK(HowHeard(kind, Walled(100, 0)).placed);  // furniture
    }
}

TEST(hearing, a_kick_or_a_shot_beyond_a_wall_is_heard_and_not_placed) {
    for (const SoundKind kind : {SoundKind::Break, SoundKind::Bang}) {
        for (float distance = 50; distance <= 1300; distance += 50) {
            const Heard next = HowHeard(kind, Walled(distance));
            CHECK(next.how == Hearing::Plain && next.known && !next.placed);
            SoundPath door = Walled(distance, 0);
            door.doors = 1;  // some other door: its own is not in its way
            CHECK(!HowHeard(kind, door).placed);
            CHECK(HowHeard(kind, Open(distance)).placed);
        }
    }
}

TEST(hearing, a_shut_door_counts_and_what_is_no_wall_does_not) {
    for (const SoundKind kind : kAll) {
        SoundPath door = Walled(400, 0);
        door.doors = 1;
        CHECK_OP(SoundDistance(kind, door), >, SoundDistance(kind, Open(400)));
        CHECK_OP(SoundDistance(kind, door), <=, SoundDistance(kind, Walled(400)));
        CHECK_NEAR(WallsBetween(door), GetTuning().hearing.shutDoor, 0.001);
        // Furniture, glass, a friend.
        const SoundPath screened = Walled(400, 0);
        CHECK_OP(SoundDistance(kind, screened), ==, 400.0f);
        CHECK_OP(WallsBetween(screened), ==, 0.0f);
    }
    harness::DefaultTuningAfter restore;
    Tuning tuning;
    tuning.hearing.shutDoor = 0;
    SetTuning(tuning);
    SoundPath door = Walled(400, 0);
    door.doors = 1;
    CHECK_OP(SoundDistance(SoundKind::StandJog, door), ==, 400.0f);
    door.distance = 250;
    CHECK(Plain(SoundKind::StandWalk, door));  // as if it were open, for a walk too
}

TEST(hearing, a_yell_past_furniture_is_heard_as_in_the_open_and_frightens_as_it_did) {
    for (float distance = 0; distance < 4000; distance += 50) {
        for (const float background : {1.0f, 2.5f}) {
            SoundPath open = Open(distance), table = Walled(distance, 0);
            open.background = table.background = background;
            const Heard one = HowHeard(SoundKind::Voice, open), other = HowHeard(SoundKind::Voice, table);
            CHECK(one.how == other.how && one.known == other.known);
            CHECK_OP(one.distance, ==, other.distance);
            // What it does to them was tuned with anything in the way counting as a wall.
            CHECK_OP(ScareDistance(one), ==, one.distance);
            CHECK_OP(ScareDistance(other), ==, 2 * other.distance);
        }
        const Heard wall = HowHeard(SoundKind::Voice, Walled(distance));
        CHECK_OP(ScareDistance(wall), ==, wall.distance);
    }
    CHECK(Plain(SoundKind::Voice, Walled(1900, 0)));
}

TEST(hearing, with_a_clear_line_what_else_is_known_of_the_way_makes_no_difference) {
    for (const SoundKind kind : kAll) {
        for (float distance = 0; distance < 8000; distance += 250) {
            SoundPath odd = Open(distance);
            odd.walls = 4;
            odd.floors = 2;
            odd.doors = 1;
            odd.otherFloor = odd.outside = true;
            const Heard one = HowHeard(kind, odd), other = HowHeard(kind, Open(distance));
            CHECK_OP(one.distance, ==, distance);
            CHECK(one.how == other.how && one.known == other.known && one.placed == other.placed);
        }
    }
}

TEST(hearing, a_blast_is_felt_less_behind_every_wall) {
    CHECK_OP(BlastDistance(Open(300)), ==, 300.0f);
    CHECK_OP(BlastDistance(Walled(300, 0)), ==, 600.0f);  // whatever it is: behind something
    CHECK_OP(BlastDistance(Walled(300)), ==, 600.0f);
    CHECK_OP(BlastDistance(Walled(300, 2)), ==, 1200.0f);
    CHECK_OP(BlastDistance(Upstairs(300)), ==, 600.0f);
}

TEST(hearing, a_shout_carries_further_than_a_door) {
    CHECK(Plain(SoundKind::Voice, FromOutside(900)));
    CHECK(!HowHeard(SoundKind::Voice, Walled(1200)).known);
    CHECK(Plain(SoundKind::Voice, Open(1900)));
    CHECK(Plain(SoundKind::Door, Walled(450)));
    CHECK(!HowHeard(SoundKind::Door, FromOutside(450)).known);
    CHECK(Nothing(SoundKind::Door, FromOutside(1200)));
}

TEST(hearing, noise_round_them_drowns_it) {
    for (const SoundKind kind : kAll) {
        SoundPath path = Walled(300);
        const float quiet = SoundDistance(kind, path);
        path.background = 2;
        // A bang this near is louder than what is round them.
        const bool loud = kind == SoundKind::Bang || kind == SoundKind::Break;
        CHECK_NEAR(SoundDistance(kind, path), loud ? quiet : 2 * quiet, 0.01);
        path.background = 0;  // never better than quiet
        CHECK_NEAR(SoundDistance(kind, path), quiet, 0.01);
    }
}

namespace {

// `path` as it sounds beside the speakers.
SoundPath InMusic(SoundPath path) {
    path.background = MusicBackground(Open(0));
    return path;
}

}  // namespace

TEST(hearing, music_is_loud_at_the_speakers_and_gone_in_the_street) {
    CHECK_OP(MusicLoudness(Open(0)), ==, 1.0f);
    CHECK_OP(MusicLoudness(Open(900)), ==, 1.0f);  // the whole of a dance floor
    CHECK_OP(MusicLoudness(Open(6000)), ==, 0.0f);
    CHECK_OP(MusicLoudness(FromOutside(2000)), ==, 0.0f);
    // The next room still has it loud, one further away less, and it never grows with distance.
    CHECK_OP(MusicLoudness(Walled(1000)), >, 0.7f);
    CHECK_OP(MusicLoudness(Walled(2000)), <, 0.5f);
    CHECK_OP(MusicLoudness(Upstairs(1500)), <, MusicLoudness(Walled(1500)));
    CHECK_OP(MusicLoudness(Walled(1000, 2)), <, MusicLoudness(Walled(1000)));
    CHECK_OP(MusicLoudness(Walled(1000, 3)), ==, 0.0f);
    for (float distance = 0; distance < 7000; distance += 100) {
        CHECK_OP(MusicLoudness(Open(distance + 100)), <=, MusicLoudness(Open(distance)));
        CHECK_OP(MusicLoudness(Walled(distance)), <=, MusicLoudness(Open(distance)));
    }
    CHECK_OP(MusicBackground(Open(0)), ==, GetTuning().hearing.music);
    CHECK_OP(MusicBackground(Open(6000)), ==, 1.0f);
    // What other noise there is does not come into it.
    SoundPath noisy = Open(2000);
    noisy.background = 5;
    CHECK_OP(MusicLoudness(noisy), ==, MusicLoudness(Open(2000)));
}

TEST(hearing, music_drowns_steps_and_doors) {
    // Heard plainly in the quiet, not at all beside the speakers.
    CHECK(Plain(SoundKind::StandJog, Open(700)));
    CHECK(Nothing(SoundKind::StandJog, InMusic(Open(700))));
    CHECK(Plain(SoundKind::StandJogLow, Walled(500)));
    CHECK(Nothing(SoundKind::StandJogLow, InMusic(Walled(500))));
    CHECK(Plain(SoundKind::Door, Open(900)));
    CHECK(Nothing(SoundKind::Door, InMusic(Open(900))));
    // Right behind them they still are.
    CHECK(Plain(SoundKind::StandJog, InMusic(Open(250))));
    CHECK(Plain(SoundKind::StandJogLow, InMusic(Open(400))));
    CHECK(Plain(SoundKind::Door, InMusic(Open(300))));
}

TEST(hearing, music_deafens_nobody_to_a_shot_or_a_door_broken_in) {
    for (const SoundKind kind : {SoundKind::Break, SoundKind::Bang}) {
        for (float distance = 0; distance <= 1000; distance += 100) {
            for (const SoundPath& path : {Open(distance), Walled(distance), Upstairs(distance), FromOutside(distance)}) {
                const Heard heard = HowHeard(kind, InMusic(path));
                CHECK(heard.how == Hearing::Plain);
                CHECK(heard.known);
                CHECK_OP(heard.distance, ==, HowHeard(kind, path).distance);  // it frightens as it does without
            }
        }
        // Across the building it is lost, and only while the music plays.
        CHECK(HowHeard(kind, InMusic(Open(2500))).known);
        const Heard far = HowHeard(kind, InMusic(Open(4000)));
        CHECK(far.how == Hearing::Nothing);
        CHECK(!far.known);
        CHECK(HowHeard(kind, Open(4000)).known);
    }
    CHECK(HowHeard(SoundKind::Bang, Walled(2500)).known);
    CHECK(Nothing(SoundKind::Bang, InMusic(Walled(2500))));
}

TEST(hearing, a_shout_close_by_does_over_music_what_it_does_without) {
    // The stress of being shouted at goes by how far off the shout sounds.
    for (float distance = 0; distance <= 1000; distance += 50) {
        const Heard quiet = HowHeard(SoundKind::Voice, Open(distance));
        const Heard loud = HowHeard(SoundKind::Voice, InMusic(Open(distance)));
        CHECK_OP(loud.distance, ==, quiet.distance);
        CHECK(loud.how == quiet.how);
        CHECK(loud.known && loud.placed);
        for (const Skill skill : {Skill::Untrained, Skill::Trained, Skill::Elite}) {
            CHECK_OP(ApplyStress(0.3f, StressEvent::ShoutedAt, loud.distance, skill), ==,
                     ApplyStress(0.3f, StressEvent::ShoutedAt, quiet.distance, skill));
        }
    }
    // From there on it carries less far, with no jump, and through a wall much less.
    CHECK_NEAR(SoundDistance(SoundKind::Voice, InMusic(Open(1010))), 1025, 0.1);
    CHECK(Plain(SoundKind::Voice, Open(1900)));
    CHECK(Nothing(SoundKind::Voice, InMusic(Open(1900))));
    CHECK(Plain(SoundKind::Voice, Walled(700)));
    CHECK(Nothing(SoundKind::Voice, InMusic(Walled(700))));
}

TEST(hearing, with_the_music_off_or_its_strength_at_one_nothing_changes) {
    harness::DefaultTuningAfter restore;
    Tuning tuning;
    tuning.hearing.music = 1;
    SetTuning(tuning);
    CHECK_OP(MusicBackground(Open(0)), ==, 1.0f);
    for (const SoundKind kind : kAll) {
        for (float distance = 0; distance < 9000; distance += 100) {
            for (const SoundPath& path : {Open(distance), Walled(distance), Upstairs(distance), FromOutside(distance)}) {
                const Heard with = HowHeard(kind, InMusic(path)), without = HowHeard(kind, path);
                CHECK_OP(with.distance, ==, without.distance);
                CHECK(with.how == without.how);
                CHECK(with.known == without.known);
            }
        }
    }
}

TEST(hearing, how_far_music_reaches_is_a_setting) {
    harness::DefaultTuningAfter restore;
    Tuning tuning;
    tuning.hearing.music = 4;
    tuning.hearing.musicNearCm = 500;
    tuning.hearing.musicFarCm = 500;  // no fading: there or not
    tuning.hearing.overMusicCm = 0;
    SetTuning(tuning);
    CHECK_OP(MusicBackground(Open(500)), ==, 4.0f);
    CHECK_OP(MusicBackground(Open(501)), ==, 1.0f);
    CHECK_OP(SoundDistance(SoundKind::Voice, InMusic(Open(100))), ==, 400.0f);
}

TEST(hearing, the_ranges_are_settings) {
    harness::DefaultTuningAfter restore;
    Tuning tuning;
    tuning.hearing.wall = 1;
    tuning.hearing.outside = 1;
    tuning.hearing.stepsCm = {1, 2, 3, 4, 5, 6, 800, 500};
    SetTuning(tuning);
    CHECK(Plain(SoundKind::StandJog, FromOutside(790)));
    CHECK(!Plain(SoundKind::StandJogLow, Open(510)));
}
