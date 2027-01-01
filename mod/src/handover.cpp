#include "handover.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <map>
#include <string>

#include <neoai/names.h>
#include <neoai/tuning.h>

#include "agents.h"
#include "config.h"
#include "duel.h"
#include "game.h"
#include "log.h"
#include "natives.h"
#include "perf.h"

namespace mod::handover {

// Seconds into the game's animations, as their poses have it (scripts/research/surrender_poses.py). The
// fake one goes the same way as the other for its first three seconds with a long gun: at `enter` they
// begin to come back up in it, and at `ready` the gun is on whoever is in front of them.
struct Clips {
    const wchar_t* lay;
    const wchar_t* fake;
    float release;   // the gun leaves the hand
    float up;        // hands empty and up: from here they can kneel
    float early;     // before this they are still upright: the gun only has to be raised
    float latest;    // later than this they are too far down to be taken up in the other
    float enter, ready;
};

namespace {

using neoai::Handover;
using neoai::Ruse;
using neoai::Vec3;

#define COMPLY L"/Game/ReadyOrNot/Animations/Imported/DLC2/ComplyNonComply/"
#define ASSET(folder, name) folder name L"." name
#define UNARMED L"/Game/ReadyOrNot/Animations/TP/comply/unarmed/montages/"

constexpr Clips kLong{ASSET(COMPLY L"Rifle/", L"AM_Compliance_Rifle_Drop"), ASSET(COMPLY L"Rifle/", L"AM_Compliance_RIfle_Drop_Fake"),
                      6.349f, 8.2f, 1.6f, 3.2f, 3.05f, 3.604f};
constexpr Clips kPistol{ASSET(COMPLY L"Pistol/", L"AM_Compliance_Pistol_Drop"), ASSET(COMPLY L"Pistol/", L"AM_Compliance_Pistol_Drop_Fake"),
                        2.550f, 4.4f, 0.9f, 1.9f, 2.45f, 3.023f};

// Down on their knees with nothing in hand: the game's, from where the hands are up as at the end of the
// laying down.
struct KneelClip {
    const wchar_t* path;
    float from;
};
constexpr KneelClip kKneel[] = {{ASSET(UNARMED, L"tp_comply_unarmed_start_1_Montage"), 0.5f},
                            {ASSET(UNARMED, L"tp_comply_unarmed_start_2_Montage"), 0.4f},
                            {ASSET(UNARMED, L"tp_comply_unarmed_start_4_Montage"), 0.7f}};

constexpr float kRaise = 0.25f;         // s to blend out of it with the gun coming up
constexpr double kRaised = 0.55;        // ...and until it can be fired, as with the game's own animation
// Before this nobody can see that it is off: a hand has moved 10 cm by then, as the poses have it.
constexpr double kMotion = 0.15;        // s, the gun coming back up
constexpr double kReachSeen = 0.25;     // ...a hand going down from their head
constexpr double kReachReady = 1.13;    // the first shot in the game's animation of it
constexpr float kNoLater = 0.12f;       // s after its time a gun that is still in hand is let go of
constexpr double kLookEvery = 0.2;
constexpr float kHurt = 0.05f;
constexpr float kSeesDegrees = 95.0f;   // off the way their head is turned
constexpr double kSameYell = 1.0;

SDK::ACyberneticCharacter* BodyOf(const Agent& agent) { return static_cast<SDK::ACyberneticCharacter*>(agent.actor); }

SDK::UAnimInstance* AnimOf(const Agent& agent) {
    auto* mesh = static_cast<SDK::ACharacter*>(agent.actor)->Mesh;
    SDK::UAnimInstance* anim = game::IsAlive(mesh) ? mesh->GetAnimInstance() : nullptr;
    return game::IsAlive(anim) ? anim : nullptr;
}

// In memory already on any level with suspects: their own archetypes name the first four.
SDK::UAnimMontage* Load(const wchar_t* path) {
    struct Loaded {
        SDK::UAnimMontage* montage = nullptr;
        int index = -1;
    };
    static std::map<const wchar_t*, Loaded> known;
    Loaded& it = known[path];
    if (it.montage && game::IsAlive(it.montage, it.index)) return it.montage;
    const auto soft = SDK::UKismetSystemLibrary::MakeSoftObjectPath(SDK::FString(path));
    SDK::UObject* asset = SDK::UKismetSystemLibrary::LoadAsset_Blocking(
        SDK::UKismetSystemLibrary::Conv_SoftObjPathToSoftObjRef(soft));
    it = {};
    if (!game::IsA(asset, SDK::UAnimMontage::StaticClass())) return nullptr;
    it = {static_cast<SDK::UAnimMontage*>(asset), asset->Index};
    return it.montage;
}

const Clips* ClipsFor(const Agent& agent) {
    if (!game::IsAlive(agent.actor->GetEquippedWeapon())) return nullptr;
    switch (agent.actor->GetCurrentWeaponAnimType()) {
        case SDK::EAnimWeaponType::CWT_Rifle: return &kLong;
        case SDK::EAnimWeaponType::CWT_Pistol: return &kPistol;
        default: return nullptr;
    }
}

bool HasRounds(const SDK::ABaseItem* item) {
    if (!game::IsAlive(item) || !game::IsA(item, SDK::ABaseMagazineWeapon::StaticClass())) return false;
    const auto* weapon = static_cast<const SDK::ABaseMagazineWeapon*>(item);
    for (int i = 0; i < std::min(weapon->Magazines.Num(), 32); ++i) {
        if (weapon->Magazines[i].Ammo > 0) return true;
    }
    return false;
}

// What the game's animation puts in their hand: the first it finds of the kind. Asked for by the same
// category, so that it never has to make one up.
const SDK::ABaseItem* SidearmOf(const Agent& agent) {
    const SDK::UInventoryComponent* inventory = agent.actor->InventoryComp;
    if (!game::IsAlive(inventory)) return nullptr;
    const SDK::ABaseItem* item = inventory->GetInventoryItemOfType(SDK::EItemCategory::IC_Secondary);
    return item != agent.actor->GetEquippedItem() && HasRounds(item) ? item : nullptr;
}

// ---- The gun, and when it is let go of ----------------------------------------------------------

using DropFn = std::uint64_t(__fastcall*)(void* notify, void* mesh, void* animation, void* event);
constexpr std::uintptr_t kDropRva = 0x4AF7A60;
constexpr const char* kDropBytes =
    "40 53 48 83 EC 20 48 8B 9A ?? ?? ?? ?? 48 85 DB 74 ?? E8 ?? ?? ?? ?? 48 8B 53 10 4C 8D 40 30 48 63 40 38";
constexpr std::size_t kMeshOwner = 0x98;  // as that function reads it
DropFn g_drop = nullptr;

// Who is laying a gun down, and the one animation that may take it out of their hand: the give-up it was
// put in place of has a point like that too. Null: none may.
std::map<const SDK::UObject*, const SDK::UObject*> g_keeps;

std::uint64_t __fastcall DropDetour(void* notify, void* mesh, void* animation, void* event) {
    if (notify && mesh && !g_keeps.empty()) {
        const auto* owner = *reinterpret_cast<const SDK::UObject* const*>(static_cast<const std::uint8_t*>(mesh) + kMeshOwner);
        const auto found = g_keeps.find(owner);
        // The point belongs to the animation it is set in.
        if (found != g_keeps.end() && found->second != static_cast<const SDK::UObject*>(notify)->Outer) return 0;
    }
    return g_drop(notify, mesh, animation, event);
}

// The gun they are giving up, that is: a sidearm the game has them take up after it is theirs to keep.
bool GunInHand(const Agent& agent) {
    const auto* weapon = agent.actor->GetEquippedWeapon();
    return game::IsAlive(weapon) && weapon == agent.handover.gun;
}

// Out of their hand here and now, as the animations do it.
void LetGo(Agent& agent) {
    g_keeps.erase(agent.actor);
    if (!GunInHand(agent)) return;
    auto* mesh = static_cast<SDK::ACharacter*>(agent.actor)->Mesh;
    if (g_drop && game::IsAlive(mesh)) g_drop(nullptr, mesh, nullptr, nullptr);
    else if (game::IsAlive(agent.actor->InventoryComp)) agent.actor->InventoryComp->ThrowEquippedItem();
}

// ---- Steps ----------------------------------------------------------------------------------------

void Leave(Agent& agent) {
    State& s = agent.handover;
    g_keeps.erase(agent.actor);
    s.stage = Stage::None;
    s.plan.ruse = Ruse::None;
    s.playing = nullptr;
    s.playingIndex = -1;
}

bool Play(Agent& agent, SDK::UAnimMontage* montage, float from, float speed) {
    State& s = agent.handover;
    SDK::UAnimInstance* anim = AnimOf(agent);
    if (!montage || !anim) return false;
    agent.actor->Play3PMontage(montage, from, speed);
    if (!anim->Montage_IsPlaying(montage)) return false;
    s.playing = montage;
    s.playingIndex = montage->Index;
    return true;
}

// Where they are in ours, in seconds of it; negative once it is over or something else took its place.
float Position(const Agent& agent) {
    const State& s = agent.handover;
    const SDK::UAnimInstance* anim = AnimOf(agent);
    if (!anim || !s.playing || !game::IsAlive(s.playing, s.playingIndex) || !anim->Montage_IsPlaying(s.playing)) return -1;
    return anim->Montage_GetPosition(s.playing);
}

const char* SidearmName(const Agent& agent, std::string& name) {
    const SDK::ABaseItem* item = SidearmOf(agent);
    name = item ? game::Name(static_cast<const SDK::UObject*>(item->Class)) : "none";
    return name.c_str();
}

void NoteFake(const Agent& agent, const char* how) {
    Log("FAKE %s, %s: %s", game::Name(agent.actor).c_str(),
        agent.handover.plan.ruse == Ruse::Sidearm ? "with a sidearm in mind" : "with the gun in hand", how);
}

void Note(const Agent& agent) {
    const State& s = agent.handover;
    const Draw& draw = s.draw;
    auto* body = BodyOf(agent);
    const SDK::UObject* animation = s.stage == Stage::Laying ? static_cast<const SDK::UObject*>(s.playing)
                                                             : static_cast<const SDK::UObject*>(body->CurrentSurrenderAnim);
    char how[120];
    if (!s.canPlace) std::snprintf(how, sizeof how, "nothing in hand to lay down");
    else std::snprintf(how, sizeof how, "%s (%.0f%% to lay it down%s)", neoai::HandoverName(s.plan.how),
                       neoai::PlaceChance(draw.margin, draw.shock) * 100, draw.shock > 0 ? ", shaken" : "");
    std::string sidearm;
    Log("HANDOVER %s (%s, %s): %.2f past the point of giving up, %s; %s at x%.2f; %s; sidearm %s",
        game::Name(agent.actor).c_str(), agent.archetype.c_str(), neoai::SkillName(agent.skill), draw.margin, how,
        game::IsAlive(animation) ? game::Name(animation).c_str() : "no animation",
        s.stage == Stage::Laying ? s.plan.speed : 1.0f, neoai::RuseName(s.plan.ruse), SidearmName(agent, sidearm));
}

// Ours over the game's, which has only just begun and is not a frame old. The game is told that they are
// done with it first: broken off before that, it would have them not surrendered after all.
bool Lay(Agent& agent) {
    State& s = agent.handover;
    SDK::UAnimMontage* lay = Load(s.clips->lay);
    if (!lay) return false;
    g_keeps[agent.actor] = s.plan.ruse == Ruse::BreakOff ? nullptr : static_cast<const SDK::UObject*>(lay);
    BodyOf(agent)->bSurrenderComplete = true;
    if (Play(agent, lay, 0, s.plan.speed)) return true;
    BodyOf(agent)->bSurrenderComplete = false;
    g_keeps.erase(agent.actor);
    return false;
}

bool Kneel(Agent& agent) {
    g_keeps.erase(agent.actor);
    const auto& [path, from] = kKneel[agent.Seed() % std::size(kKneel)];
    return Play(agent, Load(path), from, 1.0f);
}

struct Watch {
    int guns = 0;
    float nearest = 1e9f;
    const Agent* who = nullptr;
};

// What they can make of the officers round them from where they kneel: those they can see, and whoever is
// next to them.
Watch LookUp(SDK::UWorld* world, const Roster& roster, const Agent& agent) {
    Watch watch;
    const Vec3 view = game::ViewDirection(agent.actor);
    const Vec3 eyes = game::Eyes(agent.actor);
    float closest = 1e9f;
    for (const Agent* other : roster.All()) {
        if ((other->role != neoai::Role::Swat && other->role != neoai::Role::Player) || !other->Active() ||
            !game::IsAlive(other->actor, other->index)) {
            continue;
        }
        const float distance = game::Distance(agent.location, other->location);
        if (distance < neoai::GetTuning().resolve.reachNearCm) watch.nearest = std::min(watch.nearest, distance);
        if (distance > neoai::GetTuning().resolve.aimedRangeCm ||
            game::BearingDegrees(view, agent.location, other->location) > kSeesDegrees ||
            !game::ClearLine(world, eyes, game::Eyes(other->actor), agent.actor, other->actor)) {
            continue;
        }
        watch.nearest = std::min(watch.nearest, distance);
        if (duel::GunOnThem(*other, agent)) ++watch.guns;
        if (distance < closest) {
            closest = distance;
            watch.who = other;
        }
    }
    return watch;
}

void Remember(Agent& agent, const Watch& watch) {
    if (!watch.who) return;
    agent.handover.on = watch.who->id;
    agent.handover.at = watch.who->location;
}

SDK::FName ExitRow() {
    static const SDK::FName name = game::MakeName(L"tp_surrender_exit_fake");
    return name;
}

// They stop pretending. The game has a way back out of a surrender, for the sidearm and for everybody who
// has to know of it, the score and the officers on their way to cuff them included; one with the gun still
// in hand takes that way too, in another animation. False when the game will not have it.
bool Show(Agent& agent, float position, double now) {
    State& s = agent.handover;
    auto* body = BodyOf(agent);
    if (!body->CanExitSurrender() || !body->SurrenderExit(SDK::ESurrenderExitType::Gun, game::ToGame(s.at))) return false;
    body->bHasEverFakeSurrendered = true;
    s.stage = Stage::Showing;
    s.begunAt = now;
    s.health = agent.health;
    if (s.plan.ruse == Ruse::Sidearm) {
        s.shownAt = now + kReachSeen;
        s.readyAt = now + kReachReady;
        return true;
    }
    s.shownAt = now + kMotion;
    if (position >= s.clips->early && Play(agent, Load(s.clips->fake), s.clips->enter, 1.0f)) {
        s.readyAt = now + s.clips->ready - s.clips->enter;
    } else {
        s.playing = nullptr;
        agent.actor->StopTPMontageFromTable(ExitRow(), kRaise);
        s.readyAt = now + kRaised;
    }
    return true;
}

// Not surrendered, and never was: what the game itself makes of a surrender that is broken off.
void Undo(Agent& agent) {
    State& s = agent.handover;
    auto* body = BodyOf(agent);
    body->bSurrendered = false;
    body->bSurrenderComplete = false;
    if (Position(agent) >= 0) agent.actor->StopTPMontage(const_cast<SDK::UAnimMontage*>(s.playing), kRaise);
}

Outcome End(Agent& agent, const char* how, Outcome outcome) {
    NoteFake(agent, how);
    Leave(agent);
    return outcome;
}

// ---- Each stage -------------------------------------------------------------------------------------

Outcome Laying(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.handover;
    const float position = Position(agent);
    if (s.plan.ruse == Ruse::BreakOff) {
        const bool hurt = agent.health < s.health - kHurt;
        if (hurt || agent.Dazed() || position < 0) {
            Undo(agent);
            return End(agent, hurt ? "hurt, and the pretending is over" : "stunned, and the pretending is over", Outcome::Broken);
        }
        if (position < s.plan.breakSeconds * s.plan.speed) return Outcome::Goes;
        if (!perf::HasTraces(4, Cfg().traceBudget)) return Outcome::Goes;
        const Watch watch = LookUp(world, roster, agent);
        Remember(agent, watch);
        const bool beside = watch.nearest < neoai::GetTuning().resolve.reachNearCm;
        if (!beside && Show(agent, position, now)) {
            char how[160];
            std::snprintf(how, sizeof how, "comes back up %.1f s into laying it down, %d guns on them that they see; no shot for %.2f s",
                          position / s.plan.speed, watch.guns, s.readyAt - now);
            NoteFake(agent, how);
            return Outcome::Goes;
        }
        // Not like this. It leaves their hand after all; a sidearm they may still think of.
        g_keeps[agent.actor] = s.playing;
        NoteFake(agent, beside ? "an officer is right on them: lays it down after all"
                        : BodyOf(agent)->CanExitSurrender() ? "the game would not have it: lays it down after all"
                                                            : "an officer is on the way to cuff them: lays it down after all");
        s.plan.ruse = SidearmOf(agent) ? Ruse::Sidearm : Ruse::None;
        return s.plan.ruse == Ruse::None ? Outcome::Settled : Outcome::Goes;
    }
    if (position < 0) {  // a stun or a hit has taken its place
        LetGo(agent);
        if (s.plan.ruse == Ruse::None) {
            Leave(agent);
            return Outcome::Done;
        }
        s.stage = Stage::Biding;
        s.kneltAt = now;
        return Outcome::Goes;
    }
    if (position > s.clips->release + kNoLater) LetGo(agent);
    if (position < s.clips->up) return Outcome::Goes;
    LetGo(agent);
    s.stage = Stage::Kneeling;
    if (!Kneel(agent)) s.playing = nullptr;  // the game has a pose for it, only no way there
    return Outcome::Goes;
}

Outcome Biding(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.handover;
    const auto& r = neoai::GetTuning().resolve;
    auto* body = BodyOf(agent);
    if (agent.health < s.health - kHurt) return End(agent, "hurt, and leaves it at that", Outcome::Settled);
    if (!SidearmOf(agent)) return End(agent, "has no sidearm any more", Outcome::Settled);
    if (agent.Dazed()) {
        if (!s.dazed && neoai::ThinksBetter(true, agent.Seed())) return End(agent, "stunned, and leaves it at that", Outcome::Settled);
        s.dazed = true;
        return Outcome::Goes;
    }
    s.dazed = false;
    const double yell = body->bHeardYellFromOfficer ? now - body->TimeSinceHeardOfficerYell : -100.0;
    if (yell > s.yell + kSameYell) {
        s.yell = yell;
        if (yell > s.kneltAt && neoai::ThinksBetter(false, agent.Seed())) {
            return End(agent, "yelled at again, and leaves it at that", Outcome::Settled);
        }
    }
    const double knelt = now - s.kneltAt;
    if (knelt < s.plan.waitSeconds) {
        s.lookedAt = now;
        return Outcome::Goes;
    }
    if (knelt > s.plan.waitSeconds + r.reachPatience) return End(agent, "never saw the moment for it, and leaves it at that", Outcome::Settled);
    if (now - s.lookedAt < kLookEvery || !perf::HasTraces(4, Cfg().traceBudget)) return Outcome::Goes;
    const float since = static_cast<float>(std::min(now - s.lookedAt, 1.0));
    s.lookedAt = now;
    const Watch watch = LookUp(world, roster, agent);
    Remember(agent, watch);
    if (!neoai::Reaches({agent.skill, watch.guns, watch.nearest}, since, agent.Seed())) return Outcome::Goes;
    if (!Show(agent, 0, now)) return Outcome::Goes;  // an officer has their hands on them, or is about to
    char how[200];
    std::snprintf(how, sizeof how, "reaches for it after %.1f s on their knees, %d guns on them that they see, nearest officer %.0f cm; "
                  "seen from %.2f s, in hand at 0.70, no shot before %.2f",
                  knelt, watch.guns, std::min(watch.nearest, 99999.0f), kReachSeen, kReachReady);
    NoteFake(agent, how);
    return Outcome::Goes;
}

Outcome Showing(Agent& agent, double now) {
    State& s = agent.handover;
    if (agent.health < s.health - kHurt) return End(agent, "hurt before the gun was up", Outcome::Broken);
    if (agent.Dazed()) return End(agent, "stunned before the gun was up", Outcome::Broken);
    if (now < s.readyAt) return Outcome::Goes;
    if (s.plan.ruse == Ruse::BreakOff && Position(agent) >= 0) {
        agent.actor->StopTPMontage(const_cast<SDK::UAnimMontage*>(s.playing), kRaise);
    }
    char how[120];
    std::snprintf(how, sizeof how, "%s, %.2f s after it could be seen",
                  game::IsAlive(agent.actor->GetEquippedWeapon()) ? "the gun is up" : "nothing in hand yet", now - s.shownAt);
    return End(agent, how, Outcome::GunUp);
}

}  // namespace

Means MeansOf(const Agent& agent) {
    const Clips* clips = ClipsFor(agent);
    return {clips && Load(clips->lay), SidearmOf(agent)};
}

bool Begin(Agent& agent, const Draw& draw, bool fake, neoai::ActorId on, const Vec3& at, double now) {
    State& s = agent.handover;
    Leave(agent);
    const Means means = MeansOf(agent);
    s.clips = ClipsFor(agent);
    neoai::PlanInput input;
    input.margin = draw.margin;
    input.shock = draw.shock;
    input.canPlace = means.canPlace;
    input.sidearm = means.sidearm != nullptr;
    if (s.clips) input.latest = s.clips->latest;
    s.plan = fake ? neoai::PlanFake(input, agent.Seed()) : neoai::PlanSurrender(input, agent.Seed());
    if (draw.how && (means.canPlace || *draw.how == Handover::Toss)) s.plan.how = *draw.how;
    if (draw.ruse && fake) s.plan.ruse = *draw.ruse;
    if (fake && s.plan.ruse == Ruse::BreakOff) s.plan.how = Handover::Place;
    if (fake && (s.plan.ruse == Ruse::None || (s.plan.ruse == Ruse::Sidearm && !means.sidearm) ||
                 (s.plan.ruse == Ruse::BreakOff && !means.canPlace))) {
        return false;
    }
    s.draw = draw;
    s.canPlace = means.canPlace;
    s.gun = agent.actor->GetEquippedWeapon();
    s.on = on;
    s.at = at;
    s.health = agent.health;
    s.dazed = false;
    s.yell = now;
    s.stage = Stage::Asked;
    Ask(agent, now);
    if (!fake || s.stage != Stage::Asked) return true;
    Leave(agent);
    return false;
}

void Ask(Agent& agent, double now) {
    State& s = agent.handover;
    auto* body = BodyOf(agent);
    if (!body->IsSurrendered() && !body->GetIsSurrenderAnimPlaying()) body->Surrender();
    if (s.stage != Stage::Asked || !body->IsSurrendered()) return;
    s.begunAt = now;
    // One of the suspects may hold up a phone instead: a scene of the game's own, left as it is.
    const SDK::UObject* given = static_cast<const SDK::UObject*>(body->CurrentSurrenderAnim);
    const bool scene = game::IsAlive(given) && neoai::names::Has(game::Name(given), "phone");
    s.stage = s.plan.how == Handover::Place && !scene && GunInHand(agent) && Lay(agent) ? Stage::Laying : Stage::Tossing;
    if (s.stage == Stage::Tossing) s.plan.how = Handover::Toss;
    // What cannot be laid down after all is gone, and does not come back up: they mean it now.
    if (s.stage == Stage::Tossing && s.plan.ruse == Ruse::BreakOff) s.plan.ruse = Ruse::None;
    Note(agent);
}

Outcome Update(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.handover;
    if (s.stage == Stage::None || s.stage == Stage::Asked) return Outcome::Done;
    if (s.stage == Stage::Showing) return Showing(agent, now);
    auto* body = BodyOf(agent);
    const bool fake = s.plan.ruse != Ruse::None;
    if (body->IsArrested() || body->IsBeingArrested()) {
        LetGo(agent);
        if (fake) return End(agent, "an officer has their hands on them first", Outcome::Settled);
        Leave(agent);
        return Outcome::Done;
    }
    if (!body->IsSurrendered()) {  // the game has thought better of it
        if (!fake) {
            const bool tossed = s.stage == Stage::Tossing;  // as it has always been with those
            Leave(agent);
            return tossed ? Outcome::Done : Outcome::Lapsed;
        }
        return End(agent, "knocked out of it", GunInHand(agent) ? Outcome::Broken : Outcome::Settled);
    }
    switch (s.stage) {
        case Stage::Laying: return Laying(world, roster, agent, now);
        case Stage::Tossing:
            // The gun gone, a stun does not have them back on their feet as if nothing had been.
            if (fake && !GunInHand(agent)) BodyOf(agent)->bSurrenderComplete = true;
            if (body->GetIsSurrenderAnimPlaying()) return Outcome::Goes;
            break;
        case Stage::Kneeling:
            if (Position(agent) >= 0) return Outcome::Goes;
            break;
        case Stage::Biding: return Biding(world, roster, agent, now);
        default: return Outcome::Done;
    }
    // On their knees.
    if (!fake) {
        Leave(agent);
        return Outcome::Done;
    }
    s.stage = Stage::Biding;
    s.kneltAt = now;
    return Outcome::Goes;
}

void Forget(Agent& agent, const char* why) {
    if (Faking(agent)) NoteFake(agent, why);
    Leave(agent);
}

bool Busy(const Agent& agent) { return agent.handover.stage != Stage::None && agent.handover.stage != Stage::Asked; }

bool Faking(const Agent& agent) { return Busy(agent) && agent.handover.plan.ruse != Ruse::None; }

bool Holds(const Agent& agent) { return Faking(agent) || (Busy(agent) && agent.handover.stage != Stage::Tossing); }

bool Passes(const Agent& agent, double now) { return Faking(agent) && !Reaching(agent, now); }

bool Reaching(const Agent& agent, double now) {
    return agent.handover.stage == Stage::Showing && now >= agent.handover.shownAt;
}

const char* StageName(const Agent& agent) {
    switch (agent.handover.stage) {
        case Stage::None: return "none";
        case Stage::Asked: return "asked";
        case Stage::Tossing: return "tossing";
        case Stage::Laying: return "laying";
        case Stage::Kneeling: return "kneeling";
        case Stage::Biding: return "biding";
        case Stage::Showing: return "showing";
    }
    return "none";
}

void InstallHooks() {
    // Without it a gun that is being laid down falls as soon as the one the game would have tossed.
    Hook(kDropRva, kDropBytes, reinterpret_cast<void*>(&DropDetour), reinterpret_cast<void**>(&g_drop),
         "letting go of the gun");
}

void Reset() { g_keeps.clear(); }

}  // namespace mod::handover
