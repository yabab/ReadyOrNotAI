#include "lights.h"

#include <cstdint>
#include <vector>

#include <neoai/lights.h>

#include "agents.h"
#include "config.h"
#include "game.h"
#include "log.h"
#include "natives.h"

namespace mod::lights {
namespace {

using neoai::lights::Kind;
using Weapon = SDK::ABaseMagazineWeapon;

// ASWATCharacter's tick counts down to the next look at the squad leader's gun, 1 to 5 s ahead.
// This is where it does; the count is a float the SDK does not know of.
constexpr std::uintptr_t kCountDownRva = 0x4B2E498;
constexpr const char* kCountDownBytes =
    "F3 0F 10 86 68 29 00 00 F3 41 0F 5C C6 0F 2F C7 F3 0F 11 86 68 29 00 00";
constexpr std::uintptr_t kCountDown = 0x2968;
// Written every frame, so it never gets there; when NeoAI stops, the game takes over this much later.
constexpr float kHeldSeconds = 10.0f;

struct Fitted {
    std::vector<neoai::lights::Emitter> are;
    std::vector<SDK::UEmitterComponent*> parts;
};

// What is on a gun, from the three places the game looks in, in its order.
Fitted On(const Weapon* weapon) {
    Fitted out;
    for (SDK::UWeaponAttachment* unit :
         {weapon->UnderbarrelAttachment, weapon->OverbarrelAttachment, weapon->IlluminatorAttachment}) {
        if (!game::IsAlive(unit) || !game::IsA(unit, SDK::UEmitterAttachment::StaticClass())) continue;
        for (SDK::UEmitterComponent* part : static_cast<SDK::UEmitterAttachment*>(unit)->SpawnedEmitters) {
            if (!game::IsAlive(part)) continue;
            Kind kind = Kind::Light;
            if (game::IsA(part, SDK::ULaserEmitterComponent::StaticClass())) {
                kind = static_cast<const SDK::ULaserEmitterComponent*>(part)->Spec.bRequireNVG ? Kind::InfraredLaser
                                                                                               : Kind::Laser;
            } else if (!game::IsA(part, SDK::ULightEmitterComponent::StaticClass())) {
                continue;
            }
            out.are.push_back({kind, part->IsOn()});
            out.parts.push_back(part);
        }
    }
    return out;
}

const char* Name(Kind kind) {
    return kind == Kind::Light ? "light" : kind == Kind::Laser ? "visible laser" : "infrared laser";
}

const SDK::AReadyOrNotCharacter* Leader(SDK::UWorld* world) {
    const auto* manager = static_cast<const SDK::USWATManager*>(
        SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(world, SDK::USWATManager::StaticClass()));
    const auto* leader = game::IsAlive(manager) ? manager->SquadLeader : nullptr;
    return game::IsAlive(leader) ? leader : nullptr;
}

void Copy(const SDK::AReadyOrNotCharacter* leader, const SDK::AReadyOrNotCharacter* officer) {
    const Weapon* theirs = leader->GetEquippedWeapon();
    const Weapon* own = officer->GetEquippedWeapon();
    if (!game::IsAlive(theirs) || !game::IsAlive(own)) return;
    const Fitted fitted = On(own);
    if (fitted.are.empty()) return;
    for (const auto& change : neoai::lights::Follow(On(theirs).are, fitted.are)) {
        fitted.parts[change.emitter]->Toggle(change.on);
        Log("lights: %s switches the %s on their gun %s", game::Name(officer).c_str(),
            Name(fitted.are[change.emitter].kind), change.on ? "on" : "off");
    }
}

}  // namespace

void Frame(SDK::UWorld* world, const Roster& roster, double now, bool changing) {
    static const bool known = Code(kCountDownRva, kCountDownBytes, "the officers' look at your light") != nullptr;
    if (!known || !changing || !Cfg().officerLasers) return;
    const SDK::AReadyOrNotCharacter* leader = nullptr;
    for (Agent* agent : roster.All()) {
        if (!agent->ai || agent->role != neoai::Role::Swat || !agent->Active() ||
            !game::IsA(agent->actor, SDK::ASWATCharacter::StaticClass())) {
            continue;
        }
        *reinterpret_cast<float*>(reinterpret_cast<std::uint8_t*>(agent->actor) + kCountDown) = kHeldSeconds;
        if (now < agent->nextLights) continue;
        agent->nextLights = now + 1 + static_cast<double>(agent->Seed() % 5);  // the game's own draw
        if (!leader) leader = Leader(world);
        if (!leader) return;
        if (leader != agent->actor) Copy(leader, agent->actor);
    }
}

}  // namespace mod::lights
