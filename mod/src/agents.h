// What NeoAI knows about each character in the level, and how that maps onto the core's
// inputs. Game thread only.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include <neoai/character.h>
#include <neoai/core.h>
#include <neoai/engage.h>
#include <neoai/tactics.h>

#include "ambush.h"
#include "civilian.h"
#include "duel.h"
#include "handover.h"
#include "hiding.h"
#include "identity.h"
#include "lean.h"
#include "movement.h"
#include "placement.h"
#include "pose.h"
#include "resolve.h"
#include "roe.h"
#include "sdk.h"
#include "search.h"
#include "tactics.h"

namespace mod {

struct Sight {
    float visible = 0;     // 0..1 at the last look
    double since = 0;      // in view continuously since
    double last = -100;    // last look that saw anything
    float offAngle = 0;    // degrees between the gun and them when they came into view
    neoai::Vec3 moving;    // how they were moving at that last look
    neoai::Vec3 facing;    // ...and which way they faced
    // Taking them in, this time they came into view (senses::Sighted).
    neoai::Sighting sighting;
    std::uint64_t draw = 0;
    double from = -100;      // when they are taken to have appeared: between two looks
    double actsAt = -100;    // nothing is done about them before this
};

// Someone who is no threat, as last seen: who to stay with, and who not to hit.
struct Seen {
    double last = -100;
    neoai::Vec3 location, moving, facing;
    neoai::Role role = neoai::Role::Civilian;
    bool armed = false, active = false;
};

// Rounds sent at a place rather than at someone, a TryFireWeapon call each (fire.cpp).
struct BlindString {
    bool active = false;
    bool launcher = false;             // one projectile, no ballistic error added
    bool exact = false;                // staged by a test: aimed dead on, to measure the round
    bool bySound = false;              // at where they were heard, not seen
    double wallsAt = -1000;            // when what is in between was last counted (tactics.cpp)
    neoai::CoverFire kind = neoai::CoverFire::None;
    neoai::Vec3 aim;
    std::string about;                 // what set it off, for the log (unseen.h)
    neoai::ShooterState shooter;
    std::uint64_t seed = 0;
    int planned = 0, fired = 0;
    int claims = 0, aims = 0;  // times the game took up a round, and got as far as aiming it
    int magazineBefore = 0;
    double startedAt = 0, roundAt = 0;
    const SDK::UObject* activity = nullptr;
    int activityIndex = -1;
    const SDK::UObject* weapon = nullptr;
};

// A burst or a string of automatic fire being carried out, a round per TryFireWeapon call.
struct Volley {
    bool active = false;
    neoai::ActorId target = 0;
    const SDK::UObject* activity = nullptr;  // the game's combat activity that pulled the trigger
    int activityIndex = -1;
    const SDK::UObject* weapon = nullptr;
    neoai::FirePlan plan;
    neoai::ShooterState shooter;  // as it was when the trigger was pulled
    std::uint64_t seed = 0;
    int planned = 0, fired = 0;
    int magazineBefore = 0;
    double roundAt = 0;           // when the last round left, or the string began
};

// A trigger pull asked for from outside the game's own choosing (ambush.cpp), made from the frame
// tick until `until` through the same checks as the game's.
struct Urge {
    neoai::ActorId target = 0;
    double until = -100;
    const char* why = nullptr;  // why it could not be made, as last logged
};

// NeoAI's own trigger (fire.cpp): whom they are on, when they may open on them, and what the
// game's AI last pulled at.
struct Engagement {
    neoai::ActorId target = 0;
    int attack = 0;            // counts attacks, for the draw of what each is aimed at
    double choseAt = -100;     // when that was last drawn
    double lawfulAt = -100;    // officers: last time the rules allowed a round at them
    double seen = -100;        // last frame they were on this one
    neoai::ActorId asked = 0;
    double askedAt = -100;
    double raisedAt = -1;      // when the gun was asked up for it; negative: it was up
    double offSince = -1;      // the gun has been off them since; negative: it is on them
    double turnedAt = -100;
    const char* gate = "not asked";  // where the last round asked about stopped, for the log
    std::string held;                // and why HoldTrigger last kept it
};

// What was last made out of the target; kept briefly, the traces are the dear part.
struct BodyCache {
    neoai::ActorId target = 0;
    double at = -100;
    neoai::BodyView body;
    float visible = 0;
};

struct Agent {
    SDK::AReadyOrNotCharacter* actor = nullptr;
    int index = -1;  // object table slot: tells a recycled pointer from the original
    neoai::ActorId id = 0;
    neoai::Role role = neoai::Role::Civilian;
    neoai::Skill skill = neoai::Skill::Amateur;
    bool ai = false;
    std::string archetype;
    identity::State who;
    neoai::Traits traits;  // what is their own of what their faction and skill level give
    std::uint64_t draws = 0;
    bool issued = false;  // whether they get a grenade has been decided (kit.h)

    // Read from the game on every refresh.
    neoai::Vec3 location, velocity;
    float health = 1;
    bool down = false;       // dead, unconscious or incapacitated
    bool compliant = false;  // surrendered or arrested
    bool feigning = false;   // a suspect playing dead: to the police one more body
    bool rising = false;     // ...getting up from it: in plain view, and no use to themselves yet
    bool reportedDown = false;  // allies have already reacted to losing them
    bool reportedGivenUp = false;  // ...to their giving up

    // Mind.
    neoai::Memory memory;
    std::map<neoai::ActorId, Sight> sights;
    float stress = 0, morale = 1, suppression = 0;
    float writtenStress = -1;  // what we last put into the game's own stress value
    float gameStress = -1;     // what it would be had we not, kept while we write it; else -1
    float surprise = 0;        // of the last first contact
    double surpriseAt = -100;
    double noticedAt = -100;   // when the current threat was first noticed
    float noticeSeconds = 0;   // ...and how long it takes them to act on that
    double threatAt = -100;    // last time a threat was seen, heard close by or shot near us
    double seenAt = -100;      // last time one was seen
    double blindedAt = -100;   // last time they were found flashed
    double nextSense = 0;
    double lookedAt = -100;    // last time they looked around (senses::Look)
    double targetedAt = -100;  // last time their targeting component ticked (targeting.cpp)
    bool surrenderLatched = false;
    float surrenderOdds = 0;
    // A civilian who has given up once (neoai::GivenUp): the player's to order about, and
    // left to the game, also while an order has them walking and no longer "surrendered".
    bool gaveUp = false;

    // Shooting.
    neoai::ActorId targetId = 0;
    double targetSince = 0, targetSeen = -100;
    float acquireDegrees = 0;  // how far off the gun was when targetId was taken up
    float turnRate = 0;        // deg/s the view is swinging, smoothed
    neoai::Vec3 lastView;
    double viewAt = -100;
    BodyCache look;
    Volley volley;
    Urge urge;
    neoai::FireMode planMode = neoai::FireMode::Single;  // the last pull, for the readout
    int planRounds = 0;
    double planAt = -100;
    int recentShots = 0;
    double lastShot = -100;
    double aimUntil = 0;  // ImproveAim: the weapon counts as shouldered until then
    double aimSince = -1;  // since when the sights have been coming up, -1: they are down
    bool aimSet = false, aimAtSet = false;  // the game's aim flags that NeoAI raised
    float trueChance = -1, perceivedChance = -1;
    double chanceAt = -100;
    int fired = 0, held = 0;
    std::uint64_t shotSeed = 0;
    neoai::ActorId triggerTarget = 0;  // whom the trigger was last held on, and when
    double heldAt = -100, countedAt = -100;

    neoai::AimBuild aim;       // built up on whoever they are shooting at (duel.cpp)
    duel::State duel;

    // Less-lethal hits (natives.cpp): the last, and what came of it.
    double stunnedAt = -100;
    double stunBegan = -100;   // the first of what counts as that one
    bool shrugged = false;
    // Being stopped, by whatever it is (Stopped): since when, and the last of it (mind.cpp).
    double stoppedAt = -100, stoppedLast = -100;
    double shockedLast = -100;    // ...by a flash, gas, a sting, a taser or pepper spray
    float recoverSeconds = 0;     // to find their feet after it, drawn each time
    float daze = 0;               // 1 while in it, down to 0 over those
    float blast = 0;              // how hard the last charge on a door hit them, 0..1, and when
    double blastAt = -100;
    double hurtByPoliceAt = -100;

    // Melee (melee.cpp).
    float swingChance = -1, swingPerceived = -1;  // of the swing last weighed, for the readout
    double swingAt = -100;
    double swingAskedAt = -100, swingHeldAt = -100, swingLoggedAt = -100;
    int swings = 0, swingsHeld = 0;

    // Rate limits, so one burst is not thirty separate frights.
    double gunshotAt = -100, gunfireHeardAt = -100, shotAtAt = -100, woundedAt = -100, screamAt = -100,
           surprisedAt = -100, breachAt = -100, screamedAt = -100;

    // What the stock AI has been denied (targeting.cpp), so that it can be given back.
    struct Denied {
        double firstWanted = -100;   // when stock first had them down as seen and NeoAI had not
        double since = -100;         // the veto in force since
        double liftedAt = -100;
    };
    std::map<neoai::ActorId, Denied> denied;
    neoai::ActorId chosenThreat = 0;  // of those in view, the one NeoAI has it take on
    const SDK::UObject* heldActivity = nullptr;    // the investigate activity whose quarry we hid
    int heldActivityIndex = -1;
    neoai::ActorId heldQuarry = 0;

    lean::State lean;
    pose::Kept pose;  // held posed while the game would have them frozen
    placement::State place;
    search::State search;
    tactics::State tactic;
    movement::State move;
    civilian::State civ;
    resolve::State stand;
    handover::State handover;
    roe::State rules;
    hiding::State hide;
    // Others of their side with them while the police are about (mind.cpp): how many count
    // now, and who has joined them so far.
    int company = 0;
    std::set<neoai::ActorId> joined;
    ambush::State ambush;
    // The loud music round them: every other sound is this many times as far off (music.h).
    float noise = 1;
    double noiseAt = -100;  // when that was last worked out
    // The last shot or blast heard, and where hearing put it (senses.cpp).
    double bangAt = -1000;
    neoai::Vec3 bangPlace;
    // The last sound of each that told where from well enough to shoot at (senses.cpp).
    struct HeardOf {
        double at = -1000;
        float off = 0;  // cm, as it really was
        neoai::Heard heard;
    };
    std::map<neoai::ActorId, HeardOf> heardOf;
    // The last door heard being kicked, and shots at things out of view (unseen.cpp).
    struct Kick {
        const SDK::UObject* door = nullptr;
        int doorIndex = -1;
        double at = -1000;
        neoai::Heard heard;
        bool told = false;  // the log has that it may not be fired at
    } kick;
    double lastOpenAt = -100;  // when it was last seen whether the place their enemy was in lies open
    bool lastOpen = false;
    double unseenAt = -100;    // the last such shot in the log, and where at
    neoai::Vec3 unseenPlace;
    BlindString blind;
    Engagement engage;
    std::map<neoai::ActorId, Seen> others;  // friends and civilians seen (senses.cpp)
    double nextAround = 0;                   // ...looked for again then
    double nextLights = 0;                   // an officer: looks to your light and lasers (lights.h)

    std::string decision = "-";
    double decisionAt = -100;

    void Decide(double now, std::string text);
    // Another each time, for what is drawn afresh at every occasion.
    std::uint64_t Seed() { return neoai::MixSeed(id, 0x9E3779B97F4A7C15ull * ++draws); }
    bool Active() const { return !down && !compliant && !feigning; }  // sees, thinks and acts
    // The first-contact surprise, held for a few seconds after it happened.
    float Surprise(double now) const;
    // Flashbang, gas, sting, taser or pepper spray still in effect.
    bool Shocked() const;
    // 0..1: the same, and what is left of it while they find their feet.
    float Impairment() const;
    // Too far gone to use a weapon or make a move.
    bool Dazed() const { return Impairment() > 0.3f; }
    // Shocked, or hit by a beanbag, a pepperball or a rubber ball.
    bool Stopped() const;
    // Whether such a shock, or how much of a charge on a door, is this lately over or still on.
    bool ShockedWithin(double now, float seconds) const { return now - shockedLast < seconds; }
    float BlastWithin(double now, float seconds) const { return now - blastAt < seconds ? blast : 0.0f; }
    // Whether stress is kept for them: every AI, and the player when [Features]
    // PlayerPenalties puts it on their aim.
    bool Feels() const;
    // Flashed, so seeing nothing. Gas and the rest leave the eyes working.
    bool Blinded() const;
};

// Whether `other` is someone `self` would treat as a threat.
bool IsThreat(const Agent& self, const Agent& other);
// Whether both are of the police, or both suspects.
bool SameSide(const Agent& self, const Agent& other);
// Whether they stand lower than upright: also a suspect, whose crouch is NeoAI's own (lean.h).
bool Crouched(const Agent& agent);
// Whether they have a gun up and ready to fire.
bool GunUp(const Agent& agent);

struct Gun {
    SDK::ABaseMagazineWeapon* weapon = nullptr;
    std::string name;
    neoai::WeaponProfile profile;
    int rounds = 0;       // in the weapon
    int spares = 0;       // spare magazines that still hold rounds
    int total = 0;
};
Gun ReadGun(const Agent& agent, double now);

// Raises or lowers the character's own aim state after aimUntil, and notes since when the
// sights have been coming up. `change` false lowers what NeoAI raised.
void UpdateAim(Agent& agent, double now, bool change);

// Everything but secondsOnTarget and clearanceCm, which depend on what is being aimed at.
neoai::ShooterState ShooterOf(const Agent& agent, const Gun& gun, double now);

class Roster {
public:
    // Adds characters that have appeared, drops those that are gone, reads their state.
    void Refresh(SDK::UWorld* world, double now);
    void Clear();
    Agent* Find(const SDK::UObject* actor) const;
    Agent* ById(neoai::ActorId id) const;
    const std::vector<Agent*>& All() const { return list_; }

private:
    std::unordered_map<const SDK::UObject*, std::unique_ptr<Agent>> byActor_;
    std::vector<Agent*> list_;
};

}  // namespace mod
