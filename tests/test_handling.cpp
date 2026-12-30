// The weapon in the hands: what size, weight and the game's own numbers do to the aim.
#include <limits>

#include "scenes.h"

using namespace neoai;
using namespace scenes;

namespace {

// Chance just after a target off to the side has been taken.
float Snap(const WeaponData& weapon, float seconds, float degrees = 90, float metres = 10) {
    ShooterState s = Shooter(weapon, Skill::Trained, true, seconds);
    s.acquireDegrees = degrees;
    return TrueHitChance(s, WholeBody(metres));
}

}  // namespace

TEST(handling, a_heavy_long_gun_swings_slower_than_a_pistol) {
    const ShooterState pistol = Shooter(Pistol()), carbine = Shooter(Carbine()), gun = Shooter(MachineGun());
    CHECK_OP(SwingSeconds(pistol, 90), <, SwingSeconds(carbine, 90) * 0.75f);
    CHECK_OP(SwingSeconds(carbine, 90), <, SwingSeconds(gun, 90) * 0.8f);
    CHECK_OP(SwingSeconds(gun, 45), <, SwingSeconds(gun, 90));
    CHECK_OP(SwingSeconds(gun, 0), ==, 0.0f);
    CHECK_OP(pistol.weapon.settleSeconds, <, gun.weapon.settleSeconds);
    CHECK_OP(pistol.weapon.handling.lagSeconds, <, gun.weapon.handling.lagSeconds);

    // Half a second after turning onto someone the pistol is there; the machine gun is not.
    CHECK_OP(Snap(Pistol(), 0.3f), >, Snap(MachineGun(), 0.3f) + 0.2f);
    CHECK_OP(Snap(Carbine(), 0.3f), >, Snap(MachineGun(), 0.3f) + 0.1f);
}

TEST(handling, two_rifles_of_different_size_and_weight_behave_differently) {
    WeaponData heavy = Carbine();
    heavy.itemWeight = 4.8f;
    heavy.reachCm = 68;
    const ShooterState light = Shooter(Carbine()), big = Shooter(heavy);
    CHECK_OP(SwingSeconds(big, 90), >, SwingSeconds(light, 90) * 1.15f);
    CHECK_OP(big.weapon.settleSeconds, >, light.weapon.settleSeconds);
    CHECK_OP(Snap(Carbine(), 0.45f), >, Snap(heavy, 0.45f) + 0.02f);

    WeaponData loaded = Carbine();
    loaded.attachmentWeight = 1.5f;
    CHECK_OP(SwingSeconds(Shooter(loaded), 90), >, SwingSeconds(light, 90));
    WeaponData quick = Carbine();
    quick.adsSpeedMultiplier = 1.2f;
    CHECK_OP(SwingSeconds(Shooter(quick), 90), <, SwingSeconds(light, 90));
}

TEST(handling, heft_comes_from_size_drag_and_free_aim_and_weight_is_optional) {
    const harness::DefaultTuningAfter restore;
    auto swing = [](const WeaponData& d) { return SwingSeconds(Shooter(d), 90); };
    auto with = [](void (*change)(WeaponData&)) {
        WeaponData d = Carbine();
        change(d);
        return d;
    };
    const float usual = swing(Carbine());
    CHECK_OP(swing(with([](WeaponData& d) { d.reachCm = 70; })), >, usual);
    CHECK_OP(swing(with([](WeaponData& d) { d.inertiaDragAimRotation = 1.6f; })), >, usual);
    CHECK_OP(swing(with([](WeaponData& d) { d.freeAimLimit = 5; })), >, usual);
    CHECK_OP(swing(with([](WeaponData& d) { d.itemWeight = 6; })), >, usual);
    // Many guns have no weight set: they are not thereby light or heavy.
    CHECK_NEAR(swing(with([](WeaponData& d) { d.itemWeight = 0; })), usual, 1e-5);

    Tuning t;
    t.handling.weightExponent = 0;
    SetTuning(t);
    CHECK_NEAR(swing(with([](WeaponData& d) { d.itemWeight = 8; })), swing(Carbine()), 1e-6);
    CHECK_OP(SwingSeconds(Shooter(Pistol()), 90), <, swing(Carbine()) * 0.75f);
    CHECK_OP(swing(Carbine()), <, swing(MachineGun()) * 0.85f);
}

TEST(handling, nothing_is_on_target_before_the_weapon_arrives) {
    CHECK_OP(Snap(Carbine(), 0.0f), <, 0.05f);
    CHECK_OP(Snap(Carbine(), 0.0f, 0), >, 0.4f);  // already pointing that way
    float previous = 0;
    for (int i = 0; i <= 20; ++i) {
        const float chance = Snap(Carbine(), i * 0.1f);
        CHECK_OP(chance, >=, previous - 1e-5f);
        previous = chance;
    }
    CHECK_OP(previous, >, 0.85f);
}

TEST(handling, turning_and_tracking_drag_the_muzzle) {
    ShooterState still = Shooter(Carbine()), turning = still;
    turning.turnRate = 90;
    CHECK_OP(TrueHitChance(turning, WholeBody(15)), <, TrueHitChance(still, WholeBody(15)) - 0.05f);

    ShooterState gun = Shooter(MachineGun());
    gun.turnRate = 90;
    CHECK_OP(AimErrorDegrees(gun, WholeBody(15)), >, AimErrorDegrees(turning, WholeBody(15)));

    TargetView running = WholeBody(15);
    running.speedAcross = 300;
    CHECK_OP(AimErrorDegrees(Shooter(MachineGun()), running), >, AimErrorDegrees(still, running));
}

TEST(handling, the_games_inertia_and_bob_values_are_used) {
    const harness::DefaultTuningAfter restore;
    Tuning tuning;
    tuning.handling.movementScaleReference = 1;  // ignored unless someone says what it means
    SetTuning(tuning);
    CHECK_NEAR(Shooter(Carbine()).weapon.handling.lagSeconds, 0.022, 1e-6);  // 1.0 x 0.022 s
    CHECK_NEAR(Shooter(Carbine()).weapon.handling.strafeDegrees, 8, 1e-5);   // 0.4 x 20 degrees
    TargetView running = WholeBody(15);
    running.speedAcross = 300;
    WeaponData sluggish = Carbine();
    sluggish.inertiaDragAimRotation = 2.0f;  // twice the reference
    CHECK_NEAR(Shooter(sluggish).weapon.handling.lagSeconds,
               2 * Shooter(Carbine()).weapon.handling.lagSeconds, 1e-5);
    CHECK_OP(TrueHitChance(Shooter(sluggish), running), <, TrueHitChance(Shooter(Carbine()), running));

    WeaponData bouncy = Carbine(), swinging = Carbine();
    bouncy.movementSpeedScale = {2, 2, 2};
    swinging.inertiaDragStrafeRotation = 3;
    for (const WeaponData& weapon : {bouncy, swinging}) {
        ShooterState plain = Shooter(Carbine()), worse = Shooter(weapon);
        CHECK_OP(TrueHitChance(worse, WholeBody(15)), ==, TrueHitChance(plain, WholeBody(15)));
        plain.speed = worse.speed = 300;
        CHECK_OP(TrueHitChance(worse, WholeBody(15)), <, TrueHitChance(plain, WholeBody(15)));
    }
}

TEST(handling, spread_comes_from_the_weapon_itself) {
    const harness::DefaultTuningAfter restore;
    Tuning t;
    t.accuracy.handErrorDegrees = 0;  // leaves only what the weapon does
    t.handling.swayDegrees = 0;
    SetTuning(t);

    WeaponData d = Carbine();
    d.spreadPattern = {2.0f, 2.0f};
    d.adsSpreadMultiplier = 0.5f;
    ShooterState s = Shooter(d, Skill::Trained, false);
    s.replacesGameSpread = true;  // the player's rules in full
    const TargetView target = WholeBody(20);
    // The game draws each axis evenly from +-2 degrees.
    const double root3 = std::sqrt(3.0);
    CHECK_NEAR(AimErrorDegrees(s, target), 2 / root3, 1e-4);
    CHECK_NEAR(GameSpreadDegrees(s), 2 / root3, 1e-4);
    s.aimingDownSights = true;
    CHECK_NEAR(AimErrorDegrees(s, target), 1 / root3, 1e-4);
    // Which the game does for the player but not, unaided, for an AI.
    s.replacesGameSpread = false;
    CHECK_NEAR(AimErrorDegrees(s, target), 2 / root3, 1e-4);
    s.replacesGameSpread = true;

    // Stress shakes the hands, not the barrel.
    s.stress = 1;
    CHECK_NEAR(AimErrorDegrees(s, target), 1 / root3, 1e-4);

    // Ammunition adds its own, and moving adds the game's degrees per cm/s.
    d.ammoSpread = {1.0f, 1.0f};
    d.velocitySpreadMultiplier = 0.01f;
    s = Shooter(d);
    s.replacesGameSpread = true;
    s.speed = 300;
    s.weapon.movingDegrees = 0;   // the game's term alone, not what moving does to the aim
    CHECK_NEAR(AimErrorDegrees(s, target), 0.5 * std::sqrt(4.0 + 1 + 9) / root3, 1e-4);
    // Down its sights this shooter is narrowed 0.5x, which the game will not do for an AI.
    CHECK_NEAR(GameSpreadDegrees(s), 2 * AimErrorDegrees(s, target), 1e-4);
    d.ignoreAmmoSpread = true;
    s = Shooter(d);
    s.replacesGameSpread = true;
    s.speed = 300;
    s.weapon.movingDegrees = 0;
    CHECK_NEAR(AimErrorDegrees(s, target), 0.5 * std::sqrt(4.0 + 9) / root3, 1e-4);

    d.spreadMultiplier = 0.5f;  // an attachment, which leaves movement alone
    s = Shooter(d);
    s.replacesGameSpread = true;
    s.speed = 300;
    s.weapon.movingDegrees = 0;
    CHECK_NEAR(AimErrorDegrees(s, target), 0.5 * std::sqrt(1.0 + 9) / root3, 1e-4);

    // Each shot leaves the next one wider; it closes up again at the weapon's own rate.
    d = Carbine();
    d.spreadReturnRate = 10;
    ShooterState rested = Shooter(d), hot = rested;
    hot.recentShots = 5;
    hot.secondsSinceShot = 0.08f;
    CHECK_OP(AimErrorDegrees(hot, target), >, AimErrorDegrees(rested, target));
    ShooterState cooled = hot;
    cooled.secondsSinceShot = 1.0f;
    CHECK_OP(AimErrorDegrees(cooled, target), <, AimErrorDegrees(hot, target));
    CHECK_NEAR(AimErrorDegrees(cooled, target), AimErrorDegrees(rested, target), 1e-3);
    CHECK_NEAR(GameSpreadDegrees(hot), GameSpreadDegrees(rested), 1e-5);  // the game keeps it from AI
}

TEST(handling, the_first_shot_factor_follows_the_games_rules) {
    const harness::DefaultTuningAfter restore;
    Tuning t;
    t.accuracy.handErrorDegrees = 0;
    SetTuning(t);
    WeaponData d = Carbine();
    d.firstShotSpread = 0.1f;
    d.spreadReturnRate = 1000;  // nothing left over from the shot before
    const TargetView target = WholeBody(20);
    ShooterState first = Shooter(d, Skill::Trained, false), second = first;
    second.recentShots = 1;
    second.secondsSinceShot = 0.08f;

    // The player's first shot takes the factor, the next one does not; the mod can add
    // that difference to an AI's bullet, though the game itself keeps applying the factor.
    CHECK_OP(AimErrorDegrees(first, target), <, AimErrorDegrees(second, target) / 5);
    CHECK_NEAR(GameSpreadDegrees(second), AimErrorDegrees(first, target), 1e-4);
    // Unless the weapon has a reset time: then the player's flag is never cleared either.
    d.firstShotResetTime = 0.2f;
    ShooterState stays = Shooter(d, Skill::Trained, false);
    stays.recentShots = 1;
    stays.secondsSinceShot = 0.08f;
    CHECK_NEAR(AimErrorDegrees(stays, target), AimErrorDegrees(first, target), 1e-4);

    // A factor above one the mod cannot take back off an AI's later rounds.
    d.firstShotResetTime = 0;
    d.firstShotSpread = 2.0f;
    ShooterState wide = Shooter(d, Skill::Trained, false);
    const float opening = AimErrorDegrees(wide, target);
    wide.recentShots = 1;
    wide.secondsSinceShot = 0.08f;
    CHECK_NEAR(AimErrorDegrees(wide, target), opening, 1e-4);
    wide.replacesGameSpread = true;
    CHECK_NEAR(AimErrorDegrees(wide, target), opening / 2, 1e-4);

    // Zero is a real value, and the common one: the game then adds nothing at all.
    d = Carbine();
    d.firstShotSpread = 0;
    ShooterState none = Shooter(d);
    none.speed = 300;
    CHECK_OP(GameSpreadDegrees(none), ==, 0.0f);
    d.firstShotSpread = -1;  // not read
    ShooterState unread = Shooter(d);
    unread.speed = 300;
    CHECK_OP(GameSpreadDegrees(unread), >, 1.0f);

    // Likewise a suppressor that takes the pattern to nothing, and a gun that does not kick.
    d = Carbine();
    d.spreadMultiplier = 0;
    d.velocitySpreadMultiplier = 0;
    d.recoilPattern = {{0, 0}};
    const ShooterState quiet = Shooter(d);
    CHECK_OP(GameSpreadDegrees(quiet), ==, 0.0f);
    CHECK_OP(quiet.weapon.handling.climbDegrees, ==, 0.0f);
}

TEST(handling, an_even_spread_is_not_mistaken_for_a_bell_curve) {
    const harness::DefaultTuningAfter restore;
    Tuning t;
    t.accuracy.handErrorDegrees = 0;
    SetTuning(t);
    WeaponData d = Carbine();
    d.spreadPattern = {3.0f, 3.0f};
    const ShooterState s = Shooter(d, Skill::Trained, false);
    // Plain silhouette, 40 x 150 cm at 40 m: all of +-3 degrees is equally likely.
    TargetView far;
    far.distance = 4000;
    const double halfWidth = std::atan(20.0 / 4000) * 57.2957795, halfHeight = std::atan(75.0 / 4000) * 57.2957795;
    CHECK_NEAR(TrueHitChance(s, far), (halfWidth / 3) * (halfHeight / 3), 2e-4);
}

TEST(handling, recoil_left_over_lifts_the_next_shot) {
    WeaponData d = Carbine();
    d.recoilReturnPercentage = 0.9f;
    d.recoilReturnInterpSpeed = 2.5f;
    ShooterState s = Shooter(d, Skill::Amateur);
    s.aimError = s.trail = s.swing = 1;
    const float rested = TrueHitChance(s, WholeBody(25));
    ShooterState elite = s;
    elite.skill = Skill::Elite;
    CHECK_OP(SampleStringShot(s, WholeBody(25), 0, 3).pitchDegrees, ==,
             SampleStringShot(elite, WholeBody(25), 0, 3).pitchDegrees);
    s.recentShots = 4;
    s.secondsSinceShot = 0.1f;
    CHECK_OP(TrueHitChance(s, WholeBody(25)), <, rested - 0.05f);
    const float lifted = SampleStringShot(s, WholeBody(25), 0, 3).pitchDegrees;
    ShooterState later = s;
    later.secondsSinceShot = 2.0f;  // the game has given 90% of it back
    CHECK_OP(SampleStringShot(later, WholeBody(25), 0, 3).pitchDegrees, <, lifted - 0.3f);
    CHECK_OP(TrueHitChance(later, WholeBody(25)), >, TrueHitChance(s, WholeBody(25)));
}

TEST(handling, free_aim_loosens_the_hip_more_than_the_sights) {
    WeaponData loose = Carbine();
    loose.freeAimLimit = 10;
    loose.freeAimLimitAds = 1;
    for (const bool ads : {false, true}) {
        CHECK_OP(TrueHitChance(Shooter(loose, Skill::Trained, ads), WholeBody(15)), <,
                 TrueHitChance(Shooter(Carbine(), Skill::Trained, ads), WholeBody(15)));
    }
    const float hip = AimErrorDegrees(Shooter(loose, Skill::Trained, false), WholeBody(15)) -
                      AimErrorDegrees(Shooter(Carbine(), Skill::Trained, false), WholeBody(15));
    const float ads = AimErrorDegrees(Shooter(loose), WholeBody(15)) -
                      AimErrorDegrees(Shooter(Carbine()), WholeBody(15));
    CHECK_OP(hip, >, ads);

    // It comes to rest, at the game's rate, unless the shooter keeps turning.
    loose.freeAimInterpSpeed = 8;
    CHECK_OP(AimErrorDegrees(Shooter(loose, Skill::Trained, false, 0.05f), WholeBody(15)), >,
             AimErrorDegrees(Shooter(loose, Skill::Trained, false, 2.0f), WholeBody(15)));
}

TEST(handling, there_is_no_free_aim_while_aiming_from_a_lean) {
    const harness::DefaultTuningAfter restore;
    Tuning t;
    t.handling.freeAimExponent = 0;  // free aim out of heft, so only the dead zone differs
    SetTuning(t);
    WeaponData loose = Carbine();
    loose.freeAimLimit = loose.freeAimLimitAds = 8;
    ShooterState upright = Shooter(loose), leaning = upright;
    leaning.lean = Lean::Left;
    ShooterState tight = Shooter(Carbine());
    tight.lean = Lean::Left;
    // The dead zone adds nothing to a shooter aiming round a corner.
    CHECK_OP(AimErrorDegrees(leaning, WholeBody(15)), <, AimErrorDegrees(upright, WholeBody(15)));
    CHECK_NEAR(AimErrorDegrees(leaning, WholeBody(15)), AimErrorDegrees(tight, WholeBody(15)), 1e-5);
}

TEST(handling, a_long_weapon_suffers_against_a_wall) {
    WeaponData carbine = Carbine(), pistol = Pistol();
    carbine.useLowReady = pistol.useLowReady = true;
    carbine.lowReadyCm = 85;  // what GetLowReadyRange() would say
    pistol.lowReadyCm = 48;

    ShooterState open = Shooter(carbine), tight = open;
    CHECK_NEAR(open.weapon.handling.blockedCm, 85, 1e-4);
    tight.clearanceCm = 90;
    CHECK(!WeaponBlocked(tight));
    CHECK_OP(TrueHitChance(tight, WholeBody(25)), <, TrueHitChance(open, WholeBody(25)) - 0.02f);
    tight.clearanceCm = 1000;
    CHECK_OP(TrueHitChance(tight, WholeBody(25)), ==, TrueHitChance(open, WholeBody(25)));

    tight.clearanceCm = 70;
    CHECK(WeaponBlocked(tight));
    CHECK_OP(TrueHitChance(tight, WholeBody(3)), ==, 0.0f);
    CHECK_OP(FireStringOdds(tight, WholeBody(3), 5).hitChance, ==, 0.0f);
    ShooterState handgun = Shooter(pistol);
    handgun.clearanceCm = 70;
    CHECK(!WeaponBlocked(handgun));
    CHECK_OP(TrueHitChance(handgun, WholeBody(3)), >, 0.9f);

    FireInput in;
    in.shooter = tight;
    in.target = WholeBody(3);
    in.perceivedChance = 0.9f;
    CHECK(DecideFire(in) == FireDecision::Hold);
}

TEST(handling, what_the_game_does_not_say_comes_from_the_class_default) {
    WeaponProfile fallback;
    fallback.baseSpreadDegrees = 1.3f;
    fallback.recoilDegrees = 0.9f;
    fallback.settleSeconds = 0.25f;
    fallback.lethal = false;
    fallback.maxRange = 700;
    const WeaponProfile built = BuildWeaponProfile(WeaponData{}, fallback);
    CHECK_OP(built.baseSpreadDegrees, ==, 1.3f);
    CHECK_OP(built.settleSeconds, ==, 0.25f);
    CHECK_OP(built.fireModes, ==, kSingleFire);
    CHECK_OP(built.pelletsPerShot, ==, 1);
    CHECK(!built.lethal);
    CHECK_OP(built.maxRange, ==, 700.0f);
    CHECK_OP(built.handling.climbDegrees, ==, 0.9f);  // the class recoil, now as climb
    CHECK_OP(built.recoilDegrees, ==, 0.0f);
    CHECK_OP(built.handling.blockedCm, ==, 0.0f);
}

TEST(handling, the_recoil_pattern_and_attachments_set_the_climb) {
    WeaponData d = Carbine();
    d.recoilPattern = {{-0.4f, 1.0f}, {0.2f, -0.6f}};  // sign does not matter
    d.verticalRecoilMultiplier = 0.5f;
    d.horizontalRecoilMultiplier = 2.0f;
    d.secondsPerShot = 0.1f;
    d.refireDelay = 0.05f;
    d.projectiles = 8;
    const WeaponProfile built = BuildWeaponProfile(d, WeaponProfile{});
    CHECK_OP(built.handling.recoilSteps, ==, 2);
    CHECK_NEAR(built.handling.recoil[0].pitchDegrees, 0.5, 1e-5);
    CHECK_NEAR(built.handling.recoil[0].yawDegrees, -0.8, 1e-5);
    CHECK_NEAR(built.handling.climbDegrees, 0.4, 1e-5);
    CHECK_NEAR(built.handling.sideDegrees, 0.6, 1e-5);
    CHECK_NEAR(built.roundsPerMinute, 400, 1e-3);
    CHECK_OP(built.pelletsPerShot, ==, 8);

    d.recoilYawZeroed = true;  // what the game does with assault rifles
    CHECK_OP(BuildWeaponProfile(d, WeaponProfile{}).handling.recoil[0].yawDegrees, ==, 0.0f);
}

TEST(handling, garbage_from_the_game_is_safe) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    WeaponData d;
    d.itemWeight = d.reachCm = d.secondsPerShot = d.inertiaDragAimRotation = d.freeAimLimit = nan;
    d.spreadPattern = {nan, nan};
    d.recoilPattern = {{nan, nan}};
    d.velocitySpreadMultiplier = -5;
    d.movementRotationScale = {nan, 0, 0};
    ShooterState s;
    s.weapon = BuildWeaponProfile(d, WeaponProfile{});
    s.turnRate = s.acquireDegrees = s.clearanceCm = s.secondsSinceShot = nan;
    TargetView t = WholeBody(10);
    t.facingDegrees = nan;
    t.body[BodyPart::Head].placed = true;
    t.body[BodyPart::Head].up = nan;
    const float chance = TrueHitChance(s, t);
    CHECK(chance >= 0.0f && chance <= 1.0f);
    const StringOdds odds = FireStringOdds(s, t, 5);
    CHECK(odds.hitChance >= 0.0f && odds.hitChance <= 1.0f);
}
