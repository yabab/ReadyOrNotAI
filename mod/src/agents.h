// What NeoAI knows about each character in the level, and how that maps onto the core's
// inputs. Game thread only.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <neoai/core.h>

#include "sdk.h"

namespace mod {

struct Sight {
    float visible = 0;     // 0..1 at the last look
    double since = 0;      // in view continuously since
    double last = -100;    // last look that saw anything
};

struct Agent {
    SDK::AReadyOrNotCharacter* actor = nullptr;
    int index = -1;  // object table slot: tells a recycled pointer from the original
    neoai::ActorId id = 0;
    neoai::Role role = neoai::Role::Civilian;
    neoai::Skill skill = neoai::Skill::Amateur;
    bool ai = false;
    std::string archetype;

    // Read from the game on every refresh.
    neoai::Vec3 location, velocity;
    float health = 1;
    bool down = false;       // dead, unconscious or incapacitated
    bool compliant = false;  // surrendered or arrested
    bool reportedDown = false;  // allies have already reacted to losing them

    // Mind.
    neoai::Memory memory;
    std::map<neoai::ActorId, Sight> sights;
    float stress = 0, morale = 1, suppression = 0;
    float writtenStress = -1;  // what we last put into the game's own stress value
    float surprise = 0;        // of the last first contact
    double surpriseAt = -100;
    double noticedAt = -100;   // when the current threat was first noticed
    double threatAt = -100;    // last time a threat was seen, heard close by or shot near us
    double nextSense = 0;
    bool surrenderLatched = false;
    float surrenderOdds = 0;

    // Shooting.
    neoai::ActorId targetId = 0;
    double targetSince = 0, targetSeen = -100;
    int recentShots = 0;
    double lastShot = -100;
    double aimUntil = 0;  // ImproveAim: the weapon counts as shouldered until then
    float trueChance = -1, perceivedChance = -1;
    double chanceAt = -100;
    int fired = 0, held = 0;
    std::uint64_t shotSeed = 0;
    neoai::ActorId triggerTarget = 0;  // whom the trigger was last held on, and when
    double heldAt = -100, countedAt = -100;

    // Rate limits, so one burst is not thirty separate frights.
    double gunshotAt = -100, gunfireHeardAt = -100, shotAtAt = -100, woundedAt = -100, screamAt = -100,
           surprisedAt = -100;

    std::string decision = "-";
    double decisionAt = -100;

    void Decide(double now, std::string text);
    bool Active() const { return !down && !compliant; }  // can still see, think and act
    // The first-contact surprise, held for a few seconds after it happened.
    float Surprise(double now) const;
    // 0..1: flashbang, gas, sting or taser still in effect.
    float Impairment() const;
};

// Whether `other` is someone `self` would treat as a threat.
bool IsThreat(const Agent& self, const Agent& other);

struct Gun {
    SDK::ABaseMagazineWeapon* weapon = nullptr;
    neoai::WeaponProfile profile;
    int rounds = 0;       // in the weapon
    int spares = 0;       // spare magazines that still hold rounds
    int total = 0;
    float movementSpread = 0;  // degrees per cm/s the game itself adds to every shot on the move
};
Gun ReadGun(const Agent& agent);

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
