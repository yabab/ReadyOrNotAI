#include "doorforce.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

#include <neoai/door.h>

#include "activities.h"
#include "agents.h"
#include "config.h"
#include "director.h"
#include "doorleaf.h"
#include "doorpull.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "mind.h"
#include "natives.h"
#include "sdk.h"
#include "traps.h"

namespace mod::doorforce {
namespace {

using Character = SDK::AReadyOrNotCharacter;

// void ADoor::KickDoor(character, other leaf too, force): every kick ends here, the player's too.
constexpr std::uintptr_t kKickRva = 0x49CDE50;
constexpr const char* kKickBytes = "44 88 44 24 18 55 57 41 56 41 57 48 8D AC 24";
// void ADoor::ApplyDoorDamage(EDoorDamageType, victim): the game's own idea of who a door hits.
constexpr std::uintptr_t kDamageRva = 0x49BBBC0;
constexpr const char* kDamageBytes = "4D 85 C0 0F 84 ?? ?? ?? ?? 48 89 5C 24 08 55 56";

constexpr double kWatchSeconds = 2.5;   // from the opening to being stopped, at most
constexpr double kKickLands = 1.2;      // from the start of the kick's animation (civilian.cpp)
constexpr double kOneBlowSeconds = 1.0; // the same swing hits nobody twice
constexpr double kAfterKick = 0.8;      // before looking what a kick has done
constexpr float kStopped = 0.6f;        // of the angle it was opened to: short of this it was stopped
constexpr float kAtDoor = 200.0f;       // cm: further off than this they have left it
constexpr float kStorey = 150.0f;       // cm
constexpr int kTries = 4;

using KickFn = void(__fastcall*)(void* door, void* who, std::uint8_t both, std::uint8_t force);
using DamageFn = void(__fastcall*)(void* door, std::uint8_t type, void* victim);
KickFn g_kick = nullptr;
DamageFn g_damage = nullptr;

template <class T>
struct Kept {
    T* object = nullptr;
    int index = -1;  // object table slot: tells a recycled pointer from the original

    Kept() = default;
    explicit Kept(T* o) : object(o), index(o->Index) {}
    bool Alive() const { return object && game::IsAlive(object, index); }
};

// A door on its way open.
struct Watch {
    Kept<SDK::ADoor> door;
    Kept<Character> who;
    float to = 0;    // the angle the game sent it to
    double at = -1;  // seen by Frame first then; negative: not yet
    neoai::door::Leaf leaf;  // coming towards whoever opened it
};
std::vector<Watch> g_watched;

enum class Stage { Due, Pulling, Kicking, Kicked, Pushed };

// An AI's answer to a door that was stopped.
struct Reply {
    Kept<SDK::ADoor> door;
    Kept<Character> who;
    neoai::door::Leaf leaf;
    Stage stage = Stage::Due;
    double next = 0;  // the stage is over then
    int tries = 0;
    std::uint64_t seed = 0;
};
std::vector<Reply> g_replies;

struct Kicked {
    Kept<SDK::ADoor> door;
    Kept<Character> who;
    bool both = false;
};
std::vector<Kicked> g_kicked;
struct Caught {
    Kept<SDK::ADoor> door;
    Kept<Character> victim;
};
std::vector<Caught> g_caught;                            // by the game's own reckoning
std::unordered_map<neoai::ActorId, double> g_struckAt;

bool KicksStun() { return g_damage && Cfg().kickStun && director::Changing(); }

std::uint64_t Draw(const Agent& agent, double now) {
    return neoai::MixSeed(agent.id, static_cast<std::uint64_t>(now * 1000));
}

// Whether they are at the door's own level and what the leaf coming their way could hit.
bool Behind(const neoai::door::Leaf& leaf, const Agent& agent, neoai::Vec3& at) {
    if (agent.down || !game::IsAlive(agent.actor, agent.index)) return false;
    at = game::Location(agent.actor);
    return std::fabs(at.z - leaf.hinge.z) < kStorey && neoai::door::Beside(leaf, at, doorleaf::Room(agent.actor));
}

// ---- Stopped ---------------------------------------------------------------------------------

float Wide(SDK::ADoor* door) { return std::fabs(door->MaxOpenClose); }

bool Standing(SDK::ADoor* door) { return std::fabs(doorleaf::Target(door)) >= kStopped * Wide(door); }

const Agent* Holder(const neoai::door::Leaf& leaf, const Character* opener, const Roster& roster) {
    const neoai::door::Leaf away = neoai::door::Reversed(leaf);
    neoai::Vec3 at;
    for (const Agent* agent : roster.All()) {
        if (agent->actor != opener && Behind(away, *agent, at)) return agent;
    }
    return nullptr;
}

bool MayKick(const Agent& agent, SDK::ADoor* door) {
    const Config& cfg = Cfg();
    const bool theirs = agent.role == neoai::Role::Swat ||
                        Listed(agent.role == neoai::Role::Civilian ? cfg.civilianKickers : cfg.kickers, agent.archetype);
    return theirs && door->CanKickDoor(agent.actor);
}

// The watch is over: true.
bool Look(Watch& w, const Roster& roster, double now) {
    if (!w.door.Alive() || !w.who.Alive() || w.door.object->IsDoorBroken()) return true;
    SDK::ADoor* door = w.door.object;
    if (w.at < 0) {
        w.at = now;
        w.leaf = doorleaf::LeafOf(door, game::Location(w.who.object));
        if (!(w.leaf.width > 0)) return true;
    }
    if (now < w.at || now - w.at > kWatchSeconds || doorpull::Busy(door)) return true;
    const float target = doorleaf::Target(door);
    if (target * w.to > 0 && std::fabs(target) >= kStopped * std::fabs(w.to)) return false;
    const Agent* holder = Holder(w.leaf, w.who.object, roster);
    if (!holder) return true;  // somebody shut it
    const Agent* opener = roster.Find(w.who.object);
    Log("Doors: %s cannot push %s open: %s is against it", game::Name(w.who.object).c_str(), game::Name(door).c_str(),
        game::Name(holder->actor).c_str());
    // The player has the pull and the kick at hand.
    if (!opener || !opener->ai || !Cfg().blockedDoors || Busy(door)) return true;
    Reply reply;
    reply.door = w.door;
    reply.who = w.who;
    reply.leaf = w.leaf;
    reply.seed = Draw(*opener, now);
    reply.next = now + neoai::door::AnswerSeconds(opener->skill, reply.seed);
    g_replies.push_back(reply);
    return true;
}

// ---- The answer --------------------------------------------------------------------------------

void KickIt(SDK::ADoor* door, Character* who) {
    struct Call {
        SDK::ADoor* door;
        Character* who;
    } call{door, who};
    // Forced: it is not the lock that holds it.
    AsTheGame(
        [](void* context) {
            auto* c = static_cast<Call*>(context);
            c->door->KickDoor(c->who, true, !c->door->IsLocked());
        },
        &call);
}

void PushIt(SDK::ADoor* door, Character* who) {
    struct Call {
        SDK::ADoor* door;
        Character* who;
    } call{door, who};
    AsTheGame(
        [](void* context) {
            auto* c = static_cast<Call*>(context);
            c->door->OpenDoor(c->who, false, true, false);
        },
        &call);
}

// One frame of an answer. True when it is over.
bool Drive(Reply& r, const Roster& roster, double now) {
    if (!r.door.Alive() || !r.who.Alive() || r.door.object->IsDoorBroken()) return true;
    SDK::ADoor* door = r.door.object;
    const Agent* agent = roster.Find(r.who.object);
    if (!agent || !agent->Active()) return true;
    if (r.stage == Stage::Pulling && doorpull::Busy(door)) return false;
    if (r.stage != Stage::Pulling && now < r.next) return false;
    if (r.stage == Stage::Kicking) {
        if (game::Distance(game::Location(agent->actor), doorleaf::PanelMiddle(door)) <= kAtDoor) KickIt(door, agent->actor);
        r.stage = Stage::Kicked;
        r.next = now + kAfterKick;
        return false;
    }
    if (Standing(door)) return true;
    if (r.stage != Stage::Due) {  // that did not do it: again, the other way
        ++r.tries;
        r.stage = Stage::Due;
        r.next = now + neoai::door::AnswerSeconds(agent->skill, Draw(*agent, now)) / 2;
        return r.tries >= kTries;
    }
    if (game::Distance(game::Location(agent->actor), doorleaf::PanelMiddle(door)) > kAtDoor) return true;

    neoai::door::Blocked blocked;
    blocked.skill = agent->skill;
    blocked.tries = r.tries;
    blocked.seed = r.seed;
    blocked.canPull = doorpull::Possible(door);
    // Not into one of their own.
    const Agent* holder = Holder(r.leaf, agent->actor, roster);
    blocked.canKick = (!holder || !SameSide(*agent, *holder)) && MayKick(*agent, door);
    neoai::door::Answer answer = neoai::door::AnswerTo(blocked);
    if (answer == neoai::door::Answer::Pull && !doorpull::Begin(*agent, door, doorpull::Kind::Open)) {
        answer = blocked.canKick ? neoai::door::Answer::Kick : neoai::door::Answer::Push;
    }
    switch (answer) {
        case neoai::door::Answer::Pull:
            r.stage = Stage::Pulling;
            break;
        case neoai::door::Answer::Kick: {
            SDK::UAnimMontage* kick = activities::KickMontage();
            const float seconds = kick ? agent->actor->PlayAnimMontage(kick, 1.0f, SDK::FName{}) : 0.0f;
            r.stage = Stage::Kicking;
            r.next = now + (seconds > 0 ? kKickLands : 0.0);
            break;
        }
        case neoai::door::Answer::Push:
            PushIt(door, agent->actor);
            r.stage = Stage::Pushed;
            r.next = now + kAfterKick;
            break;
    }
    Log("Doors: %s %s %s, which was held shut (try %d)", game::Name(agent->actor).c_str(),
        answer == neoai::door::Answer::Pull   ? "pulls"
        : answer == neoai::door::Answer::Kick ? "kicks"
                                              : "pushes again at",
        game::Name(door).c_str(), r.tries + 1);
    return false;
}

// ---- Kicked open -------------------------------------------------------------------------------

void Strike(const Agent& agent, const neoai::door::Blow& blow, const neoai::Vec3& way, double now) {
    const auto last = g_struckAt.find(agent.id);
    if (last != g_struckAt.end() && now >= last->second && now - last->second < kOneBlowSeconds) return;
    g_struckAt[agent.id] = now;
    // The game's own stun for a door that hits somebody, only shorter.
    Stun(agent.actor, static_cast<std::uint8_t>(SDK::EStunType::ST_Stung), nullptr, blow.seconds);
    if (auto* movement = agent.actor->CharacterMovement; game::IsAlive(movement)) {
        movement->AddImpulse(game::ToGame({way.x * blow.shove, way.y * blow.shove, 0}), true);
    }
    if (agent.ai && Cfg().stress) mind::Stress(const_cast<Agent&>(agent), neoai::StressEvent::Stunned, 0);
    Log("Doors: %s is struck by a door kicked open: %.1f s, %.0f cm/s", game::Name(agent.actor).c_str(), blow.seconds,
        blow.shove);
}

void Flies(SDK::ADoor* door, const Character* kicker, const Roster& roster, double now) {
    if (!Standing(door)) return;  // it did not give
    const neoai::door::Leaf leaf = neoai::door::Reversed(doorleaf::LeafOf(door, game::Location(kicker)));
    neoai::Vec3 at;
    for (const Agent* agent : roster.All()) {
        if (agent->actor == kicker || agent->compliant || !Behind(leaf, *agent, at)) continue;
        const neoai::door::Blow blow = neoai::door::Struck(leaf, at, doorleaf::Room(agent->actor), Wide(door), Draw(*agent, now));
        if (blow.hit) Strike(*agent, blow, leaf.toward, now);
    }
}

void __fastcall KickDetour(void* door, void* who, std::uint8_t both, std::uint8_t force) {
    if (traps::Refuses(door, who, "kicking")) return;
    g_kick(door, who, both, force);
    // Only noted: the kicks of NeoAI's own AI come from inside its handler.
    if (door && who && g_kicked.size() < 16) {
        Kicked kicked;
        kicked.door = Kept<SDK::ADoor>(static_cast<SDK::ADoor*>(door));
        kicked.who = Kept<Character>(static_cast<Character*>(who));
        kicked.both = both != 0;
        g_kicked.push_back(kicked);
    }
}

void __fastcall DamageDetour(void* door, std::uint8_t type, void* victim) {
    if (static_cast<SDK::EDoorDamageType>(type) != SDK::EDoorDamageType::DDT_Kicking || !KicksStun()) {
        g_damage(door, type, victim);
        return;
    }
    // Walked into it as it flew: struck like the rest, not for as long as the game has it.
    if (door && victim && g_caught.size() < 16) {
        Caught caught;
        caught.door = Kept<SDK::ADoor>(static_cast<SDK::ADoor*>(door));
        caught.victim = Kept<Character>(static_cast<Character*>(victim));
        g_caught.push_back(caught);
    }
}

}  // namespace

void InstallHooks() {
    if (Hook(kKickRva, kKickBytes, reinterpret_cast<void*>(&KickDetour), reinterpret_cast<void**>(&g_kick),
             "a door's kick")) {
        Hook(kDamageRva, kDamageBytes, reinterpret_cast<void*>(&DamageDetour), reinterpret_cast<void**>(&g_damage),
             "who a door hits");
    }
}

void Opened(SDK::ADoor* door, Character* who, float before) {
    const float to = doorleaf::Target(door);
    if (to == before || to == 0 || g_watched.size() >= 32) return;
    std::erase_if(g_watched, [&](const Watch& w) { return w.door.object == door; });
    Watch watch;
    watch.door = Kept<SDK::ADoor>(door);
    watch.who = Kept<Character>(who);
    watch.to = to;
    g_watched.push_back(watch);
}

void Frame(const Roster& roster, double now, bool changing) {
    std::vector<Kicked> kicked;
    kicked.swap(g_kicked);
    std::vector<Caught> caught;
    caught.swap(g_caught);
    if (!changing) {
        g_watched.clear();
        g_replies.clear();
        return;
    }
    if (KicksStun()) {
        for (const Kicked& k : kicked) {
            if (!k.door.Alive() || !k.who.Alive()) continue;
            Flies(k.door.object, k.who.object, roster, now);
            if (SDK::ADoor* other = k.both ? k.door.object->DriveSubDoor : nullptr; game::IsAlive(other)) {
                Flies(other, k.who.object, roster, now);
            }
        }
        for (const Caught& c : caught) {
            if (!c.door.Alive() || !c.victim.Alive()) continue;
            const Agent* victim = roster.Find(c.victim.object);
            if (!victim || victim->down || victim->compliant) continue;
            // The leaf is upon them: the way it flies is the side they are on.
            const neoai::Vec3 at = game::Location(victim->actor);
            const neoai::door::Leaf leaf = doorleaf::LeafOf(c.door.object, at);
            const neoai::door::Blow blow = neoai::door::Struck(leaf, at, doorleaf::Room(victim->actor),
                                                               Wide(c.door.object), Draw(*victim, now));
            if (blow.hit) Strike(*victim, blow, leaf.toward, now);
        }
    }
    // Openings made while looking are for the next frame.
    std::vector<Watch> watched;
    watched.swap(g_watched);
    std::erase_if(watched, [&](Watch& w) { return Look(w, roster, now); });
    g_watched.insert(g_watched.end(), watched.begin(), watched.end());
    if (!Cfg().blockedDoors) g_replies.clear();
    for (std::size_t i = 0; i < g_replies.size();) {
        Reply reply = g_replies[i];  // what it does may add to the list
        if (Drive(reply, roster, now)) {
            g_replies.erase(g_replies.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            g_replies[i++] = reply;
        }
    }
}

void Reset() {
    g_watched.clear();
    g_replies.clear();
    g_kicked.clear();
    g_caught.clear();
    g_struckAt.clear();
}

bool Busy(const SDK::ADoor* door) {
    return std::any_of(g_replies.begin(), g_replies.end(), [door](const Reply& r) { return r.door.object == door; });
}

}  // namespace mod::doorforce
