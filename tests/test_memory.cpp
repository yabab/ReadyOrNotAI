#include "harness.h"

using namespace neoai;

namespace {

constexpr ActorId kThreat = 7;
const Vec3 kSelf{0, 0, 0};
const Vec3 kNorth{1, 0, 0};           // the direction the actor faces in these tests
const Vec3 kAhead{800, 0, 0};
const Vec3 kBehind{-800, 0, 0};

Stimulus Seen(Vec3 where, double time, ActorId id = kThreat) {
    Stimulus s;
    s.source = id;
    s.sense = Sense::Sight;
    s.location = where;
    s.time = time;
    return s;
}

Stimulus Heard(Vec3 where, double time, Noise noise = Noise::Footstep, ActorId id = kThreat) {
    Stimulus s = Seen(where, time, id);
    s.sense = Sense::Hearing;
    s.noise = noise;
    return s;
}

float SurpriseAt(const Memory& m, Vec3 from, double now) {
    return m.Surprise(kThreat, kSelf, kNorth, from, now);
}

}  // namespace

TEST(memory, a_stranger_behind_is_the_biggest_shock) {
    const Memory m;
    CHECK_NEAR(SurpriseAt(m, kAhead, 10), 0.6, 1e-5);
    CHECK_NEAR(SurpriseAt(m, kBehind, 10), 1.0, 1e-5);
    CHECK_OP(SurpriseAt(m, {0, 800, 0}, 10), >, SurpriseAt(m, kAhead, 10));
    CHECK_OP(SurpriseAt(m, {0, 800, 0}, 10), <, SurpriseAt(m, kBehind, 10));
}

TEST(memory, a_watched_threat_is_no_surprise) {
    Memory m;
    for (int i = 0; i <= 120; ++i) m.Observe(Seen(kAhead, 10 + i / 60.0));  // 60 Hz sightings
    CHECK_OP(SurpriseAt(m, kAhead, 12), <, 0.05f);
}

TEST(memory, history_reaches_back_through_per_frame_sightings) {
    const harness::DefaultTuningAfter restore;
    Tuning t;
    t.surprise.reactionSeconds = 2.5f;        // the longest the parser allows
    SetTuning(t);
    for (double rate : {30.0, 60.0, 240.0}) {
        Memory m;
        for (int i = 0; i <= static_cast<int>(20 * rate); ++i)
            m.Observe(Seen(kAhead, 1000 + i / rate));
        CHECK_OP(SurpriseAt(m, kAhead, 1020), <, 0.05f);
    }
}

TEST(memory, sustained_gunfire_keeps_people_on_edge) {
    Memory m;
    for (int i = 0; i <= 600; ++i) m.Observe(Heard(kAhead, 10 + i / 60.0, Noise::Gunshot, 99));
    CHECK_OP(m.Alertness(19.4), >, 0.95f);
}

TEST(memory, the_sighting_that_surprises_does_not_erase_the_surprise) {
    Memory m;
    m.Observe(Seen(kBehind, 10));
    CHECK_NEAR(SurpriseAt(m, kBehind, 10), 1.0, 1e-5);
    CHECK_NEAR(SurpriseAt(m, kBehind, 10.3), 1.0, 1e-5);
    CHECK_OP(SurpriseAt(m, kBehind, 11.5), <, 0.5f);  // by now it has sunk in
}

TEST(memory, knowing_about_a_threat_behind_softens_it) {
    Memory m;
    m.Observe(Heard(kBehind, 10));
    const float surprise = SurpriseAt(m, kBehind, 12);
    CHECK_OP(surprise, >, 0.2f);
    CHECK_OP(surprise, <, 0.45f);
}

TEST(memory, expecting_the_wrong_direction_is_still_a_surprise) {
    Memory m;
    m.Observe(Heard(kAhead, 10));
    CHECK_OP(SurpriseAt(m, kBehind, 12), >, 0.85f);
    CHECK_OP(SurpriseAt(m, kAhead, 12), <, 0.15f);
}

TEST(memory, expectation_fades) {
    Memory m;
    m.Observe(Seen(kAhead, 10));
    float previous = 0;
    for (double now = 11; now <= 61; now += 5) {
        const float surprise = SurpriseAt(m, kAhead, now);
        CHECK_OP(surprise, >=, previous);
        previous = surprise;
    }
    CHECK_OP(previous, >, 0.55f);
}

TEST(memory, gunfire_puts_people_on_edge) {
    Memory calm;
    Memory edgy;
    edgy.Observe(Heard({5000, 0, 0}, 8, Noise::Gunshot, 99));
    CHECK_OP(edgy.Alertness(10), >, 0.8f);
    CHECK_OP(edgy.Alertness(200), <, 0.01f);
    CHECK_OP(calm.Alertness(10), ==, 0.0f);
    CHECK_OP(SurpriseAt(edgy, kBehind, 10), <, SurpriseAt(calm, kBehind, 10));
    CHECK_OP(SurpriseAt(edgy, kBehind, 10), >, 0.7f);
}

TEST(memory, whoever_is_caught_at_once_is_still_surprised) {
    // A kick at 10 s, then the officer: the noise told them where, too late to help.
    Memory m;
    m.Observe(Heard(kAhead, 10, Noise::Door));
    m.Alarm(10, true);
    CHECK(!m.Mustered(10.5));
    CHECK_NEAR(SurpriseAt(m, kAhead, 10.5), 0.6, 1e-5);
    CHECK_NEAR(SurpriseAt(m, kAhead, 12.9), 0.6, 1e-5);
    CHECK_NEAR(SurpriseAt(m, kBehind, 11), 1.0, 1e-5);
}

TEST(memory, given_the_muster_time_they_are_braced) {
    Memory m;
    m.Alarm(10, true);
    CHECK(m.Mustered(13.1));
    CHECK_NEAR(SurpriseAt(m, kAhead, 13.1), 0.0, 1e-5);
    CHECK_NEAR(SurpriseAt(m, kAhead, 25), 0.0, 1e-5);
    // Braced for what they face, not for their back.
    CHECK_NEAR(SurpriseAt(m, kBehind, 15), 1.0, 1e-5);
    CHECK_OP(SurpriseAt(m, {0, 800, 0}, 15), >, 0.1f);
    CHECK_OP(SurpriseAt(m, {0, 800, 0}, 15), <, 0.6f);

    const harness::DefaultTuningAfter restore;
    Tuning t;
    t.surprise.musterSeconds = 8;
    SetTuning(t);
    CHECK_NEAR(SurpriseAt(m, kAhead, 15), 0.6, 1e-5);
}

TEST(memory, more_signs_do_not_put_the_muster_off) {
    Memory m;
    for (double t = 10; t <= 16; t += 0.5) m.Alarm(t, true);
    CHECK(m.Mustered(16));
    CHECK_NEAR(SurpriseAt(m, kAhead, 16), 0.0, 1e-5);
}

TEST(memory, a_bang_after_only_quiet_signs_starts_the_time_over) {
    Memory m;
    m.Alarm(10, false);             // footsteps outside
    CHECK(m.Mustered(14));
    m.Alarm(16, true);              // then the door goes in
    CHECK(!m.Mustered(17));
    CHECK_NEAR(SurpriseAt(m, kAhead, 17), 0.6, 1e-5);
    CHECK(m.Mustered(19.1));
    m.Alarm(20, true);              // the next bang finds them ready
    CHECK(m.Mustered(20.5));
}

TEST(memory, a_long_quiet_ends_the_alarm) {
    Memory m;
    CHECK(!m.Mustered(10));
    m.Alarm(10, true);
    CHECK(m.Mustered(40));
    CHECK(!m.Mustered(41));
    CHECK_NEAR(SurpriseAt(m, kAhead, 100), 0.6, 1e-5);
    m.Alarm(100, false);
    CHECK_NEAR(SurpriseAt(m, kAhead, 101), 0.6, 1e-5);
    CHECK(m.Mustered(103.1));
}

TEST(memory, nothing_is_mustered_while_stunned) {
    Memory m;
    m.Alarm(10, true);
    for (int i = 0; i <= 50; ++i) m.Stun(20 + i * 0.1);   // flashed from 20 to 25 s
    CHECK(!m.Mustered(25.5));
    CHECK_NEAR(SurpriseAt(m, kAhead, 27), 0.6, 1e-5);
    CHECK(m.Mustered(28.1));

    // Being stunned is a sign in itself.
    Memory other;
    other.Stun(5);
    CHECK(!other.Mustered(6));
    CHECK(other.Mustered(8.1));
}

TEST(memory, a_blast_from_nowhere_alarms_and_puts_them_on_edge) {
    Memory m;
    m.Startle(10);
    CHECK_OP(m.Alertness(10), >, 0.99f);
    CHECK_NEAR(SurpriseAt(m, kAhead, 11), 0.6, 1e-5);   // its own noise is no warning
    CHECK(m.Mustered(13.1));
    CHECK(m.Contacts(11).empty());                      // and it places nobody
}

TEST(memory, records_what_was_sensed) {
    Memory m;
    m.Observe(Heard(kAhead, 10));
    auto c = m.Recall(kThreat, 10);
    CHECK(c.has_value());
    CHECK_OP(c->lastSeen, ==, -1.0);
    CHECK_OP(c->lastHeard, ==, 10.0);
    CHECK(!c->hostile);

    m.Observe(Seen(kAhead, 11));
    c = m.Recall(kThreat, 11);
    CHECK_OP(c->lastSeen, ==, 11.0);
    CHECK_OP(c->lastHeard, ==, 10.0);

    Stimulus hurt = Seen(kAhead, 12);
    hurt.sense = Sense::Damage;
    m.Observe(hurt);
    CHECK(m.Recall(kThreat, 12)->hostile);
    CHECK(!m.Recall(12345, 12).has_value());
}

TEST(memory, uncertainty_grows_and_memories_expire) {
    Memory m;
    m.Observe(Seen(kAhead, 10));
    const float fresh = m.Recall(kThreat, 10)->uncertaintyRadius;
    const float later = m.Recall(kThreat, 15)->uncertaintyRadius;
    CHECK_OP(fresh, <, 50.0f);
    CHECK_NEAR(later, fresh + 500, 1);
    CHECK_OP(m.Recall(kThreat, 100)->uncertaintyRadius, <=, 2000.0f);
    CHECK(!m.Recall(kThreat, 1000).has_value());
    CHECK(m.Contacts(1000).empty());
}

TEST(memory, hearing_is_vaguer_with_distance) {
    Memory m;
    Stimulus near = Heard(kAhead, 10, Noise::Gunshot, 1);
    near.distance = 200;
    Stimulus far = Heard(kAhead, 10, Noise::Gunshot, 2);
    far.distance = 4000;
    m.Observe(near);
    m.Observe(far);
    CHECK_OP(m.Recall(2, 10)->uncertaintyRadius, >, m.Recall(1, 10)->uncertaintyRadius + 300);
}

TEST(memory, a_footstep_does_not_blur_a_sighting) {
    Memory m;
    m.Observe(Seen(kAhead, 10));
    m.Observe(Heard({850, 40, 0}, 10.2));
    auto c = m.Recall(kThreat, 10.2);
    CHECK_OP(c->believedLocation.x, ==, kAhead.x);
    CHECK_OP(c->uncertaintyRadius, <, 60.0f);

    // A sound somewhere it cannot be means they have moved.
    m.Observe(Heard(kBehind, 10.4));
    c = m.Recall(kThreat, 10.4);
    CHECK_OP(c->believedLocation.x, ==, kBehind.x);
}

TEST(memory, a_place_is_known_to_come_from_a_sound) {
    Memory m;
    m.Observe(Seen(kAhead, 10));
    CHECK(!m.Recall(kThreat, 10)->byEar);
    m.Observe(Heard({850, 40, 0}, 10.2));  // agrees: still where they were seen
    CHECK(!m.Recall(kThreat, 10.2)->byEar);
    m.Observe(Heard(kBehind, 10.4));  // moved
    CHECK(m.Recall(kThreat, 10.4)->byEar);
    Memory friendly;
    friendly.Receive(*m.Recall(kThreat, 10.4), 11);
    CHECK(friendly.Recall(kThreat, 11)->byEar);
    m.Observe(Seen(kBehind, 10.6));
    CHECK(!m.Recall(kThreat, 10.6)->byEar);
}

TEST(memory, a_sound_worth_no_shot_is_known_as_such) {
    Memory m;
    m.Observe(Seen(kAhead, 10));
    CHECK(m.Recall(kThreat, 10)->placed);
    CHECK_OP(m.Recall(kThreat, 10)->lastPlaced, <, 0);
    Stimulus upstairs = Heard(kBehind, 10.4);
    upstairs.placed = false;
    m.Observe(upstairs);
    auto c = m.Recall(kThreat, 10.4);
    CHECK(c->byEar && !c->placed);
    CHECK_NEAR(c->lastHeard, 10.4, 1e-9);
    CHECK_OP(c->lastPlaced, <, 0);
    CHECK_OP(c->seenLocation.x, ==, kAhead.x);  // where they were in view is not forgotten for it
    CHECK_NEAR(c->lastSeen, 10, 1e-9);
    Memory friendly;
    friendly.Receive(*c, 11);
    CHECK(!friendly.Recall(kThreat, 11)->placed);

    m.Observe(Heard(kBehind, 10.6));  // a clearer one
    c = m.Recall(kThreat, 10.6);
    CHECK(c->byEar && c->placed);
    CHECK_NEAR(c->lastPlaced, 10.6, 1e-9);
    m.Observe(Seen(kBehind, 10.8));
    c = m.Recall(kThreat, 10.8);
    CHECK(!c->byEar && c->placed);
    CHECK_OP(c->seenLocation.x, ==, kBehind.x);
}

TEST(memory, a_muffled_sound_that_agrees_changes_nothing) {
    Memory m;
    m.Observe(Seen(kAhead, 10));
    Stimulus muffled = Heard({850, 40, 0}, 10.2);
    muffled.placed = false;
    m.Observe(muffled);
    const auto c = m.Recall(kThreat, 10.2);
    CHECK(!c->byEar && c->placed);
    CHECK_OP(c->lastPlaced, <, 0);  // nor is it news to shoot on
}

TEST(memory, out_of_order_stimuli_do_not_rewind) {
    Memory m;
    m.Observe(Seen(kAhead, 10));
    m.Observe(Seen(kBehind, 9));
    CHECK_OP(m.Recall(kThreat, 10)->believedLocation.x, ==, kAhead.x);
}

TEST(memory, allies_share_what_they_know) {
    Memory scout;
    scout.Observe(Seen(kBehind, 10));
    Memory buddy;
    buddy.Receive(*scout.Recall(kThreat, 10.5), 10.5);

    const auto c = buddy.Recall(kThreat, 10.5);
    CHECK(c.has_value());
    CHECK_OP(c->lastSeen, ==, -1.0);       // never saw them personally
    CHECK_OP(c->lastReported, ==, 10.0);
    CHECK_OP(c->uncertaintyRadius, >, 200.0f);
    CHECK_OP(c->believedLocation.x, ==, kBehind.x);
    CHECK_OP(SurpriseAt(buddy, kBehind, 12), <, 0.45f);

    // News older than one's own sighting changes nothing.
    Memory watcher;
    watcher.Observe(Seen(kAhead, 11));
    watcher.Receive(*scout.Recall(kThreat, 11), 11);
    CHECK_OP(watcher.Recall(kThreat, 11)->believedLocation.x, ==, kAhead.x);

    // Passing a report back and forth does not keep it alive forever.
    for (double now = 20; now <= 200; now += 10) {
        if (auto mine = buddy.Recall(kThreat, now)) scout.Receive(*mine, now);
        if (auto theirs = scout.Recall(kThreat, now)) buddy.Receive(*theirs, now);
    }
    CHECK(!buddy.Recall(kThreat, 200).has_value());
    CHECK(!scout.Recall(kThreat, 200).has_value());
}

TEST(memory, contacts_are_newest_first_and_can_be_forgotten) {
    Memory m;
    m.Observe(Seen(kAhead, 10, 1));
    m.Observe(Seen(kAhead, 12, 2));
    m.Observe(Seen(kAhead, 11, 3));
    const auto all = m.Contacts(13);
    CHECK_OP(all.size(), ==, std::size_t{3});
    CHECK_OP(all[0].id, ==, ActorId{2});
    CHECK_OP(all[2].id, ==, ActorId{1});
    m.Forget(2);
    CHECK(!m.Recall(2, 13).has_value());
    CHECK_OP(m.Contacts(13).size(), ==, std::size_t{2});
    CHECK(m.Recall(1, 13).has_value());
    CHECK(m.Recall(3, 13).has_value());
}

TEST(memory, a_sound_is_placed_near_where_it_was_made) {
    const harness::DefaultTuningAfter restore;
    Stimulus shot = Heard(kAhead, 10, Noise::Gunshot);
    shot.distance = 800;
    const Tuning tuning;
    const float reach = (tuning.memory.gunshotRadius + tuning.memory.hearingDistanceError * shot.distance) *
                        tuning.memory.hearingScatter;
    float furthest = 0;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        const Vec3 at = HeardLocation(shot, seed);
        const float off = std::hypot(at.x - shot.location.x, at.y - shot.location.y);
        CHECK_OP(off, <=, reach + 0.01f);
        CHECK_NEAR(at.z, shot.location.z, 1e-4);  // the floor is known
        const Vec3 again = HeardLocation(shot, seed);
        CHECK(again.x == at.x && again.y == at.y);
        furthest = std::max(furthest, off);
    }
    CHECK_OP(furthest, >, 0.8f * reach);  // and it does use the room it has

    const Vec3 one = HeardLocation(shot, 1), other = HeardLocation(shot, 2);
    CHECK(one.x != other.x || one.y != other.y);
    CHECK_OP(std::hypot(one.x - kAhead.x, one.y - kAhead.y), >, 0.0f);
}

TEST(memory, only_sounds_are_misplaced_and_scatter_can_be_turned_off) {
    const harness::DefaultTuningAfter restore;
    for (const Stimulus& s : {Seen(kAhead, 10), [] {
             Stimulus hit = Seen(kAhead, 10);
             hit.sense = Sense::Damage;
             return hit;
         }()}) {
        const Vec3 at = HeardLocation(s, 42);
        CHECK(at.x == s.location.x && at.y == s.location.y);
    }
    Tuning t;
    t.memory.hearingScatter = 0;
    SetTuning(t);
    const Vec3 at = HeardLocation(Heard(kAhead, 10, Noise::Gunshot), 42);
    CHECK(at.x == kAhead.x && at.y == kAhead.y);
}

TEST(memory, a_late_noise_does_not_say_where_its_maker_has_got_to) {
    const Vec3 made{800, 0, 0}, maker{800, 900, 0};
    CHECK(TellsWhereTheyAreNow(maker, made, maker));              // their present place
    CHECK(TellsWhereTheyAreNow({800, 850, 60}, made, maker));     // something carried off with them
    CHECK(!TellsWhereTheyAreNow(made, made, maker));              // where the noise was
    CHECK(!TellsWhereTheyAreNow({860, 0, 0}, made, maker));       // the door or trap that made it
}

TEST(memory, a_maker_who_has_not_moved_gives_nothing_away) {
    const Vec3 at{800, 0, 0};
    CHECK(!TellsWhereTheyAreNow(at, at, at));
    CHECK(TellsWhereTheyAreNow(at, {800, 30, 0}, at));            // a single step is not theirs to know
}
