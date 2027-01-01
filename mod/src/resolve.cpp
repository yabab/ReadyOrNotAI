#include "resolve.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <neoai/names.h>
#include <neoai/tuning.h>

#include "agents.h"
#include "ambush.h"
#include "civilian.h"
#include "config.h"
#include "director.h"
#include "duel.h"
#include "game.h"
#include "halfup.h"
#include "handover.h"
#include "hiding.h"
#include "hook.h"
#include "log.h"
#include "mind.h"
#include "natives.h"
#include "parts.h"
#include "perf.h"
#include "tactics.h"

namespace mod::resolve {
namespace {

using neoai::Defiance;
using neoai::Difficulty;
using neoai::From;
using neoai::Vec3;

constexpr double kStillKnown = 5.0;     // an officer sensed this lately is one to deal with
constexpr double kSameShout = 1.0;      // yells closer together than this are one
constexpr double kYellLasts = 3.0;      // s a yell still stands for once somebody has them
constexpr double kNobodyYet = 0.7;      // s for whoever yelled to get a gun on them
constexpr double kLookEvery = 0.1;
constexpr double kOffFor = 0.5;         // a gun off them for less than this never left
constexpr double kOneHit = 0.5;
constexpr double kHitAgain = 3.0;       // s before another hit has them think again: about as often as a yell
constexpr double kInsistEvery = 0.5, kInsistFor = 10.0;
constexpr float kHurt = 0.05f;          // health lost that ends a stand
constexpr float kDazed = 0.3f;          // as does this much flash, gas or taser
constexpr double kOpenFire = 2.5;       // s that one who has fooled somebody goes on trying to
constexpr double kStockFake = 4.0;      // s the game's own fake takes
constexpr double kReachAgain = 0.6;     // s between asking for the gun they are reaching for
constexpr double kReachForce = 1.2;     // ...and after this long it is put in their hands
constexpr double kDrawAtMost = 1.0;     // s of the draw before they can use it...
constexpr double kDrawBlind = 0.5;      // ...and for a body that has no such animation
constexpr double kGrabFor = 8.0;        // s they are left to get to a hostage, at least
constexpr float kHoldHostage = 30.0f;   // s they hold one before they let go, as the game has it
constexpr double kLurkWithin = 20.0;    // s to get out of sight in, or they will not lie in wait
constexpr double kLostFor = 1.0;        // s without an officer in view, and they are out of sight
constexpr double kCaughtLook = 0.7;     // s, once up, for whoever found them out to have a gun on them
constexpr double kCaughtFor = 10.0;     // s they are spared for being found out, should nothing come of it

// bool UBaseCombatActivity::..(bool silent, bool force): has them play dead, unless something else about
// them or the time since the last who did speaks against it. The game's own ways to it are as good as shut
// (docs/stock-ai/hooks.md). It then sees to all of it: the fall, lying there, getting up, being found out.
constexpr std::uintptr_t kPlayDeadRva = 0x4D23DF0;
constexpr const char* kPlayDeadBytes = "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F9 41 0F B6 D8";

// void UPlayDeadActivity::..(bool surrender): the end of it. True from an aim, a yell, a hit and a stun, and
// they have then given up; false when nobody looks any more, and they are only stood up.
constexpr std::uintptr_t kGetUpRva = 0x4D5ECE0;
constexpr const char* kGetUpBytes = "48 89 5C 24 08 57 48 83 EC 70 48 8B 81 ?? ?? ?? ?? 48 8B F9 88 90";

struct Counts {
    int draws = 0, gaveUp = 0, stalled = 0, backed = 0, turned = 0, faked = 0;
    int unseen = 0, hid = 0, left = 0, stayed = 0, covered = 0, refused = 0, settled = 0;
    int grabbed = 0, drew = 0, lurked = 0, feigned = 0, caught = 0;
} g_counts;

enum class Kind { Other, Surrender, Hesitate, Argue };

Kind KindOf(const SDK::FAIActionData& action) {
    using A = SDK::EAIAction;
    if (action.ActionType == A::Surrender || action.ActionType == A::SelfArrest) return Kind::Surrender;
    if (action.ActionType != A::Custom) return Kind::Other;
    const SDK::UClass* type = static_cast<const SDK::UClass*>(action.CustomActionClass);
    if (!type) return Kind::Other;
    static std::map<const SDK::UClass*, Kind> known;  // classes: reading a name each time is slow
    auto found = known.find(type);
    if (found == known.end()) {
        const std::string name = game::Name(type);
        // "NonCompliant" is an argument, the opposite of giving up.
        const Kind kind = neoai::names::Has(name, "NonCompliant") ? Kind::Argue
                          : neoai::names::Has(name, "Surrender") || neoai::names::Has(name, "Compl") ? Kind::Surrender
                          : neoai::names::Has(name, "Hesitate")                                      ? Kind::Hesitate
                                                                                                      : Kind::Other;
        found = known.emplace(type, kind).first;
    }
    return found->second;
}

SDK::ACyberneticCharacter* BodyOf(const Agent& agent) {
    return static_cast<SDK::ACyberneticCharacter*>(agent.actor);
}

SDK::ACyberneticController* BrainOf(const Agent& agent) {
    SDK::AController* controller = agent.actor->Controller;
    if (!game::IsAlive(controller) || !game::IsA(controller, SDK::ACyberneticController::StaticClass())) return nullptr;
    return static_cast<SDK::ACyberneticController*>(controller);
}

bool Police(const Agent& other) {
    return other.role == neoai::Role::Swat || other.role == neoai::Role::Player;
}

// ---- Who has them -------------------------------------------------------------------

bool Knows(const Agent& self, const Agent& other, double now) {
    const auto sight = self.sights.find(other.id);
    if (sight != self.sights.end() && now - sight->second.last < 1.0) return true;
    const auto contact = self.memory.Recall(other.id, now);
    const double sensed = contact ? std::max(contact->lastSeen, contact->lastHeard) : -1.0;
    return sensed >= 0 && now - sensed <= kStillKnown;
}

// Both of it: the gun, and nothing in the way. With several of them the one furthest round
// behind counts, whether or not they know of that one, as long as they know of any. `said`: a
// line on each, for the log.
Held WhoHas(SDK::UWorld* world, const Roster& roster, const Agent& self, double now, std::string* said = nullptr) {
    Held held;
    float nearest = 0;
    const Vec3 view = game::ViewDirection(self.actor);
    for (const Agent* other : roster.All()) {
        if (!Police(*other) || !other->Active() || !game::IsAlive(other->actor, other->index)) continue;
        const float distance = game::Distance(self.location, other->location);
        if (distance > neoai::GetTuning().resolve.aimedRangeCm || !duel::GunOnThem(*other, self)) continue;
        const Vec3 eyes = game::Eyes(other->actor);
        if (!game::ClearLine(world, eyes, game::Eyes(self.actor), other->actor, self.actor) &&
            !game::ClearLine(world, eyes, {self.location.x, self.location.y, self.location.z + 20}, other->actor,
                             self.actor)) {
            continue;
        }
        const float off = game::BearingDegrees(view, self.location, other->location);
        const From from = neoai::FromOf(off);
        ++held.officers;
        held.known = held.known || Knows(self, *other, now);
        if (!held.who || neoai::Worse(from, held.from) != held.from || (from == held.from && distance < nearest)) {
            held.who = other->id;
            nearest = distance;
        }
        held.from = neoai::Worse(from, held.from);
        if (said) {
            char line[120];
            snprintf(line, sizeof line, "%s%s %s at %.0f cm (%.0f deg)", said->empty() ? "" : ", ",
                     game::Name(other->actor).c_str(), neoai::FromName(from), distance, off);
            *said += line;
        }
    }
    return held;
}

struct Facing {
    const Agent* nearest = nullptr;  // the officer to deal with
    Vec3 at;                         // where they take them to be
    bool sensed = false;             // ...one they have seen or heard, not one a yell stands for
};

// The police they know of: what they have seen or heard lately, nothing more.
Facing Around(const Roster& roster, const Agent& self, double now) {
    Facing facing;
    float closest = 1e9f;
    for (const Agent* other : roster.All()) {
        if (!Police(*other) || !other->Active() || !Knows(self, *other, now)) continue;
        const float distance = game::Distance(self.location, other->location);
        if (distance >= closest) continue;
        closest = distance;
        const auto sight = self.sights.find(other->id);
        const bool visible = sight != self.sights.end() && now - sight->second.last < 1.0;
        const auto contact = self.memory.Recall(other->id, now);
        facing.nearest = other;
        facing.at = visible || !contact ? other->location : contact->believedLocation;
        facing.sensed = true;
    }
    // Yelled at by someone they cannot place: it is the player's side.
    if (!facing.nearest) {
        for (const Agent* other : roster.All()) {
            if (other->role != neoai::Role::Player) continue;
            facing.nearest = other;
            facing.at = other->location;
        }
    }
    return facing;
}

// ---- What they have to go by ------------------------------------------------------------

// The last hit or stun of whatever kind, a flash, gas and a stinger too: when it began, and how lately they
// were still in it.
// A charge on a door that went off close by is one too.
double BlownAt(const Agent& agent) { return agent.blast >= 0.5f ? agent.blastAt : -100; }
double HitAt(const Agent& agent) { return std::max({agent.stunnedAt, agent.stoppedAt, BlownAt(agent)}); }
double Shaken(const Agent& agent) { return std::max({agent.stunnedAt, agent.stoppedLast, BlownAt(agent)}); }

// Whether an officer has the game's Negotiator trait: the game gives it a chance of its own to
// talk a suspect down with a yell, which here is a push in the one draw.
bool Negotiator(SDK::UWorld* world) {
    // The name goes in a register, as itself.
    static_assert(sizeof(SDK::FName) == 8 && std::is_trivially_copyable_v<SDK::FName>);
    using ChanceFn = float(__fastcall*)(SDK::FName trait, SDK::UWorld* world);
    static const auto chance = reinterpret_cast<ChanceFn>(
        Code(0x4B9CE80, "48 89 5C 24 08 57 48 83 EC 20 48 8B D9 48 85 D2 74 ?? 48 8D BA ?? ?? ?? ??",
             "the officers' traits"));
    if (!chance) return false;
    static const SDK::FName name = game::MakeName(L"Negotiator");
    return chance(name, world) > 0;
}

struct Arms {
    bool gun = false;      // another gun with rounds than the one in hand
    bool blade = false;
};

Arms Tucked(const Agent& agent) {
    Arms arms;
    const SDK::UInventoryComponent* inventory = agent.actor->InventoryComp;
    if (!game::IsAlive(inventory)) return arms;
    const SDK::ABaseItem* inHand = agent.actor->GetEquippedItem();
    for (int i = 0; i < std::min(inventory->InventoryItems.Num(), 32); ++i) {
        const SDK::ABaseItem* item = inventory->InventoryItems[i];
        if (!game::IsAlive(item)) continue;
        if (game::IsA(item, SDK::AMeleeWeapon::StaticClass())) arms.blade = true;
        if (item == inHand || !game::IsA(item, SDK::ABaseMagazineWeapon::StaticClass())) continue;
        const auto* weapon = static_cast<const SDK::ABaseMagazineWeapon*>(item);
        for (int k = 0; k < std::min(weapon->Magazines.Num(), 32); ++k) arms.gun = arms.gun || weapon->Magazines[k].Ammo > 0;
    }
    return arms;
}

bool Armed(const Agent& agent, double now) {
    const Gun gun = ReadGun(agent, now);
    return gun.weapon && gun.total > 0;
}

bool Loaded(const SDK::ABaseItem* item) {
    if (!game::IsAlive(item) || !game::IsA(item, SDK::ABaseMagazineWeapon::StaticClass())) return false;
    const auto* weapon = static_cast<const SDK::ABaseMagazineWeapon*>(item);
    for (int k = 0; k < std::min(weapon->Magazines.Num(), 32); ++k) {
        if (weapon->Magazines[k].Ammo > 0) return true;
    }
    return false;
}

// Passes for unarmed: nothing in hand, and a gun nobody has seen. What the levels' disguised
// suspects are, until they draw.
bool Disguised(const Agent& agent) {
    return !game::IsAlive(agent.actor->GetEquippedWeapon()) && Tucked(agent).gun;
}

// What they would hold to a hostage, as the game picks it: the sidearm, else a blade.
SDK::ABaseItem* ToHold(const Agent& agent) {
    const SDK::UInventoryComponent* inventory = agent.actor->InventoryComp;
    if (!game::IsAlive(inventory)) return nullptr;
    SDK::ABaseItem* sidearm = inventory->GetInventoryItemOfType(SDK::EItemCategory::IC_Secondary);
    if (Loaded(sidearm)) return sidearm;
    for (int i = 0; i < std::min(inventory->InventoryItems.Num(), 32); ++i) {
        SDK::ABaseItem* item = inventory->InventoryItems[i];
        if (game::IsAlive(item) && game::IsA(item, SDK::AMeleeWeapon::StaticClass())) return item;
    }
    return nullptr;
}

// Whom they could take hostage, by the game's own rules: the nearest civilian in view, on their
// knees or not, whom nobody has hold of and no officer is near.
const Agent* WithinReach(SDK::UWorld* world, const Roster& roster, const Agent& self) {
    const float reach = neoai::GetTuning().resolve.grabCm;
    std::vector<std::pair<float, const Agent*>> close;
    for (const Agent* other : roster.All()) {
        if (!other->ai || other->role != neoai::Role::Civilian || other->down ||
            !game::IsAlive(other->actor, other->index) ||
            !game::IsA(other->actor, SDK::ACyberneticCharacter::StaticClass())) {
            continue;
        }
        const float distance = game::Distance(self.location, other->location);
        if (distance > reach || std::abs(self.location.z - other->location.z) > 150) continue;
        auto* them = static_cast<SDK::ACyberneticCharacter*>(other->actor);
        if (them->IsArrested() || them->IsBeingArrested() || them->IsBeingCarried() || them->IsBeingTakenHostage() ||
            game::IsAlive(them->TakenHostageBy) || them->bIsPairedInteractionPlaying) {
            continue;
        }
        const bool guarded = std::any_of(roster.All().begin(), roster.All().end(), [&](const Agent* one) {
            return Police(*one) && one->Active() && game::Distance(one->location, other->location) < reach / 2;
        });
        if (!guarded) close.emplace_back(distance, other);
    }
    std::sort(close.begin(), close.end());
    for (std::size_t i = 0; i < std::min<std::size_t>(close.size(), 3); ++i) {
        const Agent* other = close[i].second;
        if (game::ClearLine(world, game::Eyes(self.actor), game::Eyes(other->actor), self.actor, other->actor)) return other;
    }
    return nullptr;
}

neoai::DrawInput Facts(SDK::UWorld* world, const Roster& roster, const Agent& self, const Held& held, double now) {
    neoai::DrawInput input;
    input.difficulty = Level(world);
    input.from = held.from;
    input.officers = std::max(held.officers, 1);
    input.friends = self.company;
    input.stress = self.stress;
    input.morale = self.morale;
    input.armed = Armed(self, now);
    input.refused = self.stand.refused;
    input.negotiator = Negotiator(world);
    const float lately = neoai::GetTuning().resolve.lessLethalSeconds;
    input.lessLethal = now - std::max(self.stunnedAt, self.stoppedLast) < lately;
    input.stunned = self.ShockedWithin(now, lately) ? 1.0f : 0.0f;
    input.blast = self.BlastWithin(now, lately);
    const Arms tucked = Tucked(self);
    input.concealed = !input.armed && tucked.gun && !game::IsAlive(self.actor->GetEquippedWeapon());
    input.canGrab = !self.Dazed() && held.officers && ToHold(self) && WithinReach(world, roster, self);
    input.canFake = !self.Dazed() && !self.stand.faked && !BodyOf(self)->bHasEverFakeSurrendered;
    if (input.canFake && input.armed) {
        const handover::Means means = handover::MeansOf(self);
        input.canFake = means.canPlace || means.sidearm;
    } else if (input.canFake) {
        input.canFake = tucked.gun || tucked.blade;
    }
    neoai::SetCharacter(input, self.traits);
    return input;
}

// ---- What they do ------------------------------------------------------------------------

void Unfocus(Agent& agent) {
    State& s = agent.stand;
    if (!s.focused) return;
    s.focused = false;
    auto* controller = BrainOf(agent);
    if (controller && game::Distance(game::ToCore(controller->GetFocalPoint()), s.focus) < 50) controller->K2_ClearFocus();
}

// Eyes and muzzle on somebody, or on the way in; the trigger does the rest.
void TurnOn(Agent& agent, const Vec3& at) {
    State& s = agent.stand;
    auto* controller = BrainOf(agent);
    if (!controller) return;
    controller->K2_SetFocalPoint(game::ToGame(at));
    s.focus = at;
    s.focused = true;
    agent.aimUntil = s.until;
}

void End(Agent& agent, const char* why) {
    State& s = agent.stand;
    if (s.what == Defiance::Yield) return;
    if (Cfg().trace) Log("stand over, %s: %s", game::Name(agent.actor).c_str(), why);
    s.what = Defiance::Yield;
    s.until = -100;
    s.covering = s.reaching = false;
    Unfocus(agent);
}

// The draw, with the gun in hand: the one this body has of its own (few do), else the game's
// default for the kind of gun. Null when there is none.
SDK::UAnimMontage* PlayDraw(const Agent& agent) {
    static const SDK::FName row = game::MakeName(L"tp_draw_pistol");
    if (SDK::UAnimMontage* own = agent.actor->PlayMontageFromTableByName(row); game::IsAlive(own)) return own;
    SDK::UDataSingleton* data = SDK::UBpGameplayHelperLib::GetRoNData();
    if (!game::IsAlive(data)) return nullptr;
    const bool small = agent.actor->GetEquippedItem() ==
                       agent.actor->InventoryComp->GetInventoryItemOfType(SDK::EItemCategory::IC_Secondary);
    SDK::UAnimMontage* draw = small ? data->DefaultPistolDrawMontage : data->DefaultRifleDrawMontage;
    if (!game::IsAlive(draw) || agent.actor->PlayAnimMontage(draw, 1.0f, SDK::FName{}) <= 0) return nullptr;
    return draw;
}

// The gun nobody has seen, out of wherever they had it. Asked for, and after a while put there. Then
// as the game's own do it: the draw is played with the gun in hand already, and for half of it they
// can do nothing else, so that you get to see it. After that they use it.
void Reach(Agent& agent, double now) {
    State& s = agent.stand;
    if (s.drawing) {
        if (now < s.drawnAt) return;
        s.drawing = false;
        agent.urge.target = s.reachFor;
        agent.urge.until = now + kOpenFire;
        return;
    }
    if (!s.reaching) return;
    if (Armed(agent, now)) {
        SDK::UAnimMontage* draw = PlayDraw(agent);
        const double takes = draw ? std::clamp(draw->GetPlayLength() * 0.5, 0.2, kDrawAtMost) : kDrawBlind;
        s.reaching = false;
        s.drawing = true;
        s.drawnAt = now + takes;
        ++g_counts.drew;
        Log("%s has the gun out, %.1f s after going for it, and up in %.2f s (%s)", game::Name(agent.actor).c_str(),
            now - s.reachedAt, takes, draw ? game::Name(draw).c_str() : "no draw to play");
        return;
    }
    SDK::UInventoryComponent* inventory = agent.actor->InventoryComp;
    if (now - s.reachAsked < kReachAgain || !game::IsAlive(inventory) || inventory->IsEquippingItem()) return;
    s.reachAsked = now;
    SDK::ABaseItem* gun = nullptr;
    for (int i = 0; i < std::min(inventory->InventoryItems.Num(), 32) && !gun; ++i) {
        if (Loaded(inventory->InventoryItems[i])) gun = inventory->InventoryItems[i];
    }
    if (!gun) {
        s.reaching = false;
        return;
    }
    if (now - s.reachedAt > kReachForce) inventory->PutItemInHands(gun, false, true, false);
    else inventory->EquipItemOfClass(gun->Class, false);
}

// The game's own hostage scene, with whoever is within reach.
bool Grab(SDK::UWorld* world, const Roster& roster, Agent& agent) {
    State& s = agent.stand;
    const Agent* civilian = WithinReach(world, roster, agent);
    SDK::ABaseItem* tool = ToHold(agent);
    if (!civilian || !tool) return false;
    tactics::Release(agent, "going for a hostage");
    ambush::Release(agent, "going for a hostage");
    hiding::CallOff(agent, "going for a hostage");
    if (agent.actor->GetEquippedItem() != tool) agent.actor->InventoryComp->EquipItemOfClass(tool->Class, false);
    s.grab = activities::TakeHostage(world, agent, *civilian, kHoldHostage);
    if (!s.grab.Any()) return false;
    if (auto* brain = BrainOf(agent); brain && game::IsAlive(brain->CombatActivity)) {
        brain->CombatActivity->DisableWeaponSwitching(true);
    }
    Log("%s goes for %s, %.0f cm off, to take them hostage", game::Name(agent.actor).c_str(),
        game::Name(civilian->actor).c_str(), game::Distance(agent.location, civilian->location));
    return true;
}

// Over, one way or the other.
void LetGo(Agent& agent) {
    State& s = agent.stand;
    if (!s.grab.Any() || activities::Ours(agent, s.grab)) return;
    s.grab = {};
    if (!game::IsAlive(agent.actor, agent.index)) return;
    if (auto* brain = BrainOf(agent); brain && game::IsAlive(brain->CombatActivity)) {
        brain->CombatActivity->DisableWeaponSwitching(false);
    }
    if (s.what == Defiance::Grab) End(agent, "done with the hostage");
}

// Out with it: an argument, as the game plays it.
void Argue(const Agent& agent) {
    static const SDK::FName row = game::MakeName(L"tp_noncompliant");
    agent.actor->PlayMontageFromTableByName(row);
    agent.actor->PlayRawVO(SDK::FString(L"[BARK]NonCompliant"), SDK::FString(L""), true);
}

bool g_refuseAll = false;  // whatever the game does next is no surrender

// True when they are at it. With a gun in hand it is NeoAI's to do (handover.h); a sidearm or a blade
// tucked away by somebody with empty hands is the game's own fake surrender, reaching for it.
bool Sham(const Roster& roster, Agent& agent, const Held& held, const handover::Draw& how, double now) {
    State& s = agent.stand;
    auto* body = BodyOf(agent);
    s.faked = true;
    tactics::Release(agent, "making as if to give up");
    if (auto* controller = BrainOf(agent)) controller->StopMovement();
    if (Armed(agent, now)) {
        const Agent* who = roster.ById(held.who);
        agent.aimUntil = 0;
        return who && handover::Begin(agent, how, true, who->id, who->location, now);
    }
    g_refuseAll = true;  // with nothing it can reach for, the game makes it a real one
    body->FakeSurrender(!Tucked(agent).gun);
    g_refuseAll = false;
    if (!body->bIsFakeSurrender) return false;
    s.until = now + kStockFake;
    Log("HANDOVER %s (%s, %s): %.2f past the point of giving up, nothing in hand to lay down; fake, the game's own: reaches for a %s",
        game::Name(agent.actor).c_str(), agent.archetype.c_str(), neoai::SkillName(agent.skill), how.margin,
        Tucked(agent).gun ? "gun" : "blade");
    return true;
}

// They will not: what they do about it. Returns what came of it.
Defiance Begin(SDK::UWorld* world, const Roster& roster, Agent& agent, const Held& held, neoai::Stand stand,
               const handover::Draw& how, double now) {
    State& s = agent.stand;
    const Agent* who = roster.ById(held.who);
    s.what = stand.what;
    s.begunAt = now;
    s.until = now + stand.seconds;
    s.hold = stand.seconds;
    s.health = agent.health;
    s.covering = s.reaching = s.lurks = false;
    // The game's hesitation would keep one who has somewhere to be standing where they are.
    if (s.what != Defiance::Stall) activities::EndHesitation(agent);
    ++s.refused;
    ++s.stood;
    // On their way to a hostage already, they go on.
    const bool going = activities::TakingHostage(agent);
    if (going) s.what = Defiance::Grab;
    else if (s.what == Defiance::Grab && !Grab(world, roster, agent)) s.what = Defiance::Stall;
    if (s.what == Defiance::Grab) s.until = now + std::max<double>(stand.seconds, kGrabFor);
    if (s.what == Defiance::Fake && !Sham(roster, agent, held, how, now)) {
        s.what = Armed(agent, now) ? Defiance::Fight : Defiance::Stall;
        s.until = now + stand.seconds;
    }
    if (s.what == Defiance::Retreat && !(who && tactics::GiveGround(world, agent, who->location, s.until, now))) {
        s.what = Defiance::Stall;  // nowhere to back away to
    }
    if (s.what == Defiance::Retreat) {
        s.lurks = neoai::LiesInWait(agent.Seed());
        s.lurkUntil = now + kLurkWithin;
        s.lurkFrom = who->location;
    }
    if (s.what == Defiance::Fight && who) TurnOn(agent, who->location);
    if (s.what == Defiance::Fight && !Armed(agent, now)) {
        s.reaching = true;
        s.reachedAt = now;
        s.reachAsked = -100;
        s.reachFor = held.who;
        Reach(agent, now);
    }
    // One who passes for a civilian does what one would: hands half up, or a piece of their mind.
    if (s.what == Defiance::Stall && Disguised(agent) && !(s.handsUp = neoai::HandsHalfUp(agent.Seed()))) Argue(agent);
    g_counts.stalled += s.what == Defiance::Stall;
    g_counts.backed += s.what == Defiance::Retreat;
    g_counts.turned += s.what == Defiance::Fight;
    g_counts.faked += s.what == Defiance::Fake;
    g_counts.grabbed += s.what == Defiance::Grab && !going;
    agent.Decide(now, std::string("STANDS FIRM: ") + neoai::DefianceName(s.what));
    return s.what;
}

void Note(const Agent& agent, const char* why, const neoai::DrawInput& input, float chance, const std::string& who,
          const char* outcome) {
    Log("DRAW %s (%s, %s), %s: %.0f%% -> %s on %s; %s; stress %.2f, morale %.2f, friends %d, refused %d%s%s%s",
        game::Name(agent.actor).c_str(), agent.archetype.c_str(), neoai::FactionName(agent.traits.faction), why,
        chance * 100, outcome, neoai::DifficultyName(input.difficulty), who.c_str(), input.stress, input.morale,
        input.friends, input.refused, input.armed ? "" : input.concealed ? ", a gun up their shirt" : ", unarmed",
        input.negotiator ? ", negotiator" : "",
        input.stunned > 0 ? ", stunned" : input.blast > 0 ? ", by a blown door" : input.lessLethal ? ", less-lethal" : "");
}

bool GiveUp(const Roster& roster, Agent& agent, const Held& held, const handover::Draw& how, const char* why, double now) {
    State& s = agent.stand;
    s.gaveUpAt = s.askedAt = now;
    s.complied = s.lurks = false;
    activities::DropHostage(agent);
    halfup::Off(agent);
    if (!mind::GiveUp(agent, now, why)) return false;
    const Agent* who = roster.ById(held.who);
    handover::Begin(agent, how, false, held.who, who ? who->location : agent.location, now);
    return true;
}

// The one decision, with an officer on them. False when there was none to make: nobody has them after all.
bool Draw(SDK::UWorld* world, const Roster& roster, Agent& agent, bool told, const char* why, double now) {
    State& s = agent.stand;
    std::string who;
    const Held held = WhoHas(world, roster, agent, now, &who);
    if (!held.officers) {  // gone since the last look
        if (Cfg().log && now - s.missedAt > 1) {
            s.missedAt = now;
            Log("DRAW %s, %s: nobody had them after all", game::Name(agent.actor).c_str(), why);
        }
        return false;
    }
    neoai::DrawInput input = Facts(world, roster, agent, held, now);
    input.told = told;
    const float chance = neoai::GiveUpChance(input);
    agent.surrenderOdds = chance;
    s.asked = true;
    ++g_counts.draws;
    const neoai::Stand stand = neoai::Confront(input, agent.Seed());
    const handover::Draw how{stand.margin, std::max(input.stunned, input.blast)};
    if (stand.what != Defiance::Yield) {
        Note(agent, why, input, chance, who, neoai::DefianceName(Begin(world, roster, agent, held, stand, how, now)));
        return true;
    }
    Note(agent, why, input, chance, who, "gives up");
    ++g_counts.gaveUp;
    GiveUp(roster, agent, held, how, why, now);
    return true;
}

// Yelled at by somebody who does not have them.
void Overlooked(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.stand;
    const Facing facing = Around(roster, agent, now);
    if (!facing.nearest || agent.tactic.task == tactics::Task::Throw) return;
    neoai::DrawInput input = Facts(world, roster, agent, {}, now);
    neoai::Unseen what = neoai::Overlooked(input, agent.Seed());
    ++g_counts.unseen;
    const char* done = neoai::UnseenName(what);
    if (what == neoai::Unseen::Hide) {
        if (hiding::Send(world, roster, agent, facing.at, now)) ++g_counts.hid;
        else {
            what = neoai::Unseen::Retreat;
            done = "nowhere to hide, retreat";
        }
    }
    const float hold = neoai::GetTuning().resolve.holdSeconds[static_cast<std::size_t>(input.difficulty)];
    s.settledUntil = now + hold;
    switch (what) {
        case neoai::Unseen::Hide: break;
        case neoai::Unseen::Retreat:
            s.seeking = true;
            s.tries = 0;
            s.best = -1;
            s.from = facing.at;
            break;
        case neoai::Unseen::Cover: {
            Vec3 way = facing.at;
            tactics::WayIn(world, agent, facing.at, way);
            s.what = Defiance::Fight;
            s.begunAt = now;
            s.until = now + hold;
            s.health = agent.health;
            s.covering = true;
            TurnOn(agent, way);
            ++g_counts.covered;
            break;
        }
        case neoai::Unseen::Stay: ++g_counts.stayed; break;
    }
    agent.Decide(now, std::string("YELLED AT, UNSEEN: ") + done);
    Log("UNSEEN %s (%s, %s), yelled at with nobody on them: %s; %.0f%% scared enough, stress %.2f, morale %.2f",
        game::Name(agent.actor).c_str(), agent.archetype.c_str(), neoai::FactionName(agent.traits.faction), done,
        neoai::GiveUpChance(input) * 100, input.stress, input.morale);
}

// A spot out of sight a frame, as civilians look for theirs, and off to the best of them.
void Seek(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.stand;
    neoai::RefugeLimits limits;
    limits.minWalk = 300;
    limits.mustHide = true;
    ++s.tries;
    Vec3 spot;
    const float score = civilian::TryRefuge(world, roster, agent, s.from, limits, spot);
    if (score > s.best) {
        s.best = score;
        s.spot = spot;
    }
    if (!neoai::RefugeSearchDone(s.tries, static_cast<int>(neoai::GetTuning().civilians.refugeTries), s.best >= 0)) return;
    s.seeking = false;
    const double until = now + neoai::GetTuning().resolve.holdSeconds[static_cast<std::size_t>(Level())];
    const bool away = (s.best >= 0 && tactics::Withdraw(world, agent, s.spot, s.from, until, now)) ||
                      tactics::GiveGround(world, agent, s.from, until, now);
    if (away) {
        ++g_counts.left;
        s.lurks = neoai::LiesInWait(agent.Seed());
        s.lurkUntil = now + kLurkWithin;
        s.lurkFrom = s.from;
    }
    Log("%s %s", game::Name(agent.actor).c_str(), away ? "gets out of sight" : "has nowhere to go, stays");
}

// ---- For the log ------------------------------------------------------------------------------

const char* StunName(const Agent& agent) {
    static constexpr const char* kNames[] = {"none", "taser", "gas", "flash", "sting", "beanbag", "pepperball",
                                             "rubber ball", "pepper spray", "toxic gas"};
    for (int type = 1; type < static_cast<int>(std::size(kNames)); ++type) {
        if (agent.actor->IsStunnedWith(static_cast<SDK::EStunType>(type))) return kNames[type];
    }
    return kNames[0];
}

// How a stun goes by, twice a second until they are over it: who is there, and what keeps them from
// having the one who is stunned.
void NoteStun(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    constexpr double kNoteEvery = 0.5;
    State& s = agent.stand;
    const bool stunned = agent.Stopped();
    if (!s.stunLogged) {
        if (!stunned || !agent.Active()) return;
        s.stunLogged = true;
        s.stunFrom = s.stunLogAt = now;
        Log("STUN %s: %s", game::Name(agent.actor).c_str(), StunName(agent));
        return;
    }
    const float so = static_cast<float>(now - s.stunFrom);
    const char* over = agent.down ? "is down" : agent.compliant ? "has given up" : !agent.Active() ? "plays dead"
                       : !stunned && agent.daze <= 0 ? "is over it" : nullptr;
    if (over) {
        s.stunLogged = false;
        Log("STUN %s %s after %.1f s, stunned for %.1f of them", game::Name(agent.actor).c_str(), over, so,
            std::max(agent.stoppedLast - s.stunFrom, 0.0));
        return;
    }
    if (now - s.stunLogAt < kNoteEvery) return;
    s.stunLogAt = now;
    std::string about;
    for (const bool ai : {false, true}) {  // you, and the nearest officer
        const Agent* closest = nullptr;
        for (const Agent* other : roster.All()) {
            if (!Police(*other) || other->ai != ai || !other->Active() || !game::IsAlive(other->actor, other->index)) continue;
            if (!closest || game::Distance(agent.location, other->location) < game::Distance(agent.location, closest->location)) {
                closest = other;
            }
        }
        if (!closest) continue;
        const Vec3 eyes = game::Eyes(closest->actor);
        const Vec3 along = closest->ai ? game::WeaponDirection(closest->actor) : game::ViewDirection(closest->actor);
        const Vec3& at = agent.location;
        const bool clear = game::ClearLine(world, eyes, game::Eyes(agent.actor), closest->actor, agent.actor) ||
                           game::ClearLine(world, eyes, {at.x, at.y, at.z + 20}, closest->actor, agent.actor);
        char line[160];
        std::snprintf(line, sizeof line, "; %s %.0f cm, gun %.0f deg off%s%s%s%s", ai ? game::Name(closest->actor).c_str() : "you",
                      game::Distance(agent.location, closest->location),
                      game::AngleDegrees(along, {at.x - eyes.x, at.y - eyes.y, at.z + 30 - eyes.z}),
                      closest->actor->bLowReadyPointUp || closest->actor->bLowReadyPointDown ? ", low ready" : "",
                      game::IsAlive(closest->actor->GetEquippedWeapon()) ? "" : ", no gun in hand",
                      clear ? "" : ", something in between", duel::GunOnThem(*closest, agent) && clear ? ": HAS THEM" : "");
        about += line;
    }
    Log("STUN %s +%.1f s, %s%s%s", game::Name(agent.actor).c_str(), so, stunned ? StunName(agent) : "finding their feet",
        GunUp(agent) ? ", gun up" : "", about.c_str());
}

// ---- Every frame ----------------------------------------------------------------------------

// The game's give-up can fall on deaf ears: limp, getting up, or in another surrender's animation. A stun
// does not keep them from it (docs/stock-ai/hooks.md, 5a).
void Insist(Agent& agent, double now) {
    State& s = agent.stand;
    if (s.complied) return;
    if (agent.compliant) {
        handover::Ask(agent, now);  // the game got there by itself: how they go about it is still open
        s.complied = true;
        return;
    }
    if (now - s.gaveUpAt > kInsistFor || now - s.askedAt < kInsistEvery) return;
    s.askedAt = now;
    handover::Ask(agent, now);
}

// Giving up, or making as if to, until there is nothing left to see to.
void GoThrough(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.stand;
    s.caughtAt = s.riseAt = s.upAt = -1;
    s.seeking = s.lurks = s.drawing = false;
    s.mullSince = -1;
    halfup::Off(agent);
    const auto settle = [&] {
        End(agent, "has given up after all");
        agent.surrenderLatched = true;
        s.gaveUpAt = s.askedAt = now;
        s.complied = false;
        ++g_counts.settled;
        agent.Decide(now, "SURRENDER, AFTER ALL");
    };
    if (!handover::Faking(agent)) {
        if (agent.surrenderLatched) End(agent, "given up");
        else settle();  // what they would have faked it with was not to be had
    }
    switch (handover::Update(world, roster, agent, now)) {
        case handover::Outcome::Goes:
            if (handover::Faking(agent)) s.until = now + s.hold;
            break;
        case handover::Outcome::Done: break;
        case handover::Outcome::Lapsed:
            s.complied = false;
            s.gaveUpAt = now;
            break;
        case handover::Outcome::Settled: settle(); break;
        case handover::Outcome::Broken: End(agent, "stopped while faking it"); break;
        case handover::Outcome::GunUp:
            s.what = Defiance::Fight;
            s.until = now + s.hold;
            s.health = agent.health;
            agent.Decide(now, "WAS FAKING IT");
            TurnOn(agent, agent.handover.at);
            if (Armed(agent, now)) {
                agent.urge.target = agent.handover.on;
                agent.urge.until = now + kOpenFire;
                break;
            }
            s.reaching = true;
            s.reachedAt = now;
            s.reachAsked = -100;
            s.reachFor = agent.handover.on;
            Reach(agent, now);
            break;
    }
}

void Keep(const Roster& roster, Agent& agent, double now) {
    State& s = agent.stand;
    if (s.what == Defiance::Yield) return;
    if (agent.health < s.health - kHurt) return End(agent, "hurt");
    // One they took up in the middle of it stands.
    if (agent.Impairment() > kDazed && s.begunAt < agent.stoppedAt) return End(agent, "dazed");
    if (now >= s.until) return End(agent, "time");
    if (s.what != Defiance::Fight) return;
    // Followed only while they can tell where the officer is; the way in, until one is there.
    const Facing facing = Around(roster, agent, now);
    const auto sight = facing.nearest ? agent.sights.find(facing.nearest->id) : agent.sights.end();
    const bool visible = sight != agent.sights.end() && now - sight->second.last < 1.0;
    if (facing.sensed && (!s.covering || visible)) TurnOn(agent, facing.at);
}

// Got away, and nobody in view any more: some set themselves up where they are for whoever follows.
void Lurk(const Roster& roster, Agent& agent, double now) {
    State& s = agent.stand;
    if (!s.lurks) return;
    if (now > s.lurkUntil || s.what == Defiance::Fight || s.what == Defiance::Grab) {
        s.lurks = false;
        return;
    }
    if (tactics::Busy(agent) || s.held.officers) return;  // on their way still
    for (const auto& [id, sight] : agent.sights) {
        const Agent* other = roster.ById(id);
        if (other && Police(*other) && now - sight.last < kLostFor) return;
    }
    s.lurks = false;
    if (!ambush::LieInWait(agent, s.lurkFrom, now)) return;
    ++g_counts.lurked;
    End(agent, "out of sight, lying in wait");
}

// Shot, and still on their feet: some go down with it as if it had been the end of them.
void Feign(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.stand;
    const double at = std::exchange(s.struckAt, -100.0);
    if (at < 0 || now - at > kOneHit || s.feigned) return;
    auto* body = BodyOf(agent);
    if (Grabbing(agent) || activities::TakingHostage(agent) || hiding::Owns(agent) ||
        body->bIsBeingArrested || agent.Impairment() > kDazed || now - agent.stunnedAt < kOneHit) {
        return;
    }
    neoai::DrawInput input;
    input.difficulty = Level(world);
    neoai::SetCharacter(input, agent.traits);
    if (neoai::PlayDeadChance(input, s.struckFrom) <= 0) return;  // too near; a later hit may do
    if (!s.feigns) s.feigns = neoai::PlaysDead(input, s.struckFrom, agent.Seed());
    if (!*s.feigns) return;

    using PlayDeadFn = bool(__fastcall*)(SDK::UBaseCombatActivity* combat, bool silent, bool force);
    static const auto playDead = reinterpret_cast<PlayDeadFn>(Code(kPlayDeadRva, kPlayDeadBytes, "playing dead"));
    auto* brain = BrainOf(agent);
    SDK::UBaseCombatActivity* combat = brain ? brain->CombatActivity : nullptr;
    if (!playDead || !game::IsAlive(combat) || !game::IsAlive(combat->PlayDeadActivity)) return;
    tactics::Release(agent, "playing dead");
    brain->StopMovement();
    End(agent, "playing dead");
    const bool did = playDead(combat, false, false);
    if (did) {
        s.feigned = true;
        ++g_counts.feigned;
        agent.Decide(now, "PLAYS DEAD");
    }
    Log("%s (%s), hit from %.0f cm with %.0f%% health left, %s; %.0f%% likely", game::Name(agent.actor).c_str(),
        neoai::FactionName(agent.traits.faction), s.struckFrom, agent.health * 100,
        did ? "plays dead" : "would play dead, but the game has them do something else",
        neoai::PlayDeadChance(input, s.struckFrom) * 100);
}

// Whether one who passes for a civilian has taken it in by now, as one of them would; at once for
// anybody else. `told`: yelled at, else only a gun on them.
bool TakenIn(Agent& agent, bool told, double now) {
    State& s = agent.stand;
    if (!Disguised(agent)) return told || now - s.gunSince >= neoai::GetTuning().resolve.gunSeconds;
    if (!s.paced) {
        s.paced = true;
        s.pace = neoai::DrawGiveUpPace(agent.Seed());
        s.handsUp = neoai::HandsHalfUp(agent.Seed());
    }
    if (!told) return now - s.gunSince >= s.pace.gun;
    if (s.mullSince < 0) s.mullSince = now;
    return now - s.mullSince >= s.pace.told;
}

// Hands half up: only on one who passes for a civilian, while they think and while they stall.
void ShowHands(Agent& agent, double now) {
    State& s = agent.stand;
    const bool stalls = Standing(agent, now) && s.what == Defiance::Stall;
    if (s.handsUp && (s.mullSince >= 0 || stalls) && Disguised(agent)) halfup::On(agent);
    else halfup::Off(agent);
}

// The last yell of an officer they heard, in game time.
double LastYell(const Agent& agent, double now) {
    const auto* body = BodyOf(agent);
    return body->bHeardYellFromOfficer ? now - body->TimeSinceHeardOfficerYell : -100.0;
}

// Getting up from the floor. What is yelled meanwhile is said to them.
void Rise(Agent& agent, double now) {
    State& s = agent.stand;
    if (s.riseAt < 0) s.riseAt = now;
    if (s.caughtAt < 0) return;
    const double yell = LastYell(agent, now);
    s.caughtTold = s.caughtTold || yell > s.caughtAt - kYellLasts;
    s.yell = std::max(s.yell, yell);
}

// Found out, and up again: the decision anybody has to make with a gun on them, and there and then. If the
// gun is gone by now a yell is one from somebody who does not have them; with neither, they are free.
void Judge(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.stand;
    if (s.upAt < 0) s.upAt = now;
    if (!s.held.officers && now - s.upAt < kCaughtLook) return;
    const bool hit = HitAt(agent) > s.caughtAt - kOneHit;
    const bool told = s.caughtTold || hit;
    s.caughtAt = s.upAt = -1;
    s.caughtTold = s.paced = false;
    s.mullSince = -1;
    if (s.held.officers) {
        if (Draw(world, roster, agent, told, "found out, playing dead", now) && hit) {
            s.hit = HitAt(agent);
            s.hitAskedAt = now;
        }
    } else if (told) {
        Overlooked(world, roster, agent, now);
    }
}

void Think(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.stand;
    auto* body = BodyOf(agent);
    Keep(roster, agent, now);
    Reach(agent, now);
    Lurk(roster, agent, now);
    ShowHands(agent, now);

    const double yell = LastYell(agent, now);
    // Playing dead, or with a hostage or an officer's hands on them: not the time.
    if (body->IsPlayingDead() || body->IsTakingHostage() || body->bIsBeingArrested || hiding::Hidden(agent)) {
        s.yell = std::max(s.yell, yell);
        s.gunSince = -1;
        s.seeking = false;
        return;
    }
    if (now - s.heldAt >= kLookEvery || now < s.heldAt) {
        if (!perf::HasTraces(6, Cfg().traceBudget)) return;
        s.heldAt = now;
        s.held = WhoHas(world, roster, agent, now);
        if (s.held.officers) {
            if (s.gunSince < 0) s.gunSince = now;
            s.gunLast = now;
        } else if (now - s.gunLast > kOffFor) {
            s.gunSince = -1;
        }
    }
    if (s.gunSince < 0 && now - s.gunLast > neoai::GetTuning().resolve.overSeconds) {
        s.refused = 0;  // the encounter is over
        s.asked = s.paced = false;
        s.mullSince = -1;
    }
    if (s.caughtAt >= 0) return Judge(world, roster, agent, now);
    // A hit, or a stun of any kind, for as long as they are in it and a moment after: whoever comes in on the
    // flash has them. It ends whatever stand they were making.
    const bool hit = HitAt(agent) > s.hit + kOneHit && now - Shaken(agent) < kYellLasts && now - s.hitAskedAt >= kHitAgain;
    if (hit) End(agent, "stunned");
    // Stunned they can be asked again, about as often as an officer yells.
    if (Standing(agent, now) && !(agent.Dazed() && now - s.begunAt >= kHitAgain)) {
        s.yell = std::max(s.yell, yell);
        return;
    }
    const bool told = yell > s.yell + kSameShout && now - yell < kYellLasts;
    // A yell or a hit tells them of whoever has them, also one behind them they never saw.
    if (s.held.officers && (s.held.known || told || hit)) {
        s.seeking = false;
        hiding::CallOff(agent, "an officer has them");
        // They have to have taken it in before they can think about it.
        if (now - agent.noticedAt < agent.noticeSeconds) return;
        const bool mulling = s.mullSince >= 0;  // the yell may be older by now than one still counts
        const auto thought = [&s] {
            s.paced = false;
            s.mullSince = -1;
        };
        // What they were asked with counts as answered only once they have been: a gun can swing off them
        // between two looks, and a stun in front of four officers was once lost to that.
        if (hit) {
            if (!Draw(world, roster, agent, true, "stunned, or hit with less-lethal", now)) return;
            s.hit = HitAt(agent);
            s.hitAskedAt = now;
            s.yell = std::max(s.yell, yell);
            thought();
        } else if (told || mulling) {
            if (!TakenIn(agent, true, now) || !Draw(world, roster, agent, true, "yelled at", now)) return;
            s.yell = std::max(s.yell, yell);
            thought();
        } else if (!s.asked && TakenIn(agent, false, now)) {
            if (Draw(world, roster, agent, false, "a gun on them", now)) thought();
        }
        return;
    }
    if (told && now - yell >= kNobodyYet && !hiding::Owns(agent)) {
        s.yell = yell;
        if (now >= s.settledUntil && agent.Impairment() <= kDazed) Overlooked(world, roster, agent, now);
    }
    if (s.seeking) Seek(world, roster, agent, now);
}

neoai::Difficulty g_level = Difficulty::Standard;
double g_readAt = -100;
std::string g_readAs;

// ---- The game's side ----------------------------------------------------------------------------

using SurrenderFn = void(__fastcall*)(void* character);
constexpr std::uintptr_t kSurrenderRva = 0x4B2B740;
constexpr const char* kSurrenderBytes = "40 55 41 56 48 8D 6C 24 E8 48 81 EC 18 01 00 00 4C 8B F1";
SurrenderFn g_surrender = nullptr;

struct Asking {
    const SDK::UObject* character;
    bool allowed = true;
};

bool Ask(void* context) {
    auto* asking = static_cast<Asking*>(context);
    asking->allowed = director::MaySurrender(asking->character);
    return true;
}

// Every way the game has of making somebody give up ends here.
void __fastcall SurrenderDetour(void* character) {
    if (g_refuseAll) return;
    Asking asking{static_cast<const SDK::UObject*>(character)};
    Guard(&Ask, &asking);  // NeoAI's own come from inside its handler, and are not asked about
    if (asking.allowed) g_surrender(character);
}

using GetUpFn = void(__fastcall*)(SDK::UPlayDeadActivity* activity, bool surrender);
GetUpFn g_getUp = nullptr;

struct Caught {
    const SDK::UPlayDeadActivity* activity;
    bool ours = false;
};

bool AskCaught(void* context) {
    auto* caught = static_cast<Caught*>(context);
    caught->ours = director::FoundOut(caught->activity->OwningCharacter);
    return true;
}

void __fastcall GetUpDetour(SDK::UPlayDeadActivity* activity, bool surrender) {
    Caught caught{activity};
    if (surrender && activity) Guard(&AskCaught, &caught);
    g_getUp(activity, surrender && !caught.ours);
}

}  // namespace

neoai::Difficulty Level(SDK::UWorld* world) {
    const double now = world ? game::Time(world) : 0;
    const std::string& forced = Cfg().defianceLevel;
    if (now >= g_readAt && now - g_readAt < 1.0 && g_readAs == forced) return g_level;
    g_readAt = now;
    g_readAs = forced;
    bool known = true;
    std::string tag = forced;
    Difficulty level = g_level;
    if (forced == "auto" || forced.empty()) tag = game::DifficultyTag();
    level = neoai::DifficultyFromTag(tag, &known);
    static std::string said;
    if (tag != said) {
        said = tag;
        Log("difficulty '%s': suspects stand up to you as on %s%s", tag.c_str(), neoai::DifficultyName(level),
            known ? "" : " (not one of the game's three)");
    }
    return g_level = level;
}

neoai::Difficulty Level() {
    return g_level;
}

const char* LevelName() {
    return neoai::DifficultyName(g_level);
}

bool Standing(const Agent& agent, double now) {
    return agent.stand.what != Defiance::Yield && now < agent.stand.until;
}

bool Floored(const Agent& agent, double now) {
    return agent.feigning || agent.rising || (agent.stand.caughtAt >= 0 && now - agent.stand.caughtAt < kCaughtFor);
}

bool GivingUp(const Agent& agent, double now) {
    const State& s = agent.stand;
    return s.stoodUpAt >= 0 && s.gaveUpAt >= s.stoodUpAt && agent.surrenderLatched && !agent.compliant && !s.complied &&
           now - s.gaveUpAt <= kInsistFor;
}

bool Shamming(const Agent& agent) {
    return handover::Faking(agent);
}

bool Grabbing(const Agent& agent) {
    return agent.stand.grab.Any() && activities::Ours(agent, agent.stand.grab);
}

bool HandsOff(const Agent& agent) {
    return agent.surrenderLatched || agent.rising || Shamming(agent) || agent.stand.drawing || hiding::Hidden(agent);
}

bool Concerns(const SDK::FAIActionData& action) {
    return KindOf(action) != Kind::Other;
}

bool Hesitation(const SDK::FAIActionData& action) {
    return KindOf(action) == Kind::Hesitate;
}

bool MaySurrender(const Agent& agent) {
    if (!Cfg().defiance || !parts::On(parts::Part::Defiance)) return true;
    if (!agent.ai || agent.role != neoai::Role::Suspect || !agent.Active() || agent.surrenderLatched) return true;
    // Bargaining with a hostage in hand is the game's own scene.
    return BodyOf(agent)->IsTakingHostage();
}

bool GameSurrenders(const Agent& agent) {
    if (MaySurrender(agent)) return true;
    ++g_counts.refused;
    return false;
}

bool FoundOut(Agent& agent, double now) {
    if (!Cfg().defiance || !parts::On(parts::Part::Defiance)) return false;
    // The hit that found them out may have been the end of them.
    if (!agent.ai || agent.role != neoai::Role::Suspect || agent.surrenderLatched || agent.actor->IsDeadOrUnconscious() ||
        agent.actor->IsIncapacitated()) {
        return false;
    }
    State& s = agent.stand;
    s.caughtAt = now;
    s.riseAt = s.upAt = -1;
    s.caughtTold = false;  // seen to while they get up
    ++g_counts.caught;
    return true;
}

bool ActionWanted(const Agent& agent, const SDK::FAIActionData& action, double now) {
    const Kind kind = KindOf(action);
    if (Grabbing(agent) && kind != Kind::Surrender) return false;
    if (handover::Holds(agent)) return false;  // nor the game's own way out of it
    if (MaySurrender(agent)) return true;
    const bool standing = Standing(agent, now);
    switch (kind) {
        case Kind::Surrender: return false;
        case Kind::Hesitate:
            return !standing || agent.stand.what == Defiance::Stall;
        // A piece of their mind, from one who has nothing better to do about it.
        case Kind::Argue: return !standing || agent.stand.what == Defiance::Stall;
        default: return true;
    }
}

void Struck(Agent& agent, const Agent& by, float distance, double now) {
    if (!agent.ai || agent.role != neoai::Role::Suspect || !Police(by)) return;
    agent.stand.struckAt = now;  // looked into once it is known what the hit has done to them
    agent.stand.struckFrom = distance;
}

void Update(SDK::UWorld* world, Roster& roster, double now, bool change) {
    g_refuseAll = false;  // should the game have faulted meanwhile
    Level(world);  // read, and said in the log, as the level starts
    const bool on = change && Cfg().defiance;
    for (Agent* agent : roster.All()) {
        if (Cfg().log && agent->ai && !Police(*agent) && game::IsAlive(agent->actor, agent->index)) {
            parts::Run(parts::Part::Defiance, "noting a stun", [&] { NoteStun(world, roster, *agent, now); });
        }
        if (!agent->ai || agent->role != neoai::Role::Suspect) continue;
        State& s = agent->stand;
        const auto drop = [&](const char* why) {
            End(*agent, why);
            s.seeking = s.lurks = s.drawing = false;
            s.mullSince = -1;
            halfup::Off(*agent);
        };
        const bool ran = parts::Run(parts::Part::Defiance, "making up their mind", [&] {
            LetGo(*agent);
            if (agent->feigning != s.lying) {
                s.lying = agent->feigning;
                if (!s.lying) s.stoodUpAt = now;
                Log("%s %s", game::Name(agent->actor).c_str(),
                    s.lying            ? "lies there, playing dead"
                    : agent->down      ? "was playing dead, and is down now"
                    : agent->compliant ? "was playing dead, and has given up"
                    : s.caughtAt >= 0  ? "was playing dead, has been found out and gets up"
                                       : "gets up again: was playing dead");
            }
            if (!on || agent->down) handover::Forget(*agent, on ? "down" : "switched off");
            if (!on) return drop("switched off");
            if (handover::Busy(*agent)) return GoThrough(world, roster, *agent, now);
            if (agent->surrenderLatched && !agent->down) {
                drop("given up");
                if (s.gaveUpAt > 0) Insist(*agent, now);
                return;
            }
            if (agent->down || agent->compliant) s.caughtAt = s.riseAt = s.upAt = -1;
            if (agent->rising) {
                Rise(*agent, now);
                return drop("getting up");
            }
            if (s.riseAt >= 0 && agent->Active()) {
                Log("%s is up, after %.1f s", game::Name(agent->actor).c_str(), now - s.riseAt);
                s.riseAt = -1;
            }
            if (agent->Active()) Feign(world, *agent, now);
            if (!agent->Active() || BodyOf(*agent)->bIsPlayingDead) return drop("out of the fight");
            Think(world, roster, *agent, now);
        });
        if (!ran) handover::Forget(*agent, "that part of the mod is off");
    }
}

void InstallHooks() {
    // Without the first, giving up stays partly the game's; handover.cpp has how it looks.
    Hook(kSurrenderRva, kSurrenderBytes, reinterpret_cast<void*>(&SurrenderDetour),
         reinterpret_cast<void**>(&g_surrender), "giving up");
    // Without this one they give up whenever they are found out.
    Hook(kGetUpRva, kGetUpBytes, reinterpret_cast<void*>(&GetUpDetour), reinterpret_cast<void**>(&g_getUp),
         "getting up from playing dead");
    handover::InstallHooks();
}

bool Force(SDK::UWorld* world, Roster& roster, Agent& agent, Defiance what, double now, std::string& why,
           const handover::Draw& how) {
    if (!agent.ai || agent.role != neoai::Role::Suspect || !agent.Active() || agent.surrenderLatched) {
        return why = "not a suspect who can", false;
    }
    Held held = WhoHas(world, roster, agent, now);
    if (!held.officers) {
        const Facing facing = Around(roster, agent, now);
        if (!facing.nearest) return why = "no officer to do it to", false;
        held.who = facing.nearest->id;
    }
    if (what == Defiance::Yield) return GiveUp(roster, agent, held, how, "staged", now);
    const float hold = neoai::GetTuning().resolve.holdSeconds[static_cast<std::size_t>(Level(world))];
    const Defiance did = Begin(world, roster, agent, held, {what, hold}, how, now);
    if (did != what) return why = std::string("could not, and does this instead: ") + neoai::DefianceName(did), false;
    return true;
}

std::string Status(SDK::UWorld* world, const Roster& roster, const Agent& agent, double now) {
    std::string who;
    const Held held = WhoHas(world, roster, agent, now, &who);
    neoai::DrawInput input = Facts(world, roster, agent, held, now);
    const State& s = agent.stand;
    char text[480];
    snprintf(text, sizeof text,
             "officers=%d from=%s known=%d yelled=%.3f gun=%.3f refused=%d stand=%s sham=%d act=%s laid=%d faked=%d canfake=%d "
             "negotiator=%d hiding=%d hidden=%d armed=%d concealed=%d cangrab=%d grabbing=%d holding=%d reaching=%d "
             "mulling=%d halfup=%d lurks=%d has=",
             held.officers, held.from == From::Behind ? "behind" : held.from == From::Side ? "side" : "front",
             static_cast<int>(held.known), neoai::GiveUpChance(input),
             (input.told = false, neoai::GiveUpChance(input)), s.refused,
             Standing(agent, now) ? neoai::DefianceName(s.what) : "-", static_cast<int>(Shamming(agent)),
             handover::StageName(agent), static_cast<int>(agent.handover.plan.how == neoai::Handover::Place),
             static_cast<int>(s.faked), static_cast<int>(input.canFake), static_cast<int>(input.negotiator),
             static_cast<int>(hiding::Owns(agent)), static_cast<int>(hiding::Hidden(agent)),
             static_cast<int>(input.armed), static_cast<int>(input.concealed), static_cast<int>(input.canGrab),
             static_cast<int>(activities::TakingHostage(agent)), static_cast<int>(BodyOf(agent)->IsTakingHostage()),
             static_cast<int>(s.reaching), static_cast<int>(s.mullSince >= 0), static_cast<int>(halfup::Worn(agent)),
             static_cast<int>(s.lurks));
    std::replace(who.begin(), who.end(), ' ', '_');
    return text + (who.empty() ? std::string("nobody") : who);
}

std::string Report() {
    if (!g_counts.draws && !g_counts.unseen && !g_counts.refused && !g_counts.feigned && !g_counts.caught) return {};
    char text[520];
    snprintf(text, sizeof text,
             "surrender: %d draws: %d gave up, %d stalled, %d backed away, %d turned on them (%d drew for it), %d faked "
             "it (%d gave up after all), %d went for a hostage; %d lay in wait after; %d yelled at "
             "unseen: %d hid, %d got away, %d stayed, %d covered the way in; %d of the game's own refused; "
             "%d played dead, %d found out",
             g_counts.draws, g_counts.gaveUp, g_counts.stalled, g_counts.backed, g_counts.turned, g_counts.drew,
             g_counts.faked, g_counts.settled, g_counts.grabbed, g_counts.lurked, g_counts.unseen, g_counts.hid, g_counts.left, g_counts.stayed, g_counts.covered, g_counts.refused,
             g_counts.feigned, g_counts.caught);
    return text;
}

void Reset() {
    g_readAt = -100;
    handover::Reset();
    g_refuseAll = false;
    g_counts = {};
}

}  // namespace mod::resolve
