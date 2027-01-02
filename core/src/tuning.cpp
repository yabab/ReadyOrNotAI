#include "neoai/tuning.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <span>

namespace neoai {
namespace {

Tuning g_tuning;

// The one list of tunables: the parser and the writer both walk it, so they cannot drift.
// Visit(section, key, values, lowest, highest)
template <class Visit>
void ForEachField(Tuning& t, Visit&& visit) {
    constexpr float kBig = 1000000.0f;
    auto one = [&](const char* section, const char* key, float& value, float low, float high) {
        visit(section, key, std::span<float>(&value, 1), low, high);
    };
    auto many = [&](const char* section, const char* key, auto& values, float low, float high) {
        visit(section, key, std::span<float>(values), low, high);
    };

    auto& a = t.accuracy;
    one("accuracy", "target_width", a.targetWidth, 1, 500);
    one("accuracy", "target_height_standing", a.targetHeightStanding, 1, 500);
    one("accuracy", "target_height_crouched", a.targetHeightCrouched, 1, 500);
    one("accuracy", "spread_to_sigma", a.spreadToSigma, 0.01f, 10);
    one("accuracy", "hand_error_degrees", a.handErrorDegrees, 0, 45);
    one("accuracy", "hand_ads_multiplier", a.handAdsMultiplier, 0, 10);
    one("accuracy", "full_speed", a.fullSpeed, 1, 5000);
    one("accuracy", "crouch_multiplier", a.crouchMultiplier, 0.05f, 10);
    one("accuracy", "side_lean_multiplier", a.sideLeanMultiplier, 0.05f, 10);
    one("accuracy", "vertical_lean_multiplier", a.verticalLeanMultiplier, 0.05f, 10);
    one("accuracy", "diagonal_lean_multiplier", a.diagonalLeanMultiplier, 0.05f, 10);
    one("accuracy", "stress_factor", a.stressFactor, 0, 100);
    one("accuracy", "injury_factor", a.injuryFactor, 0, 100);
    one("accuracy", "suppression_factor", a.suppressionFactor, 0, 100);
    one("accuracy", "impairment_factor", a.impairmentFactor, 0, 100);
    one("accuracy", "settle_factor", a.settleFactor, 0, 100);
    one("accuracy", "recoil_shot_cap", a.recoilShotCap, 0, 1000);
    one("accuracy", "tracking_lag_seconds", a.trackingLagSeconds, 0, 5);
    one("accuracy", "pellet_spread_degrees", a.pelletSpreadDegrees, 0.5f, 45);
    many("accuracy", "aim_error_low", a.aimErrorLow, 0.05f, 20);
    many("accuracy", "aim_error_high", a.aimErrorHigh, 0.05f, 20);
    many("accuracy", "trail", a.trail, 0, 20);
    many("accuracy", "swing", a.swing, 0.05f, 20);
    one("accuracy", "torso_factor", a.torsoFactor, 1, 20);
    one("accuracy", "head_degrees", a.headDegrees, 0, 45);
    one("accuracy", "limb_degrees", a.limbDegrees, 0, 45);
    one("accuracy", "free_aim_share", a.freeAimShare, 0, 10);
    one("accuracy", "free_aim_rest", a.freeAimRest, 0, 1);
    one("accuracy", "free_aim_rate", a.freeAimRate, 0.01f, 1000);
    one("accuracy", "free_aim_turn_rate", a.freeAimTurnRate, 1, 10000);
    one("accuracy", "sway_ads_multiplier", a.swayAdsMultiplier, 0, 10);
    one("accuracy", "zoom_exponent", a.zoomExponent, 0, 2);
    one("accuracy", "wall_factor", a.wallFactor, 0, 100);
    one("accuracy", "wall_margin", a.wallMargin, 0, 1000);

    auto& aim = t.aim;
    many("aim", "build_seconds", aim.buildSeconds, 0.01f, 600);
    one("aim", "slow_speed", aim.slowSpeed, 1, 100000);
    one("aim", "forget_seconds", aim.forgetSeconds, 0.01f, 600);
    many("aim", "keep", aim.keep, 0, 1);
    many("aim", "best_shot", aim.bestShot, 0, 1);
    many("aim", "head_instead", aim.headInstead, 0, 1);

    auto& h = t.handling;
    one("handling", "weight_to_kg", h.weightToKg, 0.000001f, kBig);
    one("handling", "spread_to_degrees", h.spreadToDegrees, 0, kBig);
    one("handling", "velocity_spread_to_degrees", h.velocitySpreadToDegrees, 0, kBig);
    one("handling", "ammo_spread_to_degrees", h.ammoSpreadToDegrees, 0, kBig);
    one("handling", "recoil_pitch_to_degrees", h.recoilPitchToDegrees, 0, kBig);
    one("handling", "recoil_yaw_to_degrees", h.recoilYawToDegrees, 0, kBig);
    one("handling", "recoil_apply_rate", h.recoilApplyRate, 0, kBig);
    one("handling", "recoil_return_interp_to_rate", h.recoilReturnInterpToRate, 0, kBig);
    one("handling", "spread_return_to_rate", h.spreadReturnToRate, 0, kBig);
    one("handling", "free_aim_to_degrees", h.freeAimToDegrees, 0, kBig);
    one("handling", "free_aim_interp_to_rate", h.freeAimInterpToRate, 0, kBig);
    one("handling", "drag_to_lag_seconds", h.dragToLagSeconds, 0, 1);
    one("handling", "strafe_to_degrees", h.strafeToDegrees, 0, 180);
    one("handling", "still_kick_scale", h.stillKickScale, 0, 1);
    one("handling", "reference_reach_cm", h.referenceReachCm, 5, 500);
    one("handling", "reference_drag", h.referenceDrag, 0.000001f, kBig);
    one("handling", "reference_free_aim", h.referenceFreeAim, 0.000001f, kBig);
    one("handling", "reference_weight_kg", h.referenceWeightKg, 0.1f, 100);
    one("handling", "length_exponent", h.lengthExponent, 0, 5);
    one("handling", "drag_exponent", h.dragExponent, 0, 5);
    one("handling", "free_aim_exponent", h.freeAimExponent, 0, 5);
    one("handling", "weight_exponent", h.weightExponent, 0, 5);
    one("handling", "swing_seconds_per_90", h.swingSecondsPer90, 0, 10);
    one("handling", "swing_exponent", h.swingExponent, 0, 3);
    one("handling", "settle_exponent", h.settleExponent, 0, 3);
    one("handling", "hold_exponent", h.holdExponent, 0, 3);
    one("handling", "sight_radius_exponent", h.sightRadiusExponent, 0, 3);
    one("handling", "lag_seconds", h.lagSeconds, 0, 5);
    one("handling", "sway_degrees", h.swayDegrees, 0, 45);
    one("handling", "strafe_degrees", h.strafeDegrees, 0, 180);
    one("handling", "climb_per_recoil_degree", h.climbPerRecoilDegree, 0, 100);
    one("handling", "movement_scale_reference", h.movementScaleReference, 0, kBig);
    one("handling", "movement_rotation_reference", h.movementRotationReference, 0, kBig);

    auto& b = t.body;
    many("body", "head", b.head, -500, 500);
    many("body", "torso", b.torso, -500, 500);
    many("body", "pelvis", b.pelvis, -500, 500);
    many("body", "arm", b.arm, -500, 500);
    many("body", "leg", b.leg, -500, 500);
    many("body", "head_crouched", b.headCrouched, -500, 500);
    many("body", "torso_crouched", b.torsoCrouched, -500, 500);
    many("body", "pelvis_crouched", b.pelvisCrouched, -500, 500);
    many("body", "arm_crouched", b.armCrouched, -500, 500);
    many("body", "leg_crouched", b.legCrouched, -500, 500);
    one("body", "side_depth", b.sideDepth, 0.05f, 5);

    auto& rc = t.recoil;
    many("recoil", "control", rc.control, 0, 1);
    one("recoil", "grip_share", rc.gripShare, 0, 1);
    one("recoil", "reaction_seconds", rc.reactionSeconds, 0.001f, 10);
    one("recoil", "stress_loss", rc.stressLoss, 0, 1);
    one("recoil", "crouch_climb", rc.crouchClimb, 0, 10);
    one("recoil", "jitter", rc.jitter, 0, 10);

    auto& v = t.modes;
    one("firemode", "aim_correlation", v.aimCorrelation, 0, 1);
    one("firemode", "round_price", v.roundPrice, 0, 1);
    one("firemode", "scarcity_price", v.scarcityPrice, 0, 100);
    many("firemode", "spray_reach", v.sprayReach, 1, kBig);
    one("firemode", "min_gain", v.minGain, 0, 1);
    many("firemode", "max_auto_rounds", v.maxAutoRounds, 1, 40);
    many("firemode", "risk_weight", v.riskWeight, 0, 1000);
    many("firemode", "max_risk", v.maxRisk, 0, 1);

    auto& p = t.perception;
    many("perception", "band", p.band, 0, 1);
    one("perception", "stress_widening", p.stressWidening, 0, 10);

    auto& m = t.memory;
    one("memory", "sight_radius", m.sightRadius, 0, kBig);
    one("memory", "damage_radius", m.damageRadius, 0, kBig);
    one("memory", "footstep_radius", m.footstepRadius, 0, kBig);
    one("memory", "voice_radius", m.voiceRadius, 0, kBig);
    one("memory", "shout_radius", m.shoutRadius, 0, kBig);
    one("memory", "door_radius", m.doorRadius, 0, kBig);
    one("memory", "gunshot_radius", m.gunshotRadius, 0, kBig);
    one("memory", "explosion_radius", m.explosionRadius, 0, kBig);
    one("memory", "other_noise_radius", m.otherNoiseRadius, 0, kBig);
    one("memory", "hearing_distance_error", m.hearingDistanceError, 0, 10);
    one("memory", "hearing_scatter", m.hearingScatter, 0, 1);
    one("memory", "report_radius", m.reportRadius, 0, kBig);
    one("memory", "uncertainty_growth", m.uncertaintyGrowth, 0, kBig);
    one("memory", "max_uncertainty", m.maxUncertainty, 0, kBig);
    one("memory", "forget_seconds", m.forgetSeconds, 1, kBig);

    auto& s = t.surprise;
    one("surprise", "reaction_seconds", s.reactionSeconds, 0, 2.5f);  // within memory history
    one("surprise", "recency_seconds", s.recencySeconds, 0.01f, kBig);
    one("surprise", "base_tolerance_degrees", s.baseToleranceDegrees, 0, 180);
    one("surprise", "max_tolerance_degrees", s.maxToleranceDegrees, 0, 180);
    one("surprise", "falloff_degrees", s.falloffDegrees, 1, 360);
    one("surprise", "front_degrees", s.frontDegrees, 0, 180);
    one("surprise", "behind_degrees", s.behindDegrees, 0, 180);
    one("surprise", "unknown_in_front", s.unknownInFront, 0, 1);
    one("surprise", "known_behind", s.knownBehind, 0, 1);
    one("surprise", "alert_seconds", s.alertSeconds, 0.01f, kBig);
    one("surprise", "alert_relief", s.alertRelief, 0, 1);
    one("surprise", "muster_seconds", s.musterSeconds, 0, kBig);
    one("surprise", "stand_down_seconds", s.standDownSeconds, 0, kBig);

    auto& st = t.stress;
    many("stress", "shouted_at", st.shoutedAt, 0, kBig);
    many("stress", "scream_nearby", st.screamNearby, 0, kBig);
    many("stress", "gunshot_nearby", st.gunshotNearby, 0, kBig);
    many("stress", "shot_at", st.shotAt, 0, kBig);
    many("stress", "wounded", st.wounded, 0, kBig);
    many("stress", "flashbang_nearby", st.flashbangNearby, 0, kBig);
    many("stress", "nine_bang", st.nineBang, 0, kBig);
    many("stress", "stinger_or_gas", st.stingerOrGas, 0, kBig);
    many("stress", "door_breached", st.doorBreached, 0, kBig);
    many("stress", "ally_down", st.allyDown, 0, kBig);
    many("stress", "surprised", st.surprised, 0, kBig);
    many("stress", "stunned", st.stunned, 0, kBig);
    one("stress", "aimed_at_per_second", st.aimedAtPerSecond, 0, 10);
    many("stress", "susceptibility", st.susceptibility, 0, 100);
    many("stress", "half_life_seconds", st.halfLifeSeconds, 0.01f, kBig);

    auto& mo = t.morale;
    one("morale", "ally_down", mo.allyDown, -1, 1);
    one("morale", "ally_surrendered", mo.allySurrendered, -1, 1);
    one("morale", "wounded", mo.wounded, -1, 1);
    one("morale", "flashed", mo.flashed, -1, 1);
    one("morale", "out_of_ammo", mo.outOfAmmo, -1, 1);
    one("morale", "enemy_down", mo.enemyDown, -1, 1);
    one("morale", "ally_arrived", mo.allyArrived, -1, 1);
    one("morale", "recovery_half_life_seconds", mo.recoveryHalfLifeSeconds, 0.01f, kBig);

    auto& co = t.company;
    one("company", "near_cm", co.nearCm, 0, 10000);
    one("company", "aware_cm", co.awareCm, 0, 100000);
    one("company", "seen_seconds", co.seenSeconds, 0, 600);
    one("company", "contact_seconds", co.contactSeconds, 0, 600);
    one("company", "most", co.most, 0, 16);
    one("company", "arrival_relief", co.arrivalRelief, 0, 1);
    one("company", "stress_half_life_seconds", co.stressHalfLifeSeconds, 0.01f, kBig);
    one("company", "morale_half_life_seconds", co.moraleHalfLifeSeconds, 0.01f, kBig);
    one("company", "forget_seconds", co.forgetSeconds, 0, kBig);

    auto& su = t.suppression;
    many("suppression", "radius", su.radius, 1, kBig);
    one("suppression", "gain", su.gain, 0, 1);
    many("suppression", "build", su.build, 0, 100);
    many("suppression", "half_life_seconds", su.halfLifeSeconds, 0.01f, kBig);
    one("suppression", "own_side_ahead_cm", su.ownSideAheadCm, 0, 100000);
    one("suppression", "notice_cm", su.noticeCm, 0, 100000);

    auto& r = t.reaction;
    many("reaction", "low_seconds", r.low, 0, 60);
    many("reaction", "high_seconds", r.high, 0, 60);
    many("reaction", "difficulty", r.difficulty, 0, 100);
    one("reaction", "surprise_factor", r.surpriseFactor, 0, 100);
    one("reaction", "stress_factor", r.stressFactor, 0, 100);
    one("reaction", "barely_visible", r.barelyVisible, 1, 100);
    one("reaction", "barely_shown", r.barelyShown, 0, 1);
    one("reaction", "plainly_shown", r.plainlyShown, 0, 1);
    one("reaction", "ready", r.ready, 0, 1);
    one("reaction", "floor_seconds", r.floorSeconds, 0, 10);
    many("reaction", "raise_seconds", r.raiseSeconds, 0, 10);
    one("reaction", "forget_seconds", r.forgetSeconds, 0.5f, 120);

    auto& dg = t.dodge;
    many("dodge", "chance", dg.chance, 0, 1);
    many("dodge", "pause_low_seconds", dg.pauseLow, 0, 600);
    many("dodge", "pause_high_seconds", dg.pauseHigh, 0, 600);
    many("dodge", "difficulty", dg.difficulty, 0, 100);
    one("dodge", "decent_shot", dg.decentShot, 0, 1);
    one("dodge", "gun_on_degrees", dg.gunOnDegrees, 0.1f, 90);
    one("dodge", "step_cm", dg.stepCm, 20, 1000);
    one("dodge", "step_share", dg.stepShare, 0, 1);
    one("dodge", "lean_low", dg.leanLow, 0, 1);

    one("traits", "spread", t.traits.spread, 0, 1);

    auto faction = [&](const char* name, Tuning::FactionRow& row) {
        const std::string prefix = name;
        // Suspects of a level NeoAI does not know get theirs from [Skills].
        if (&row != &t.factions.unlisted) many("factions", (prefix + "_skill").c_str(), row.skill, 0, 1000);
        one("factions", (prefix + "_drugged").c_str(), row.drugged, 0, 100);
        many("factions", (prefix + "_will").c_str(), row.will, 0, 1000);
        many("factions", (prefix + "_friend_falls").c_str(), row.friendFalls, 0, 1000);
        many("factions", (prefix + "_refusing").c_str(), row.refusing, 0, 1000);
        one("factions", (prefix + "_fakes").c_str(), row.fakes, 0, 100);
        one("factions", (prefix + "_grabs").c_str(), row.grabs, 0, 100);
        one("factions", (prefix + "_plays_dead").c_str(), row.playsDead, 0, 100);
    };
    auto& fa = t.factions;
    faction("unlisted", fa.unlisted);
    faction("none", fa.none);
    faction("meth", fa.meth);
    faction("young", fa.young);
    faction("cultists", fa.cultists);
    faction("eco", fa.eco);
    faction("thugs", fa.thugs);
    faction("bikers", fa.bikers);
    faction("mobsters", fa.mobsters);
    faction("pirates", fa.pirates);
    faction("cartel", fa.cartel);
    faction("terrorists", fa.terrorists);
    faction("security", fa.security);
    faction("veterans", fa.veterans);
    faction("mlo", fa.mlo);
    many("factions", "officers", fa.officers, 0, 1000);

    auto& dr = t.drugged;
    one("drugged", "swing", dr.swing, 1, 100);
    one("drugged", "aim_stress", dr.aimStress, 0, 1);
    one("drugged", "shrug", dr.shrug, 0, 1);
    one("drugged", "shrug_seconds", dr.shrugSeconds, 0, 600);
    one("drugged", "deaf", dr.deaf, 0, 1);
    one("drugged", "backs_away", dr.backsAway, 0, 1);
    one("drugged", "rush", dr.rush, 0, 1);
    one("drugged", "rush_seconds", dr.rushSeconds, 0, 600);
    one("drugged", "blind_fire", dr.blindFire, 0, 1);
    one("drugged", "blind_rounds", dr.blindRounds, 1, 40);

    auto& g = t.surrender;
    many("surrender", "first_yell", g.firstYell, 0, 1);
    one("surrender", "gun", g.gun, -100, 100);
    one("surrender", "stress", g.stress, -100, 100);
    one("surrender", "injury", g.injury, -100, 100);
    one("surrender", "lost_morale", g.lostMorale, -100, 100);
    one("surrender", "each_officer", g.eachOfficer, -100, 100);
    one("surrender", "told_again", g.toldAgain, -100, 100);
    one("surrender", "less_lethal", g.lessLethal, -100, 100);
    one("surrender", "stunned", g.stunned, -100, 100);
    one("surrender", "blast", g.blast, -100, 100);
    one("surrender", "less_lethal_seconds", g.lessLethalSeconds, 0, 600);
    one("surrender", "not_told", g.notTold, -100, 100);
    one("surrender", "least_chance", g.leastChance, 0, 1);
    one("surrender", "most_chance", g.mostChance, 0, 1);
    one("surrender", "look_degrees", g.lookDegrees, 0, 180);
    one("surrender", "turn_seconds", g.turnSeconds, 0, 600);
    many("surrender", "turn_speed", g.turnSpeed, 10, 2000);
    many("surrender", "told_seconds", g.toldSeconds, 0, 600);
    many("surrender", "gun_seconds", g.gunSeconds, 0, 600);
    many("surrender", "again_seconds", g.againSeconds, 0, 600);
    one("surrender", "over_seconds", g.overSeconds, 0, 600);
    one("surrender", "behind", g.behind, -100, 100);
    static constexpr const char* kTempers[] = {"complier", "freezer", "hider", "runner", "defiant"};
    for (std::size_t i = 0; i < g.refusing.size(); ++i) {
        many("surrender", (std::string(kTempers[i]) + "_refusing").c_str(), g.refusing[i], 0, 1000);
    }
    one("surrender", "hold_gun", g.holdGun, 0, 1);
    one("surrender", "hold_officer", g.holdOfficer, 0, 1);
    one("surrender", "hold_less_lethal", g.holdLessLethal, 0, 1);
    one("surrender", "hold_close", g.holdClose, 0, 1);
    one("surrender", "close_cm", g.closeCm, 0, 100000);
    one("surrender", "hold_least", g.holdLeast, 0, 1);
    many("surrender", "bolt_seconds", g.boltSeconds, 0, 600);
    many("surrender", "back_seconds", g.backSeconds, 0, 600);
    one("surrender", "half_up", g.halfUp, 0, 1);

    auto& rs = t.resolve;
    many("resolve", "firm_low", rs.firmLow, 0, 1);
    many("resolve", "firm_high", rs.firmHigh, 0, 1);
    many("resolve", "firm", rs.firm, 0, 10);
    one("resolve", "behind", rs.behind, -100, 100);
    one("resolve", "side", rs.side, -100, 100);
    one("resolve", "stress", rs.stress, -100, 100);
    one("resolve", "lost_morale", rs.lostMorale, -100, 100);
    one("resolve", "each_officer", rs.perOfficer, -100, 100);
    one("resolve", "each_friend", rs.perFriend, -100, 100);
    one("resolve", "unarmed", rs.unarmed, -100, 100);
    many("resolve", "told_again", rs.toldAgain, -100, 100);
    one("resolve", "negotiator", rs.negotiator, -100, 100);
    one("resolve", "less_lethal", rs.lessLethal, -100, 100);
    one("resolve", "stunned", rs.stunned, -100, 100);
    one("resolve", "blast", rs.blast, -100, 100);
    one("resolve", "stunned_fight", rs.stunnedFight, 0, 1);
    one("resolve", "less_lethal_seconds", rs.lessLethalSeconds, 0, 600);
    one("resolve", "not_told", rs.notTold, -100, 100);
    one("resolve", "least_chance", rs.leastChance, 0, 1);
    one("resolve", "most_chance", rs.mostChance, 0, 1);
    one("resolve", "behind_degrees", rs.behindDegrees, 0, 180);
    one("resolve", "side_degrees", rs.sideDegrees, 0, 180);
    many("resolve", "fight", rs.fight, 0, 10);
    many("resolve", "fake", rs.fake, 0, 10);
    many("resolve", "grab", rs.grab, 0, 10);
    many("resolve", "feign", rs.feign, 0, 100);
    one("resolve", "feign_cm", rs.feignCm, 0, 100000);
    one("resolve", "grab_cm", rs.grabCm, 0, 100000);
    one("resolve", "lurk", rs.lurk, 0, 1);
    many("resolve", "hold_seconds", rs.holdSeconds, 0, 600);
    one("resolve", "aimed_range_cm", rs.aimedRangeCm, 0, 100000);
    one("resolve", "gun_seconds", rs.gunSeconds, 0, 600);
    one("resolve", "over_seconds", rs.overSeconds, 0, 600);
    many("resolve", "fake_seconds", rs.fakeSeconds, 0, 10);
    one("resolve", "place_near", rs.placeNear, 0, 1);
    one("resolve", "place_far", rs.placeFar, 0, 1);
    one("resolve", "place_margin", rs.placeMargin, 0, 100);
    one("resolve", "place_stunned", rs.placeStunned, 0, 1);
    many("resolve", "place_speed", rs.placeSpeed, 0.5f, 2);
    one("resolve", "fake_sidearm", rs.fakeSidearm, 0, 1);
    many("resolve", "reach_wait", rs.reachWait, 0, 600);
    many("resolve", "reach_watched", rs.reachWatched, 0, 100);
    many("resolve", "reach_unwatched", rs.reachUnwatched, 0, 100);
    one("resolve", "reach_near_cm", rs.reachNearCm, 0, 100000);
    one("resolve", "reach_patience", rs.reachPatience, 0, 600);
    one("resolve", "reach_yelled", rs.reachYelled, 0, 1);
    one("resolve", "rally", rs.rally, 0, 1);

    auto& stun = t.stun;
    many("stun", "recover_seconds", stun.recoverSeconds, 0, 60);
    one("stun", "recover_jitter", stun.recoverJitter, 0, 1);
    one("stun", "blast_near_cm", stun.blastNearCm, 0, 100000);
    one("stun", "blast_far_cm", stun.blastFarCm, 0, 100000);

    auto& hd = t.hiding;
    one("hiding", "radius_cm", hd.radiusCm, 0, 100000);
    many("hiding", "stay_seconds", hd.staySeconds, 0, 3600);
    many("hiding", "quiet_seconds", hd.quietSeconds, 0, 3600);
    one("hiding", "look_degrees", hd.lookDegrees, 0, 180);
    one("hiding", "gun_cm", hd.gunCm, 0, 100000);

    auto& f = t.fire;
    one("fire", "min_chance_lethal", f.minChanceLethal, 0, 1);
    one("fire", "min_chance_less_lethal", f.minChanceLessLethal, 0, 1);
    many("fire", "discipline", f.discipline, -1, 1);
    many("fire", "panic", f.panic, 0, 1);
    one("fire", "scarcity", f.scarcity, 0, 1);
    one("fire", "comfortable_spares", f.comfortableSpares, 0, 100);
    one("fire", "suppressive_chance", f.suppressiveChance, 0, 1);
    one("fire", "suppressive_reserve", f.suppressiveReserve, 0, 1);
    one("fire", "patient_chance", f.patientChance, 0, 1);
    one("fire", "patient_gain", f.patientGain, 0, 1);
    one("fire", "min_gain", f.minGain, 0, 1);
    one("fire", "tactical_reload_fraction", f.tacticalReloadFraction, 0, 1);

    auto& me = t.melee;
    one("melee", "reach_cm", me.reachCm, 0, 1000);
    one("melee", "ball_cm", me.ballCm, 0, 100);
    one("melee", "front_cm", me.front, -100, 100);
    one("melee", "half_width_cm", me.halfWidth, 1, 200);
    many("melee", "bare_seconds", me.bareSeconds, 0.05f, 3);
    many("melee", "bare_lunge_cm", me.bareLungeCm, 0, 500);
    many("melee", "bare_side_cm", me.bareSideCm, -200, 200);
    many("melee", "rifle_seconds", me.rifleSeconds, 0.05f, 3);
    many("melee", "rifle_lunge_cm", me.rifleLungeCm, 0, 500);
    many("melee", "pistol_seconds", me.pistolSeconds, 0.05f, 3);
    many("melee", "pistol_lunge_cm", me.pistolLungeCm, 0, 500);
    many("melee", "knife_seconds", me.knifeSeconds, 0.05f, 3);
    one("melee", "gap_cm", me.gapCm, 0, 500);
    one("melee", "sigma_along_cm", me.sigmaAlongCm, 0.1f, 200);
    one("melee", "sigma_side_cm", me.sigmaSideCm, 0.1f, 200);
    one("melee", "motion_uncertainty", me.motionUncertainty, 0, 5);
    one("melee", "min_chance", me.minChance, 0, 1);
    many("melee", "discipline", me.discipline, -1, 1);
    one("melee", "injury_misjudge", me.injuryMisjudge, 0, 10);

    auto& k = t.peek;
    one("peek", "see", k.see, 0, 100);
    one("peek", "exposure", k.exposure, 0, 100);
    many("peek", "awareness", k.awareness, 0, 100);
    one("peek", "caution", k.caution, 0, 100);
    one("peek", "reload_exposure", k.reloadExposure, 0, 100);
    one("peek", "travel_per_metre", k.travelPerMetre, 0, 100);
    one("peek", "lean_bonus", k.leanBonus, -100, 100);
    one("peek", "crouch_bonus", k.crouchBonus, -100, 100);
    one("peek", "margin", k.margin, 0, 100);
    one("peek", "lean_cover", k.leanCover, 0, 1);
    one("peek", "peek_only", k.peekOnly, 0, 1);
    one("peek", "look_see", k.lookSee, 0, 100);
    one("peek", "look_enough", k.lookEnough, 0.01f, 1);
    one("peek", "look_exposure", k.lookExposure, 0, 100);
    many("peek", "judge_chance", k.judgeChance, 0, 1);
    many("peek", "past_low_cm", k.pastLowCm, -200, 200);
    many("peek", "past_high_cm", k.pastHighCm, -200, 200);
    one("peek", "guess_low", k.guessLow, 0, 1);
    many("peek", "adjust_seconds", k.adjustSeconds, 0.05f, 600);

    auto& c = t.tactics;
    one("tactics", "near_cm", c.nearCm, 1, 10000);
    one("tactics", "near_weight", c.nearWeight, 0, 100);
    one("tactics", "aim_weight", c.aimWeight, 0, 100);
    one("tactics", "aim_on_degrees", c.aimOnDegrees, 0, 180);
    one("tactics", "aim_wide_degrees", c.aimWideDegrees, 0, 180);
    many("tactics", "reading", c.reading, 0, 10);
    one("tactics", "armed_weight", c.armedWeight, 0, 100);
    one("tactics", "firing_weight", c.firingWeight, 0, 100);
    one("tactics", "hurt_weight", c.hurtWeight, 0, 100);
    one("tactics", "visible_weight", c.visibleWeight, 0, 100);
    one("tactics", "keep_weight", c.keepWeight, 0, 100);
    many("tactics", "search_share", c.searchShare, 0, 1);
    many("tactics", "wait_share", c.waitShare, 0, 1);
    one("tactics", "search_radius_cm", c.searchRadius, 1, 10000);
    one("tactics", "tried_radius_cm", c.triedRadius, 0, 10000);
    one("tactics", "heading_weight", c.headingWeight, 0, 100);
    one("tactics", "opening_weight", c.openingWeight, 0, 100);
    one("tactics", "travel_weight", c.travelWeight, 0, 100);
    one("tactics", "approach_min_cm", c.approachMin, 0, 10000);

    auto& mv = t.maneuver;
    many("tactics", "drive_base", mv.driveBase, 0, 1);
    many("tactics", "drive_jitter", mv.driveJitter, 0, 1);
    one("tactics", "morale_weight", mv.moraleWeight, 0, 10);
    one("tactics", "stress_weight", mv.stressWeight, 0, 10);
    one("tactics", "suppression_weight", mv.suppressionWeight, 0, 10);
    one("tactics", "injury_weight", mv.injuryWeight, 0, 10);
    one("tactics", "friend_weight", mv.friendWeight, 0, 10);
    one("tactics", "outnumbered_weight", mv.outnumberedWeight, 0, 10);
    one("tactics", "low_ammo_share", mv.lowAmmoShare, 0, 1);
    one("tactics", "low_ammo_weight", mv.lowAmmoWeight, 0, 10);
    one("tactics", "unarmed_far_cm", mv.unarmedFarCm, 0, 100000);
    one("tactics", "unarmed_weight", mv.unarmedWeight, 0, 10);
    one("tactics", "advance_drive", mv.advanceDrive, -10, 10);
    one("tactics", "hold_drive", mv.holdDrive, -10, 10);
    many("tactics", "contact_age", mv.contactAge, 0, 600);
    many("tactics", "commit_seconds", mv.commitSeconds, 0, 600);
    one("tactics", "flank_chance", mv.flankChance, 0, 1);
    one("tactics", "flank_suppression", mv.flankSuppression, 0, 1);
    one("tactics", "flank_path_ratio", mv.flankPathRatio, 1, 10);
    one("tactics", "buddy_seconds", mv.buddySeconds, 0, 600);
    one("tactics", "buddy_cm", mv.buddyCm, 0, 100000);
    one("tactics", "follow_behind_cm", mv.followBehindCm, 0, 10000);
    one("tactics", "follow_side_cm", mv.followSideCm, 0, 10000);
    one("tactics", "followers", mv.followers, 0, 16);
    one("tactics", "kick_drive", mv.kickDrive, -10, 10);
    one("tactics", "reckless_drive", mv.recklessDrive, -10, 10);
    one("tactics", "peek_age", mv.peekAge, 0, 600);
    many("tactics", "pull_ajar", mv.pullAjar, 0, 1);
    many("tactics", "pull_open", mv.pullOpen, 0, 1);
    many("tactics", "pull_look", mv.pullLook, 0, 1);
    many("tactics", "kick_blocked", mv.kickBlocked, 0, 1);
    many("tactics", "blocked_seconds", mv.blockedSeconds, 0, 60);
    one("tactics", "kick_stun_low", mv.kickStunLow, 0, 60);
    one("tactics", "kick_stun_high", mv.kickStunHigh, 0, 60);
    one("tactics", "kick_shove", mv.kickShove, 0, 2000);
    one("tactics", "disarm_low", mv.disarmLow, 0, 1);
    one("tactics", "disarm_high", mv.disarmHigh, 0, 1);
    many("tactics", "disarm_detour_cm", mv.disarmDetourCm, 0, 100000);
    many("tactics", "disarm_pace", mv.disarmPace, 0.3f, 3);
    one("tactics", "throw_cooldown", mv.throwCooldown, 0, 600);
    many("tactics", "throw_age", mv.throwAge, 0, 600);
    many("tactics", "throw_chance", mv.throwChance, 0, 1);
    one("tactics", "throw_uncertainty_cm", mv.throwUncertaintyCm, 0, 10000);
    one("tactics", "throw_room_uncertainty_cm", mv.throwRoomUncertaintyCm, 0, 10000);
    one("tactics", "throw_min_cm", mv.throwMinCm, 0, 100000);
    one("tactics", "throw_min_untrained_cm", mv.throwMinUntrainedCm, 0, 100000);
    one("tactics", "throw_max_cm", mv.throwMaxCm, 0, 100000);
    one("tactics", "launcher_min_cm", mv.launcherMinCm, 0, 100000);
    one("tactics", "launcher_max_cm", mv.launcherMaxCm, 0, 100000);
    one("tactics", "friend_blast_cm", mv.friendBlastCm, 0, 10000);
    one("tactics", "cluster_cm", mv.clusterCm, 0, 10000);

    auto& cv = t.cover;
    many("penetration", "window", cv.window, 0, 60);
    one("penetration", "heard_uncertainty_cm", cv.heardUncertaintyCm, 0, 10000);
    one("penetration", "follow_uncertainty_cm", cv.followUncertaintyCm, 0, 10000);
    one("penetration", "kicked_door_seconds", cv.kickedDoorSeconds, 0, 600);
    one("penetration", "spray_stress", cv.sprayStress, 0, 1);
    one("penetration", "spray_rounds", cv.sprayRounds, 0, 60);
    one("penetration", "kill_rounds", cv.killRounds, 0, 60);
    one("penetration", "kill_value", cv.killValue, 0, 1);
    one("penetration", "suppress_rounds", cv.suppressRounds, 0, 60);
    one("penetration", "suppress_age", cv.suppressAge, 0, 60);
    one("penetration", "suppress_interval", cv.suppressInterval, 0, 600);
    one("penetration", "gap_seconds", cv.gapSeconds, 0, 60);
    one("penetration", "reserve_share", cv.reserveShare, 0, 1);
    one("penetration", "friend_margin_cm", cv.friendMarginCm, 0, 10000);
    one("penetration", "past_target_cm", cv.pastTargetCm, 0, 10000);
    many("penetration", "break_off", cv.breakOff, 0, 1);
    one("penetration", "officer_margin_cm", cv.officerMarginCm, 0, 10000);

    auto& go = t.movement;
    one("movement", "walk_share", go.walkShare, 0.1f, 2);
    one("movement", "walk_pace", go.walkPace, 10, 1000);
    one("movement", "hurry_pace", go.hurryPace, 10, 1000);
    one("movement", "civilian_calm", go.civilianCalm, 10, 1000);
    one("movement", "escort_factor", go.escortFactor, 0.1f, 1);
    one("movement", "fire_max_speed", go.fireMaxSpeed, 0, 2000);
    one("movement", "fire_settle_seconds", go.fireSettleSeconds, 0, 10);
    one("movement", "duck_at", go.duckAt, 0, 1);
    one("movement", "rise_below", go.riseBelow, 0, 1);
    one("movement", "rise_seconds", go.riseSeconds, 0, 60);
    one("movement", "down_seconds", go.downSeconds, 0, 60);
    one("movement", "up_seconds", go.upSeconds, 0, 60);
    one("movement", "crouch_on_move", go.crouchOnMove, 0, 1);
    one("movement", "still_speed", go.stillSpeed, 0, 1000);
    one("movement", "door_seconds", go.doorSeconds, 0, 60);
    one("movement", "door_depth_cm", go.doorDepth, 0, 500);
    one("movement", "corridor_ahead_cm", go.corridorAhead, 0, 10000);
    one("movement", "corridor_half_cm", go.corridorHalf, 0, 1000);
    one("movement", "line_margin_cm", go.lineMargin, 0, 1000);
    one("movement", "line_ahead_cm", go.lineAhead, 0, 2000);
    one("movement", "line_length_cm", go.lineLength, 0, 20000);
    one("movement", "wait_seconds", go.waitSeconds, 0, 60);
    one("movement", "spacing_cm", go.spacing, 0, 1000);

    auto& rf = t.randomFire;
    many("random_fire", "chance", rf.chance, 0, 1);
    one("random_fire", "burst_least", rf.burstLeast, 0.2f, 10);
    one("random_fire", "burst_most", rf.burstMost, 0.2f, 10);
    one("random_fire", "pause_least", rf.pauseLeast, 1, 3600);
    one("random_fire", "pause_most", rf.pauseMost, 1, 3600);
    one("random_fire", "pause_spread", rf.pauseSpread, 0, 0.9f);
    one("random_fire", "calm_seconds", rf.calmSeconds, 0, 600);
    one("random_fire", "reach_least_cm", rf.reachLeastCm, 100, 5000);
    one("random_fire", "reach_most_cm", rf.reachMostCm, 100, 5000);
    one("random_fire", "room_cm", rf.roomCm, 0, 1000);
    one("random_fire", "spare_cm", rf.spareCm, 0, 5000);
    one("random_fire", "spare_degrees", rf.spareDegrees, 0, 180);

    auto& th = t.throwing;
    one("throwing", "nearest_cm", th.nearestCm, 100, 5000);
    one("throwing", "farthest_cm", th.farthestCm, 100, 5000);
    one("throwing", "friend_cm", th.friendCm, 0, 5000);
    one("throwing", "doubt_cm", th.doubtCm, 0, 5000);
    one("throwing", "together_cm", th.togetherCm, 0, 5000);
    one("throwing", "beside_cm", th.besideCm, 0, 5000);
    one("throwing", "tries", th.tries, 1, 40);
    one("throwing", "fresh_seconds", th.freshSeconds, 0, 120);
    one("throwing", "swept_share", th.sweptShare, 0.1f, 1);
    one("throwing", "holding_cm", th.holdingCm, 0, 5000);
    one("throwing", "watching_degrees", th.watchingDegrees, 0, 180);

    auto& ch = t.charge;
    one("charge", "reach_cm", ch.reachCm, 0, 1000);
    one("charge", "chest_cm", ch.chestCm, 20, 200);
    one("charge", "off_cm", ch.offCm, 5, 100);
    one("charge", "parts", ch.parts, 1, 5);
    one("charge", "body_cm", ch.bodyCm, 0, 60);

    auto& hu = t.hunt;
    one("hunt", "threshold_least", hu.thresholdLeast, 0, 1);
    one("hunt", "threshold_most", hu.thresholdMost, 0, 1);
    one("hunt", "size_least", hu.sizeLeast, 0, 3);
    one("hunt", "size_most", hu.sizeMost, 0, 3);
    one("hunt", "police_cm", hu.policeCm, 0, 100000);
    one("hunt", "walk_cm", hu.walkCm, 0, 100000);
    one("hunt", "ease_seconds", hu.easeSeconds, 0, 600);
    one("hunt", "ease_least", hu.easeLeast, 0, 1);
    one("hunt", "exit_cm", hu.exitCm, 0, 100000);
    one("hunt", "apart_cm", hu.apartCm, 0, 100000);
    one("hunt", "stop_cm", hu.stopCm, 0, 10000);
    one("hunt", "revisit_seconds", hu.revisitSeconds, 0, 3600);
    one("hunt", "look_least", hu.lookLeast, 0, 60);
    one("hunt", "look_most", hu.lookMost, 0, 60);
    one("hunt", "attended_cm", hu.attendedCm, 0, 10000);
    one("hunt", "known_seconds", hu.knownSeconds, 0, 600);
    one("hunt", "doubt_least", hu.doubtLeast, 0, 60);
    one("hunt", "doubt_most", hu.doubtMost, 0, 60);

    auto& people = t.civilians;
    many("civilians", "common_weights", people.commonWeights, 0, 1000);
    many("civilians", "hostile_weights", people.hostileWeights, 0, 1000);
    one("civilians", "hold_seconds", people.holdSeconds, 0, 60);
    one("civilians", "shout_seconds", people.shoutSeconds, 0, 60);
    one("civilians", "police_aim_cm", people.policeAimCm, 0, 10000);
    one("civilians", "run_from_police_cm", people.runFromPoliceCm, 0, 10000);
    one("civilians", "gunman_close_cm", people.gunmanCloseCm, 0, 10000);
    one("civilians", "freeze_stress", people.freezeStress, 0, 1);
    one("civilians", "near_cm", people.nearCm, 0, 100000);
    one("civilians", "fresh_seconds", people.freshSeconds, 0, 600);
    one("civilians", "watch_seconds", people.watchSeconds, 0, 600);
    one("civilians", "quiet_seconds", people.quietSeconds, 0, 3600);
    one("civilians", "shaken_seconds", people.shakenSeconds, 0, 3600);
    one("civilians", "think_seconds", people.thinkSeconds, 0.05f, 2);
    one("civilians", "refuge_tries", people.refugeTries, 1, 64);
    one("civilians", "refuge_keep_off_cm", people.refugeKeepOffCm, 300, 100000);
    many("civilians", "gas_seconds", people.gasSeconds, 0, 60);
    one("civilians", "gas_clear_cm", people.gasClearCm, 0, 2000);

    auto& trap = t.ambush;
    many("ambush", "join_chance", trap.joinChance, 0, 1);
    one("ambush", "delay_min_seconds", trap.delayMin, 0, 600);
    one("ambush", "delay_max_seconds", trap.delayMax, 0, 600);
    one("ambush", "quiet_seconds", trap.quietSeconds, 1, 3600);
    one("ambush", "gunshot_cm", trap.gunshotCm, 0, 100000);
    one("ambush", "suppressed_cm", trap.suppressedCm, 0, 100000);
    one("ambush", "explosion_cm", trap.explosionCm, 0, 100000);
    one("ambush", "breach_cm", trap.breachCm, 0, 100000);
    one("ambush", "shout_cm", trap.shoutCm, 0, 100000);
    one("ambush", "scream_cm", trap.screamCm, 0, 100000);
    one("ambush", "wall_divisor", trap.wallDivisor, 1, 10);
    one("ambush", "away_cm", trap.awayCm, 0, 100000);
    one("ambush", "fight_seconds", trap.fightSeconds, 0, 600);
    one("ambush", "walk_max_cm", trap.walkMaxCm, 0, 100000);
    one("ambush", "choke_from_noise_cm", trap.chokeFromNoiseCm, 0, 100000);
    one("ambush", "spot_min_cm", trap.spotMinCm, 50, 10000);
    one("ambush", "spot_ideal_cm", trap.spotIdealCm, 50, 10000);
    one("ambush", "spot_max_cm", trap.spotMaxCm, 50, 10000);
    one("ambush", "spot_max_shown", trap.spotMaxShown, 0, 1);
    one("ambush", "give_up_seconds", trap.giveUpSeconds, 0, 3600);
    one("ambush", "sprung_seconds", trap.sprungSeconds, 0, 600);
    one("ambush", "move_unseen", trap.moveUnseen, 0, 1);

    auto& ear = t.hearing;
    many("hearing", "steps_cm", ear.stepsCm, 0, 10000);
    one("hearing", "door_cm", ear.doorCm, 0, 10000);
    one("hearing", "loud_cm", ear.loudCm, 0, 100000);
    one("hearing", "faint", ear.faint, 1, 10);
    one("hearing", "wall", ear.wall, 1, 20);
    one("hearing", "wall_loud", ear.wallLoud, 1, 20);
    one("hearing", "shut_door", ear.shutDoor, 0, 5);
    one("hearing", "floor", ear.floor, 1, 20);
    one("hearing", "outside", ear.outside, 1, 20);
    one("hearing", "music", ear.music, 1, 20);
    one("hearing", "music_near_cm", ear.musicNearCm, 0, 100000);
    one("hearing", "music_far_cm", ear.musicFarCm, 0, 100000);
    one("hearing", "over_music_cm", ear.overMusicCm, 0, 100000);

    auto& br = t.brace;
    many("brace", "chance", br.chance, 0, 1);
    one("brace", "quiet_seconds", br.quietSeconds, 1, 3600);
    one("brace", "hold_seconds", br.holdSeconds, 1, 600);

    auto& roe = t.roe;
    one("roe", "gun_on_degrees", roe.gunOnDegrees, 1, 90);
    one("roe", "advance_speed", roe.advanceSpeed, 1, 1000);
    one("roe", "advance_degrees", roe.advanceDegrees, 1, 90);
    one("roe", "blade_cm", roe.bladeCm, 0, 5000);
    one("roe", "force_seconds", roe.forceSeconds, 0, 60);
    one("roe", "threat_lasts_seconds", roe.threatLasts, 0, 60);
    one("roe", "shout_seconds", roe.shoutSeconds, 0, 60);
    many("roe", "chance_seconds", roe.chanceSeconds, 0, 60);
    one("roe", "break_off_seconds", roe.breakOffSeconds, 0, 600);
    one("roe", "quiet_seconds", roe.quietSeconds, 0, 600);
    one("roe", "hostage_chance", roe.hostageChance, 0, 1);
}

std::string_view Trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    const auto last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}

bool OwnsSection(Tuning& tuning, std::string_view section) {
    bool owned = false;
    ForEachField(tuning, [&](const char* s, const char*, std::span<float>, float, float) {
        owned = owned || section == s;
    });
    return owned;
}

bool ParseNumbers(std::string_view text, std::vector<float>& out) {
    out.clear();
    while (true) {
        const auto comma = text.find(',');
        std::string_view item = Trim(text.substr(0, comma));
        if (!item.empty() && item.front() == '+') item.remove_prefix(1);
        float value = 0;
        const char* end = item.data() + item.size();
        const auto result = std::from_chars(item.data(), end, value);
        if (item.empty() || result.ec != std::errc() || result.ptr != end || !std::isfinite(value))
            return false;
        out.push_back(value);
        if (comma == std::string_view::npos) return true;
        text.remove_prefix(comma + 1);
    }
}

}  // namespace

bool ParseTuning(std::string_view text, Tuning& tuning, std::vector<std::string>* errors,
                 bool skipForeignSections) {
    bool clean = true;
    int lineNumber = 0;
    auto fail = [&](const std::string& why) {
        clean = false;
        if (errors) errors->push_back("line " + std::to_string(lineNumber) + ": " + why);
    };

    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);  // UTF-8 BOM

    std::string section;
    std::vector<float> numbers;
    while (!text.empty()) {
        const auto newline = text.find('\n');
        std::string_view line = text.substr(0, newline);
        text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
        ++lineNumber;

        line = Trim(line.substr(0, line.find_first_of(";#")));
        if (line.empty()) continue;
        if (line.front() == '[') {
            if (line.back() != ']') {
                fail("unterminated section header");
                section.clear();
            } else {
                section = Trim(line.substr(1, line.size() - 2));
            }
            continue;
        }
        if (skipForeignSections && !OwnsSection(tuning, section)) continue;
        const auto equals = line.find('=');
        if (equals == std::string_view::npos) {
            fail("expected key = value");
            continue;
        }
        const std::string_view key = Trim(line.substr(0, equals));
        const std::string name = section + "." + std::string(key);
        if (!ParseNumbers(line.substr(equals + 1), numbers)) {
            fail("bad number for " + name);
            continue;
        }

        bool found = false;
        ForEachField(tuning, [&](const char* s, const char* k, std::span<float> values, float low,
                                 float high) {
            if (found || section != s || key != k) return;
            found = true;
            if (numbers.size() != values.size()) {
                fail(name + " needs " + std::to_string(values.size()) + " value(s)");
                return;
            }
            for (std::size_t i = 0; i < values.size(); ++i) {
                values[i] = std::clamp(numbers[i], low, high);
                if (values[i] != numbers[i]) fail(name + " was out of range and has been clamped");
            }
        });
        // In files up to 1.3.0: what counts as running, and how far it carried. Now [hearing] steps_cm.
        if (!found && name != "brace.run_speed_cm" && name != "brace.hear_cm") fail("unknown setting " + name);
    }
    return clean;
}

std::string FormatTuning(const Tuning& tuning) {
    Tuning copy = tuning;
    std::string out, section;
    ForEachField(copy, [&](const char* s, const char* k, std::span<float> values, float, float) {
        if (section != s) {
            if (!out.empty()) out += '\n';
            section = s;
            out += "[" + section + "]\n";
        }
        out += k;
        out += " = ";
        for (std::size_t i = 0; i < values.size(); ++i) {
            char buffer[64];
            const auto result = std::to_chars(buffer, buffer + sizeof buffer, values[i],
                                              std::chars_format::fixed);
            if (i) out += ", ";
            out.append(buffer, result.ptr);
        }
        out += '\n';
    });
    return out;
}

const Tuning& GetTuning() { return g_tuning; }

void SetTuning(const Tuning& tuning) { g_tuning = tuning; }

}  // namespace neoai
