#include "events.h"

#include <string>
#include <unordered_map>

#include "config.h"
#include "director.h"
#include "doors.h"
#include "game.h"
#include "log.h"
#include "orders.h"
#include <neoai/names.h>

namespace mod {
namespace {

enum class Kind { Ignore, Tick, Pose, Grenade, Round, Shout, Scream, Fire, Echo, Damaged, Downed, Breach, DoorDamaged,
                  PointDamage, Blocked, Hitscan, Swept, Meleed, ControlsScreen };

struct Seen {
    Kind kind = Kind::Ignore;
    bool follow = false;  // tracing: log every call, not just the first
    unsigned long long calls = 0;
};

bool WorthFollowing(const std::string& name) {
    for (const char* word : {"Fire", "Shoot", "Ammo", "Reload", "Yell", "Shout", "Surrender", "Stun", "Scream",
                             "VoiceLine", "PlayRawVO", "Detonat", "Suppress", "Kill", "Damage"}) {
        if (neoai::names::Has(name, word)) return !neoai::names::Has(name, "Tick");
    }
    return false;
}

int g_followed = 0;

std::unordered_map<const SDK::UFunction*, Seen> g_functions;
const SDK::UWorld* g_world = nullptr;
ULONGLONG g_lastFrame = 0;

Kind Classify(const std::string& name) {
    const auto is = [&](const char* spelt) { return neoai::names::Is(name, spelt); };
    // The game never calls AHUD's draw events, so per-frame actor and widget ticks drive us.
    if (is("ReceiveTick") || is("Tick")) return Kind::Tick;
    // Sent for every animated mesh after its pose is worked out and before it is used.
    if (is("BlueprintPostEvaluateAnimation")) return Kind::Pose;
    if (is("Multicast_DetonationEffects")) return Kind::Grenade;
    // A launcher's round has no such RPC. This it is told each time it goes off (4A7C490).
    if (is("OnDetonate_Blueprint")) return Kind::Round;
    if (is("Server_Yell")) return Kind::Shout;
    if (is("Multicast_PlayInjuredScream")) return Kind::Scream;
    if (is("Server_OnFire")) return Kind::Fire;
    if (is("Multicast_OnFire")) return Kind::Echo;
    if (is("Multicast_TakeDamage")) return Kind::Damaged;
    if (is("Multicast_OnKilled") || is("Multicast_OnIncapacitated")) return Kind::Downed;
    // A door going in: C2 and launchers, kicks, rams.
    if (is("Multicast_ExplodeDoor") || is("Multicast_PlayDoorKickEffects")) return Kind::Breach;
    if (is("Multicast_PlayDoorDamageSound")) return Kind::DoorDamaged;
    // For the shot telemetry only.
    if (is("Server_ApplyPointDamage")) return Kind::PointDamage;
    if (is("Multicast_DamageBlocked")) return Kind::Blocked;
    if (is("Multicast_PerformHitscan")) return Kind::Hitscan;
    // A swing at its notify: the sweep, then this RPC, then the victim's OnMelee.
    if (is("Server_DoMelee")) return Kind::Swept;
    if (is("OnMelee")) return Kind::Meleed;
    return Kind::Ignore;
}

}  // namespace

bool OnProcessEvent(const SDK::UObject* object, SDK::UFunction* function, void* params) {
    // A new level may reuse the addresses of the last one's Blueprint functions.
    const SDK::UWorld* world = SDK::UWorld::GetWorld();
    if (world != g_world) {
        g_world = world;
        g_functions.clear();
    }

    doors::Fill();

    auto [entry, added] = g_functions.try_emplace(function);
    if (added) {
        const std::string name = function->GetName();
        entry->second.kind = Classify(name);
        // "Construct" is every widget's: only the controls screen's is wanted.
        if (neoai::names::Is(name, "Construct") &&
            neoai::names::Is(game::Name(function->Outer), "W_Options_Controls_UE5_C")) {
            entry->second.kind = Kind::ControlsScreen;
        }
        entry->second.follow = WorthFollowing(name);
        if (Cfg().trace) {
            Log("event %s.%s on %s %s", game::Name(function->Outer).c_str(), name.c_str(),
                game::ClassName(object).c_str(), game::Name(object).c_str());
        }
    }
    const Kind kind = entry->second.kind;
    ++entry->second.calls;
    if (Cfg().trace && entry->second.follow && !added && g_followed < 3000) {
        ++g_followed;
        Log("call %s.%s on %s", game::Name(function->Outer).c_str(), game::Name(function).c_str(),
            game::Name(object).c_str());
    }

    switch (kind) {
        case Kind::Ignore:
            break;
        case Kind::ControlsScreen:
            orders::BeforeControlsScreen(const_cast<SDK::UObject*>(object));
            break;
        case Kind::Tick: {
            const ULONGLONG now = GetTickCount64();
            if (now - g_lastFrame >= 16) {
                g_lastFrame = now;
                director::Frame();
            }
            break;
        }
        case Kind::Pose:
            return director::OnEvent(director::Event::Posed, object, params);
        case Kind::Grenade:
            return director::OnEvent(director::Event::GrenadeDetonated, object, params);
        case Kind::Round:
            return director::OnEvent(director::Event::RoundDetonated, object, params);
        case Kind::Shout:
            return director::OnEvent(director::Event::Shout, object, params);
        case Kind::Scream:
            return director::OnEvent(director::Event::Scream, object, params);
        case Kind::Fire:
            return director::OnEvent(director::Event::WeaponFired, object, params);
        case Kind::Echo:
            return director::OnEvent(director::Event::WeaponEcho, object, params);
        case Kind::Damaged:
            return director::OnEvent(director::Event::Damaged, object, params);
        case Kind::Downed:
            return director::OnEvent(director::Event::Downed, object, params);
        case Kind::Breach:
            return director::OnEvent(director::Event::Breach, object, params);
        case Kind::DoorDamaged:
            return director::OnEvent(director::Event::DoorDamaged, object, params);
        case Kind::PointDamage:
            return director::OnEvent(director::Event::PointDamage, object, params);
        case Kind::Blocked:
            return director::OnEvent(director::Event::DamageBlocked, object, params);
        case Kind::Hitscan:
            return director::OnEvent(director::Event::Hitscan, object, params);
        case Kind::Swept:
            return director::OnEvent(director::Event::MeleeSweep, object, params);
        case Kind::Meleed:
            return director::OnEvent(director::Event::Meleed, object, params);
    }
    return false;
}

}  // namespace mod
