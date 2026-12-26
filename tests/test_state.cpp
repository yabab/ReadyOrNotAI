#include "harness.h"

using namespace neoai;

// The complaint: a whole team throwing flashbangs and yelling produced no stress at all.
TEST(state, a_dynamic_entry_stresses_without_a_shot_fired) {
    float stress = 0;
    stress = ApplyStress(stress, StressEvent::DoorBreached, 500, Skill::Amateur);
    for (int i = 0; i < 2; ++i)
        stress = ApplyStress(stress, StressEvent::FlashbangNearby, 400, Skill::Amateur);
    for (int i = 0; i < 5; ++i)
        stress = ApplyStress(stress, StressEvent::ShoutedAt, 500, Skill::Amateur);
    for (int i = 0; i < 4; ++i)
        stress = ApplyStress(stress, StressEvent::ScreamNearby, 600, Skill::Amateur);
    CHECK_OP(stress, >, 0.85f);
    CHECK_OP(stress, <=, 1.0f);
}

TEST(state, every_event_adds_stress_and_it_saturates) {
    for (int e = 0; e <= static_cast<int>(StressEvent::Surprised); ++e) {
        const auto event = static_cast<StressEvent>(e);
        CHECK_OP(ApplyStress(0.3f, event, 0, Skill::Trained), >, 0.3f);
        float stress = 0;
        for (int i = 0; i < 1000; ++i) stress = ApplyStress(stress, event, 0, Skill::Untrained);
        CHECK_OP(stress, >, 0.99f);
        CHECK_OP(stress, <=, 1.0f);
    }
}

TEST(state, stress_falls_off_with_distance) {
    float previous = 1;
    for (int d = 0; d <= 2000; d += 100) {
        const float s =
            ApplyStress(0, StressEvent::FlashbangNearby, static_cast<float>(d), Skill::Amateur);
        CHECK_OP(s, <=, previous);
        previous = s;
    }
    CHECK_OP(previous, ==, 0.0f);
}

TEST(state, training_resists_stress_and_recovers_faster) {
    float previous = 1;
    for (int k = 0; k < 5; ++k) {
        const float s = ApplyStress(0, StressEvent::ShotAt, 500, static_cast<Skill>(k));
        CHECK_OP(s, <, previous);
        previous = s;
    }
    CHECK_OP(DecayStress(0.8f, 30, Skill::Elite), <, DecayStress(0.8f, 30, Skill::Untrained));
}

TEST(state, decay_does_not_depend_on_the_frame_rate) {
    float stepped = 0.9f;
    for (int i = 0; i < 600; ++i) stepped = DecayStress(stepped, 1 / 60.0f, Skill::Trained);
    CHECK_NEAR(stepped, DecayStress(0.9f, 10, Skill::Trained), 1e-3);
    CHECK_NEAR(DecayStress(0.8f, 25, Skill::Trained), 0.4, 1e-5);
    CHECK_OP(DecayStress(0.5f, -5, Skill::Trained), ==, 0.5f);
}

TEST(state, morale) {
    float morale = 1;
    morale = ApplyMorale(morale, MoraleEvent::AllyDown, Skill::Amateur);
    CHECK_OP(morale, <, 0.75f);
    CHECK_OP(ApplyMorale(1, MoraleEvent::AllyDown, Skill::Elite), >,
             ApplyMorale(1, MoraleEvent::AllyDown, Skill::Untrained));
    CHECK_OP(ApplyMorale(0.5f, MoraleEvent::EnemyDown, Skill::Elite), ==,
             ApplyMorale(0.5f, MoraleEvent::EnemyDown, Skill::Untrained));
    for (int i = 0; i < 20; ++i)
        morale = ApplyMorale(morale, MoraleEvent::AllySurrendered, Skill::Untrained);
    CHECK_OP(morale, ==, 0.0f);
    CHECK_NEAR(RecoverMorale(morale, 120), 0.5, 1e-5);
}

TEST(state, suppression) {
    CHECK_OP(ApplySuppression(0, 500), ==, 0.0f);
    CHECK_OP(ApplySuppression(0, 10), >, ApplySuppression(0, 200));
    float s = 0;
    for (int i = 0; i < 10; ++i) s = ApplySuppression(s, 30);
    CHECK_OP(s, >, 0.9f);
    CHECK_NEAR(DecaySuppression(s, 2), s / 2, 1e-5);
}

TEST(state, surprise_and_stress_slow_reactions) {
    CHECK_OP(ReactionSeconds(1, 0, Skill::Trained), >, 2 * ReactionSeconds(0, 0, Skill::Trained));
    CHECK_OP(ReactionSeconds(0, 1, Skill::Trained), >, ReactionSeconds(0, 0, Skill::Trained));
    CHECK_OP(ReactionSeconds(0.5f, 0.5f, Skill::Untrained), >,
             ReactionSeconds(0.5f, 0.5f, Skill::Elite));
}

TEST(state, ammunition_is_counted_by_the_magazine) {
    Ammo gun(15, 2);
    CHECK_OP(gun.Loaded(), ==, 15);
    CHECK_OP(gun.Total(), ==, 45);
    CHECK(!gun.CanReload());
    CHECK(!gun.Reload());                     // already full
    for (int i = 0; i < 10; ++i) CHECK(gun.Fire());
    CHECK(gun.CanReload());
    CHECK(gun.Reload());                      // keeps the 5-round magazine
    CHECK_OP(gun.Loaded(), ==, 15);
    CHECK_OP(gun.SpareMagazines(), ==, 2);
    CHECK_OP(gun.Total(), ==, 35);

    int fired = 0;
    while (!gun.Empty()) {
        if (gun.Fire()) ++fired;
        else CHECK(gun.Reload());
    }
    CHECK_OP(fired, ==, 35);
    CHECK(!gun.Fire());
    CHECK(!gun.Reload());
    CHECK_OP(gun.SpareMagazines(), ==, 0);

    CHECK_OP(Ammo(30, 1, 12).Loaded(), ==, 12);
    CHECK_OP(Ammo(30, -1, 99).Total(), ==, 30);
}

// ---- Company -----------------------------------------------------------------

TEST(state, company_is_those_close_by_or_seen_lately) {
    CHECK(InCompany(300, true, -1));
    CHECK(!InCompany(300, false, -1));   // a wall between, and never seen
    CHECK(InCompany(1500, false, 2));    // seen a moment ago
    CHECK(!InCompany(1500, true, -1));   // too far to be together, and not seen
    CHECK(!InCompany(1500, true, 30));   // seen long ago
    CHECK(!InCompany(5000, true, 0));
}

TEST(state, company_takes_stress_down_and_lifts_morale) {
    CHECK_OP(CompanyStress(0.8f, 0, 10), ==, 0.8f);
    CHECK_OP(CompanyStress(0.8f, 1, 10), <, 0.8f);
    CHECK_OP(CompanyStress(0.8f, 3, 10), <, CompanyStress(0.8f, 1, 10));
    CHECK_OP(CompanyStress(0.8f, 9, 10), ==, CompanyStress(0.8f, 3, 10));
    CHECK_OP(ArrivalStress(0.8f), <, 0.8f);

    CHECK_OP(CompanyMorale(0.4f, 0, 30), ==, 0.4f);
    CHECK_NEAR(CompanyMorale(0.4f, 1, 30), 0.7f, 0.001f);  // half of what was lost, back
    CHECK_OP(CompanyMorale(0.4f, 2, 30), >, CompanyMorale(0.4f, 1, 30));
    CHECK_OP(CompanyMorale(1.0f, 3, 30), ==, 1.0f);

    // However the time is cut up.
    float stress = 0.8f;
    for (int i = 0; i < 100; ++i) stress = CompanyStress(stress, 2, 0.1f);
    CHECK_NEAR(stress, CompanyStress(0.8f, 2, 10), 0.001f);
}
