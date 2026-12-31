#include "agents.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include "config.h"
#include "game.h"
#include "log.h"
#include "parity.h"
#include "weapons.h"

namespace mod {
namespace {

constexpr float kBelowTheMap = -5000.0f;  // parked actors (cinematic stand-ins) live down here

// The body goes limp for it and is stood up by an animation, or has yet to find its feet. The game takes no
// surrender from them while that animation is the one playing, a little longer than it says it recovers.
bool GettingUp(const SDK::AReadyOrNotCharacter* actor) {
    const auto* body = static_cast<const SDK::ACyberneticCharacter*>(actor);
    if (body->bRecoveringFromRagdoll || actor->IsInRagdoll()) return true;
    return game::IsAlive(body->LastGetUpMontage) && actor->GetCurrentMontage() == body->LastGetUpMontage;
}

void ReadState(Agent& agent) {
    SDK::AReadyOrNotCharacter* actor = agent.actor;
    const bool lay = agent.feigning || agent.rising;
    agent.location = game::Location(actor);
    agent.velocity = game::Velocity(actor);
    const float maximum = actor->GetMaxHealth();
    agent.health = maximum > 0 ? std::clamp(actor->GetCurrentHealth() / maximum, 0.0f, 1.0f) : 1.0f;
    agent.down = actor->IsDeadOrUnconscious() || actor->IsIncapacitated();
    agent.compliant = actor->IsSurrendered() || actor->IsArrested();
    agent.feigning = agent.ai && agent.role == neoai::Role::Suspect && !agent.down && !agent.compliant &&
                     game::IsA(actor, SDK::ACyberneticCharacter::StaticClass()) &&
                     static_cast<const SDK::ACyberneticCharacter*>(actor)->bIsPlayingDead;
    agent.rising = lay && !agent.feigning && !agent.down && !agent.compliant && GettingUp(actor);
    if (agent.role == neoai::Role::Civilian) {
        agent.gaveUp = neoai::GivenUp(agent.gaveUp, actor->IsSurrendered(), actor->IsArrested(), agent.surrenderLatched);
    }
}

}  // namespace

bool Agent::Feels() const { return ai || (role == neoai::Role::Player && Cfg().playerPenalties); }

void Agent::Decide(double now, std::string text) {
    decision = std::move(text);
    decisionAt = now;
}

float Agent::Surprise(double now) const {
    const double age = now - surpriseAt;
    if (age < 4.0) return surprise;
    return age < 7.0 ? surprise * static_cast<float>((7.0 - age) / 3.0) : 0.0f;
}

bool Agent::Shocked() const {
    using SDK::EStunType;
    for (const EStunType type : {EStunType::ST_Flash, EStunType::ST_Gassed, EStunType::ST_Stung,
                                 EStunType::ST_Tased, EStunType::ST_Pepperspray}) {
        if (actor->IsStunnedWith(type)) return true;
    }
    return false;
}

float Agent::Impairment() const { return Shocked() ? 1.0f : daze; }

bool Agent::Stopped() const {
    using SDK::EStunType;
    for (const EStunType type : {EStunType::ST_Beanbag, EStunType::ST_Pepperball, EStunType::ST_Rubberball,
                                 EStunType::ST_ToxicGas}) {
        if (actor->IsStunnedWith(type)) return true;
    }
    return Shocked();
}

bool Agent::Blinded() const {
    return actor->IsStunnedWith(SDK::EStunType::ST_Flash) ||
           (actor->IsCurrentlyFlashed() && !parity::FlashProof(actor));
}

// The gun down, the way it is brought up (fire.cpp, Raise).
void LowerGun(SDK::ACyberneticCharacter* character) {
    character->bAiming = character->bAimingAtTarget = false;
    if (!character->bIsStrafing) return;
    character->bIsStrafing = false;
    if (SDK::URoNMoveStyleComponent* style = character->MoveStyle; game::IsAlive(style)) {
        style->bIsStrafing = false;
        style->OnRep_IsStrafing();
    }
}

void UpdateAim(Agent& agent, double now, bool change) {
    if (!agent.ai) return;
    auto* character = static_cast<SDK::ACyberneticCharacter*>(agent.actor);
    // Out of a stun and not on their feet yet. In it, the body is the game's.
    if (change && agent.Active() && agent.Dazed() && !agent.Shocked() && game::IsAlive(character->GetEquippedWeapon())) {
        LowerGun(character);
        agent.aimSet = agent.aimAtSet = false;
        agent.aimSince = -1;
        return;
    }
    // bAiming is the character's aim state, as on a player; bAimingAtTarget is what the AI's
    // animation reads. Only what NeoAI raised is lowered again.
    if (change && agent.Active() && now < agent.aimUntil) {
        if (!character->bAiming) character->bAiming = agent.aimSet = true;
        if (!character->bAimingAtTarget) {
            character->bAimingAtTarget = true;
            agent.aimAtSet = true;
        }
    } else {
        if (agent.aimSet) character->bAiming = false;
        if (agent.aimAtSet) character->bAimingAtTarget = false;
        agent.aimSet = agent.aimAtSet = false;
    }
    if (!character->bAiming && now >= agent.aimUntil) agent.aimSince = -1;
    else if (agent.aimSince < 0) agent.aimSince = now;
}

bool SameSide(const Agent& self, const Agent& other) {
    using neoai::Role;
    const auto police = [](const Agent& a) { return a.role == Role::Swat || a.role == Role::Player; };
    return (police(self) && police(other)) || (self.role == Role::Suspect && other.role == Role::Suspect);
}

bool Crouched(const Agent& agent) { return agent.lean.crouch > 0.5f || game::Crouched(agent.actor); }

bool GunUp(const Agent& agent) {
    auto* weapon = agent.actor->GetEquippedWeapon();
    return game::IsAlive(weapon) && !weapon->bReloading && (agent.actor->bAiming || agent.actor->bIsStrafing);
}

bool IsThreat(const Agent& self, const Agent& other) {
    using neoai::Role;
    const bool police = other.role == Role::Swat || other.role == Role::Player;
    // One who plays dead has them fooled, as they do the game's own officers.
    if (self.role == Role::Swat || self.role == Role::Player) return other.role == Role::Suspect && !other.feigning;
    return police;
}

Gun ReadGun(const Agent& agent, double now) {
    Gun gun;
    SDK::ABaseMagazineWeapon* weapon = agent.actor->GetEquippedWeapon();
    if (!game::IsAlive(weapon)) return gun;
    gun.weapon = weapon;

    // The class supplies only what the weapon itself does not say: how long the sights take
    // to settle, how much running adds, and a climb for the few with no recoil pattern.
    neoai::WeaponProfile fallback = WeaponDefaults(weapons::KindOf(weapon));
    if (weapon->WeaponType == SDK::EWeaponType::WT_PistolsNonLethal ||
        weapon->WeaponType == SDK::EWeaponType::WT_PrimaryNonLethal) {
        fallback.lethal = false;
    }
    const weapons::Info& info = weapons::Read(weapon, now);
    gun.name = info.name;
    gun.profile = neoai::BuildWeaponProfile(weapons::Filled(info), fallback);

    const neoai::ammo::Count ammo = weapons::Ammo(weapon);
    gun.rounds = ammo.loaded;
    gun.total = ammo.total;
    gun.spares = ammo.spares;
    return gun;
}

neoai::ShooterState ShooterOf(const Agent& agent, const Gun& gun, double now) {
    constexpr double kQuietSeconds = 2.0;  // after this a string of fire is over
    const SDK::AReadyOrNotCharacter* c = agent.actor;
    neoai::ShooterState state;
    state.stance = Crouched(agent) ? neoai::Stance::Crouched : neoai::Stance::Standing;
    // As far as they lean: the player's own free lean counts by how far it goes too. The quick
    // lean leaves those two alone, and is all of one.
    const lean::Amount amount = agent.lean.held ? lean::Now(agent) : lean::Amount{c->FreeLeanX, c->FreeLeanZ};
    if (amount != lean::Amount{}) state.leanShare = lean::Share(amount);
    if (agent.lean.held) state.lean = lean::Current(agent);
    else if (c->bLeaningDown && c->bLeaningLeft) state.lean = neoai::Lean::DownLeft;
    else if (c->bLeaningDown && c->bLeaningRight) state.lean = neoai::Lean::DownRight;
    else if (c->bLeaningLeft) state.lean = neoai::Lean::Left;
    else if (c->bLeaningRight) state.lean = neoai::Lean::Right;
    else if (c->bLeaningUp) state.lean = neoai::Lean::Up;
    else if (c->bLeaningDown) state.lean = neoai::Lean::Down;
    // The stock SWAT quick lean moves none of those flags.
    else if (c->QuickLeanAmount < -0.3f) state.lean = neoai::Lean::Left;
    else if (c->QuickLeanAmount > 0.3f) state.lean = neoai::Lean::Right;
    state.speed = std::hypot(agent.velocity.x, agent.velocity.y);
    state.stress = agent.stress;
    state.health = agent.health;
    state.aimingDownSights = c->bAiming || now < agent.aimUntil;
    if (agent.ai && state.aimingDownSights) {
        // They come up over the weapon's own settling time, which goes by its heft and its
        // ADS speed, as a player's do over its animation.
        const double up = agent.aimSince < 0 ? 0.0 : now - agent.aimSince;
        state.sightsUp = std::clamp(static_cast<float>(up / std::max(gun.profile.settleSeconds, 0.05f)), 0.0f, 1.0f);
    }
    state.recentShots = now - agent.lastShot > kQuietSeconds ? 0 : agent.recentShots;
    state.secondsSinceShot = agent.fired > 0 ? static_cast<float>(std::max(now - agent.lastShot, 0.0)) : -1.0f;
    state.turnRate = agent.turnRate;
    state.acquireDegrees = agent.acquireDegrees;
    state.roundsInMagazine = gun.rounds;
    state.spareMagazines = gun.spares;
    state.skill = agent.skill;
    state.weapon = gun.profile;
    state.suppression = agent.suppression;
    state.impairment = agent.Impairment();
    // The player's hands and eyes are their own.
    if (agent.ai) {
        state.stress = neoai::AimStress(agent.traits, agent.stress);
        neoai::ApplyAim(state, agent.aim, agent.aim.target, agent.traits);
    }
    return state;
}

void Roster::Clear() {
    byActor_.clear();
    list_.clear();
}

Agent* Roster::Find(const SDK::UObject* actor) const {
    const auto entry = byActor_.find(actor);
    if (entry == byActor_.end() || !game::IsAlive(actor, entry->second->index)) return nullptr;
    return entry->second.get();
}

Agent* Roster::ById(neoai::ActorId id) const {
    for (Agent* agent : list_) {
        if (agent->id == id) return agent;
    }
    return nullptr;
}

void Roster::Refresh(SDK::UWorld* world, double now) {
    SDK::AReadyOrNotGameState* state = game::GameState(world);
    std::unordered_set<const SDK::UObject*> present;
    if (state) {
        const int count = std::min(state->AllReadyOrNotCharacters.Num(), 256);
        for (int i = 0; i < count; ++i) {
            SDK::AReadyOrNotCharacter* actor = state->AllReadyOrNotCharacters[i];
            if (!game::IsAlive(actor) || game::Location(actor).z < kBelowTheMap) continue;
            present.insert(actor);

            auto& slot = byActor_[actor];
            if (slot && slot->index != actor->Index) slot.reset();  // a new character at an old address
            if (!slot) {
                slot = std::make_unique<Agent>();
                slot->actor = actor;
                slot->index = actor->Index;
                slot->id = (static_cast<neoai::ActorId>(actor->Index) << 48) ^
                           reinterpret_cast<std::uintptr_t>(actor);
                slot->ai = game::IsA(actor, SDK::ACyberneticCharacter::StaticClass());
                if (actor->IsOnSWATTeam()) slot->role = slot->ai ? neoai::Role::Swat : neoai::Role::Player;
                else if (actor->IsSuspect()) slot->role = neoai::Role::Suspect;
                else slot->role = neoai::Role::Civilian;
                if (slot->ai) {
                    auto* cybernetic = static_cast<SDK::ACyberneticCharacter*>(actor);
                    if (game::IsAlive(cybernetic->Archetype)) slot->archetype = game::Name(cybernetic->Archetype);
                    slot->stress = std::clamp(cybernetic->Stress, 0.0f, 1.0f);
                    slot->writtenStress = slot->stress;
                }
                // Spread the sense updates over the interval instead of doing them all at once.
                slot->nextSense = now + 0.2 * (i % 16) / 16.0;
            }
            identity::Update(world, *slot, now);
            ReadState(*slot);
        }
    }
    list_.clear();
    for (auto entry = byActor_.begin(); entry != byActor_.end();) {
        if (!present.count(entry->first)) {
            entry = byActor_.erase(entry);
        } else {
            list_.push_back(entry->second.get());
            ++entry;
        }
    }
}

}  // namespace mod
