// The game's blast is one call of UGameplayStatics::ApplyRadialDamageWithFalloff, once for each
// charge, whoever set it off, and before the door flies apart (docs/stock-ai/attacks-and-noises.md,
// "The blast of a charge"). NeoAI looks at who stands where just before that call, notes during it whom
// the damage reaches, and deals the same damage to those it missed straight after it. So nobody can
// take it twice, and a hit that cost less than usual, or nothing, is still a hit.
#include "charge.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include <neoai/charge.h>
#include <neoai/names.h>
#include <neoai/tuning.h>

#include "config.h"
#include "director.h"
#include "doorleaf.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "natives.h"
#include "parts.h"
#include "wounds.h"

namespace mod::charge {
namespace {

namespace rules = neoai::charge;
using neoai::Vec3;
using parts::Part;

// ---- The game's own, build 5.3.2 (v1.6.1); docs/stock-ai/hooks.md, 5g ----------------------------

// UGameplayStatics::ApplyRadialDamageWithFalloff. Grenades and launchers' rounds come through it too.
constexpr std::uintptr_t kRadialRva = 0x2F1C480;
constexpr const char* kRadialBytes =
    "48 8B C4 48 89 58 18 55 56 57 41 54 41 55 41 56 41 57 48 8D A8 ?? ?? ?? ?? 48 81 EC 50 03 00 00";
using RadialFn = bool(__fastcall*)(const SDK::UObject* world, float base, float least, const SDK::FVector* origin,
                                   float inner, float outer, float falloff, SDK::UClass* type, const void* ignore,
                                   SDK::AActor* causer, SDK::AController* by, int channel);
RadialFn g_radial = nullptr;

// The line it asks each part of somebody for (ComponentIsDamageableFrom), for the log: false with what
// was in the way.
constexpr std::uintptr_t kReachesRva = 0x2F203E0;
constexpr const char* kReachesBytes =
    "4C 8B DC 55 53 49 8D AB ?? ?? ?? ?? 48 81 EC 68 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4";
using ReachesFn = bool(__fastcall*)(SDK::UPrimitiveComponent* part, const SDK::FVector* origin,
                                    const SDK::AActor* causer, const void* ignore, int channel, SDK::FHitResult* hit);
ReachesFn g_reaches = nullptr;

// FRadialDamageEvent as the game lays it out, with its virtual functions in the game's order
// (scripts/research/check_charge.py).
constexpr int kRadialDamage = 2;  // FRadialDamageEvent::ClassID; 0 is any damage's
struct RadialDamage {
    virtual ~RadialDamage() = default;
    virtual int TypeId() const { return kRadialDamage; }
    virtual bool IsOfType(int id) const { return id == kRadialDamage || id == 0; }
    virtual void BestHit(const SDK::AActor*, const SDK::AActor*, SDK::FHitResult& hit, SDK::FVector& direction) const {
        hit = hits[0];
        const Vec3 from = game::ToCore(origin), to = game::ToCore(hit.ImpactPoint);
        const float length = game::Distance(from, to);
        direction = length > 0 ? game::ToGame({(to.x - from.x) / length, (to.y - from.y) / length, (to.z - from.z) / length})
                               : SDK::FVector{};
    }

    SDK::UClass* type = nullptr;
    float base = 0, least = 0, inner = 0, outer = 0, falloff = 0;
    SDK::FVector origin{};
    SDK::TArray<SDK::FHitResult> hits;
};
static_assert(offsetof(RadialDamage, type) == 0x8 && offsetof(RadialDamage, base) == 0x10 &&
              offsetof(RadialDamage, falloff) == 0x20 && offsetof(RadialDamage, origin) == 0x28 &&
              offsetof(RadialDamage, hits) == 0x40);

// ---- Who is there -------------------------------------------------------------------------------

constexpr float kLogged = 500.0f;       // cm from the middle of the door: who gets a line in the log
constexpr float kFrameDepth = 45.0f;    // cm from the plane of the door that its frame may reach

const Roster* g_roster = nullptr;

struct Near {
    SDK::AReadyOrNotCharacter* actor = nullptr;
    int index = -1;
    rules::Person person;
    std::string what;       // for the log: who they are and what they are at
    std::string shield;     // ...and what the game's line to them meets
    float health = 0, full = 0;
};
struct Blast {
    SDK::APlacedC2Explosive* charge = nullptr;
    Vec3 start;             // the middle of the door, chest high
    std::vector<Near> people;
};
Blast* g_blast = nullptr;   // the one going off now

Vec3 Level(const SDK::FVector& direction) {
    const Vec3 v = game::ToCore(direction);
    const float length = game::Distance({v.x, v.y, 0}, {});
    return length > 0.1f ? Vec3{v.x / length, v.y / length, 0} : Vec3{};
}

float Health(const SDK::AReadyOrNotCharacter* who) {
    return game::IsAlive(who->CharacterHealth) ? who->CharacterHealth->Resource : 0.0f;
}

const char* State(const SDK::AReadyOrNotCharacter* who) {
    return who->IsDeadOrUnconscious() ? "dead" : who->IsIncapacitated() ? "incapacitated" : "alive";
}

std::string MeshOf(const SDK::UPrimitiveComponent* part) {
    if (!game::IsA(part, SDK::UStaticMeshComponent::StaticClass())) return game::Name(part);
    const auto* mesh = static_cast<const SDK::UStaticMeshComponent*>(part)->StaticMesh;
    return game::IsAlive(mesh) ? game::Name(mesh) : game::Name(part);
}

// What a line met, for the log.
std::string Met(const SDK::FHitResult& hit, const Vec3& from) {
    const SDK::UPrimitiveComponent* part = hit.Component.Get();
    if (!game::IsAlive(part)) return "something unknown";
    const SDK::AActor* owner = part->GetOwner();
    char text[200];
    snprintf(text, sizeof text, "%s/%s, %.0f cm from it", game::IsAlive(owner) ? game::Name(owner).c_str() : "?",
             MeshOf(part).c_str(), game::Distance(from, game::ToCore(hit.ImpactPoint)));
    return text;
}

// The frame of the door, which stands by itself in the level: what a line met when that is it.
SDK::AActor* FrameOf(const SDK::FHitResult& hit, const rules::Face& shut) {
    const SDK::UPrimitiveComponent* part = hit.Component.Get();
    if (!game::IsAlive(part) || !neoai::names::Has(MeshOf(part), "frame")) return nullptr;
    SDK::AActor* owner = part->GetOwner();
    if (!game::IsAlive(owner) || !game::IsA(owner, SDK::AStaticMeshActor::StaticClass())) return nullptr;
    const float past = rules::Beyond(game::ToCore(hit.ImpactPoint), shut, shut);
    return past < kFrameDepth && past > -kFrameDepth ? owner : nullptr;
}

Vec3 Bone(const SDK::AReadyOrNotCharacter* who, const SDK::FName& bone) {
    return game::ToCore(who->Mesh->GetSocketLocation(bone));
}

rules::Body BodyOf(const SDK::AReadyOrNotCharacter* who) {
    static const SDK::FName head = game::MakeName(L"head"), hips = game::MakeName(L"pelvis"),
                            left = game::MakeName(L"foot_LE"), right = game::MakeName(L"foot_RI");
    const Vec3 a = Bone(who, left), b = Bone(who, right);
    return {Bone(who, head), Bone(who, hips), {(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2}};
}

// Their head, chest, hips and arms, and whether anything solid is before each. The door does not count,
// nor does its other leaf or its frame.
std::vector<rules::Part> PartsOf(SDK::UWorld* world, const Vec3& start, SDK::AReadyOrNotCharacter* who, SDK::ADoor* door,
                                 const rules::Face& shut) {
    static const SDK::FName bones[] = {game::MakeName(L"head"), game::MakeName(L"spine_3"), game::MakeName(L"pelvis"),
                                       game::MakeName(L"upperarm_LE"), game::MakeName(L"upperarm_RI")};
    SDK::AActor* other = game::IsAlive(door->DriveSubDoor) ? door->DriveSubDoor : nullptr;
    std::vector<rules::Part> found;
    for (const SDK::FName& bone : bones) {
        const Vec3 at = Bone(who, bone);
        SDK::FHitResult hit{};
        bool solid = game::LineHit(world, start, at, door, who, hit, other);
        if (solid) {
            if (SDK::AActor* frame = FrameOf(hit, shut)) {
                hit = {};
                solid = game::LineHit(world, start, at, door, who, hit, other, frame);
            }
        }
        found.push_back({at, solid});
    }
    return found;
}

std::string Describe(const Agent& agent) {
    static constexpr const char* kRoles[] = {"suspect", "civilian", "officer", "you"};
    std::string what = game::Name(agent.actor) + " (" + kRoles[static_cast<int>(agent.role)];
    if (agent.actor->IsArrested()) what += ", arrested";
    else if (agent.actor->IsSurrendered()) what += ", surrendered";
    if (agent.feigning) what += ", playing dead";
    return what + ")";
}

// Who is about as a charge goes off, before anything has come of it. Nothing when it is no charge on a
// door, or none of NeoAI's business.
std::optional<Blast> Look(SDK::AActor* causer, SDK::AController* by, const SDK::FVector& origin, float base,
                          const void* ignore, int channel) {
    if (!g_roster || !wounds::Hooked() || (!Cfg().chargeHits && !Cfg().log)) return std::nullopt;
    if (!game::IsAlive(causer) || !game::IsA(causer, SDK::APlacedC2Explosive::StaticClass())) return std::nullopt;
    SDK::UWorld* world = game::World();
    auto* charge = static_cast<SDK::APlacedC2Explosive*>(causer);
    if (!world || !game::HasAuthority(world) || charge->bDetonated || (g_blast && g_blast->charge == charge)) {
        return std::nullopt;
    }
    if (!game::IsAlive(charge->TargetItem) || !game::IsA(charge->TargetItem, SDK::ADoor::StaticClass())) {
        return std::nullopt;
    }
    auto* door = static_cast<SDK::ADoor*>(charge->TargetItem);
    if (!game::IsAlive(door->DoorStatic)) return std::nullopt;

    // The charge's right side is the one it was set from: the game's own blast goes by it, too.
    parts::At("the door a charge is on");
    const Vec3 hinge = game::ToCore(door->DoorStatic->K2_GetComponentLocation());
    const Vec3 team = Level(charge->GetActorRightVector());
    if (team.x == 0 && team.y == 0) return std::nullopt;
    const rules::Face leaf{hinge, team}, shut{hinge, doorleaf::WhenShut(door, team)};

    Blast blast;
    blast.charge = charge;
    blast.start = rules::Start(doorleaf::PanelMiddle(door), hinge.z, team);

    parts::At("who is near a charge");
    const float reach = neoai::GetTuning().charge.reachCm;
    std::vector<rules::Body> bodies;
    for (const Agent* agent : g_roster->All()) {
        SDK::AReadyOrNotCharacter* actor = agent->actor;
        if (!game::IsAlive(actor, agent->index) || !game::IsAlive(actor) || !game::IsAlive(actor->Mesh)) continue;
        const rules::Body body = BodyOf(actor);  // of one lying limp the actor itself may be elsewhere
        const float distance = game::Distance(blast.start, body.hips);
        if (distance > (reach > kLogged ? reach : kLogged)) continue;
        Near one;
        one.actor = actor;
        one.index = agent->index;
        one.person.role = agent->role;
        one.person.down = actor->IsDeadOrUnconscious() || actor->IsIncapacitated();
        one.person.immune = !actor->bCanBeDamaged;
        one.person.beyond = rules::Beyond(body.hips, leaf, shut);
        one.person.distance = distance;
        one.health = Health(actor);
        one.full = actor->GetMaxHealth();
        blast.people.push_back(std::move(one));
        bodies.push_back(body);
    }

    parts::At("who is in the open to a charge");
    for (std::size_t i = 0; i < blast.people.size(); ++i) {
        Near& one = blast.people[i];
        std::vector<rules::Body> others = bodies;
        others.erase(others.begin() + static_cast<std::ptrdiff_t>(i));
        if (one.person.beyond > 0 && one.person.distance <= reach && !one.person.down) {
            one.person.clear = rules::Clear(blast.start, PartsOf(world, blast.start, one.actor, door, shut), others);
        }
        if (Cfg().log && g_reaches) {
            SDK::FHitResult hit{};
            one.shield = g_reaches(one.actor->Mesh, &origin, causer, ignore, channel, &hit)
                             ? "nothing"
                             : Met(hit, game::ToCore(origin));
        }
    }

    if (Cfg().log) {
        parts::At("the log of a charge");
        for (Near& one : blast.people) {
            const Agent* agent = g_roster->Find(one.actor);
            one.what = agent ? Describe(*agent) : game::Name(one.actor);
        }
        const SDK::APawn* pawn = game::IsAlive(by) ? by->Pawn : nullptr;
        const Vec3 from = game::ToCore(origin);
        Log("C2: %s is blown, set by %s. The game's blast: %.0f, from %.0f %.0f %.0f, %.0f cm above the foot of the door. "
            "%d within %.0f cm",
            game::Name(door).c_str(), game::IsAlive(pawn) ? game::Name(pawn).c_str() : "nobody known", base, from.x, from.y,
            from.z, from.z - hinge.z, static_cast<int>(blast.people.size()), reach > kLogged ? reach : kLogged);
    }
    return blast;
}

// The damage the blast would have done them, by the way it does it.
void Hurt(const Near& one, const Vec3& start, float base, float least, float inner, float outer, float falloff,
          SDK::UClass* type, SDK::AController* by, SDK::AActor* causer) {
    static const SDK::FName chest = game::MakeName(L"spine_3");
    SDK::USkeletalMeshComponent* mesh = one.actor->Mesh;
    const Vec3 at = Bone(one.actor, chest);
    const float length = game::Distance(start, at);
    const SDK::FVector place = game::ToGame(at), origin = game::ToGame(start);
    const SDK::FVector back = length > 0 ? game::ToGame({(start.x - at.x) / length, (start.y - at.y) / length,
                                                         (start.z - at.z) / length})
                                         : SDK::FVector{};
    SDK::FHitResult hit = SDK::UGameplayStatics::MakeHitResult(true, false, 1.0f, length, place, place, back, back, nullptr,
                                                               one.actor, mesh, chest, chest, 0, 0, 0, origin, place);
    RadialDamage damage;
    damage.type = type;
    damage.base = base;
    damage.least = least;
    damage.inner = inner;
    damage.outer = outer;
    damage.falloff = falloff;
    damage.origin = origin;
    damage.hits = SDK::TArray<SDK::FHitResult>(&hit, 1, 1);
    struct Call {
        SDK::AReadyOrNotCharacter* who;
        float base;
        const RadialDamage* damage;
        SDK::AController* by;
        SDK::AActor* causer;
    } call{one.actor, base, &damage, by, causer};
    AsTheGame(
        [](void* context) {
            const Call& c = *static_cast<const Call*>(context);
            wounds::Deal(c.who, c.base, c.damage, c.by, c.causer);
        },
        &call);
}

// What came of it for one of them, for the log.
std::string Verdict(const Near& one, rules::Outcome outcome, bool ours, bool hurt) {
    const char* const nothing = hurt ? "" : ", and the game let it do nothing";
    if (outcome == rules::Outcome::Reached) return std::string(rules::Why(outcome)) + nothing;
    std::string text = "The game's blast missed them (in its way: " + (one.shield.empty() ? "not known" : one.shield) +
                       "). NeoAI: " + rules::Why(outcome);
    if (outcome == rules::Outcome::Hit || outcome == rules::Outcome::Shielded) {
        text += ", " + std::to_string(one.person.clear) + " of 5 parts in the open";
    }
    if (ours) return text + ", so they take it now" + nothing;
    return text + (outcome == rules::Outcome::Hit ? ", but it is switched off" : ", left alone");
}

bool __fastcall RadialDetour(const SDK::UObject* world, float base, float least, const SDK::FVector* origin, float inner,
                             float outer, float falloff, SDK::UClass* type, const void* ignore, SDK::AActor* causer,
                             SDK::AController* by, int channel) {
    std::optional<Blast> blast;
    if (!Disabled() && causer && origin) {
        parts::Run(Part::Charge, "a charge going off", [&] { blast = Look(causer, by, *origin, base, ignore, channel); });
    }
    if (!blast) return g_radial(world, base, least, origin, inner, outer, falloff, type, ignore, causer, by, channel);

    Blast* const was = g_blast;
    g_blast = &*blast;
    bool any = g_radial(world, base, least, origin, inner, outer, falloff, type, ignore, causer, by, channel);
    g_blast = was;

    parts::Run(Part::Charge, "whom a charge missed", [&] {
        const bool on = Cfg().chargeHits && director::Changing() && !Disabled();
        for (Near& one : blast->people) {
            if (!game::IsAlive(one.actor, one.index) || !game::IsAlive(one.actor)) continue;
            const float after = Health(one.actor);
            // Whatever else went off with it.
            if (!one.person.reached && !one.person.down) {
                one.person.down = one.actor->IsDeadOrUnconscious() || one.actor->IsIncapacitated();
            }
            const rules::Outcome outcome = rules::Judge(one.person, Cfg().chargeHitsCivilians);
            const bool ours = on && outcome == rules::Outcome::Hit && game::IsAlive(causer);
            if (ours) {
                Hurt(one, blast->start, base, least, inner, outer, falloff, type, game::IsAlive(by) ? by : nullptr, causer);
                any = true;
                if (!game::IsAlive(one.actor, one.index) || !game::IsAlive(one.actor)) continue;
            }
            if (!Cfg().log) continue;
            const float now = Health(one.actor);
            Log("C2: %s, %.0f cm from the middle of the door, %.0f cm past it: health %.0f before, %.0f after, of %.0f, %s. %s",
                one.what.c_str(), one.person.distance, one.person.beyond, one.health, now, one.full, State(one.actor),
                Verdict(one, outcome, ours, now < (ours ? after : one.health)).c_str());
        }
    });
    return any;
}

}  // namespace

void InstallHooks() {
    if (Hook(kRadialRva, kRadialBytes, reinterpret_cast<void*>(&RadialDetour), reinterpret_cast<void**>(&g_radial),
             "the damage of a blast")) {
        g_reaches = reinterpret_cast<ReachesFn>(Code(kReachesRva, kReachesBytes, "the line a blast asks for"));
    }
}

void Frame(const Roster& roster) { g_roster = &roster; }

void Reset() { g_roster = nullptr; }

void Dealt(const SDK::AReadyOrNotCharacter* who, const SDK::AActor* causer) {
    if (!g_blast || causer != g_blast->charge) return;
    for (Near& one : g_blast->people) {
        if (one.actor == who) one.person.reached = true;
    }
}

}  // namespace mod::charge
