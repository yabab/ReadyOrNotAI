#include "hunt.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <vector>

#include <neoai/hunt.h>
#include <windows.h>

#include "agents.h"
#include "ambush.h"
#include "config.h"
#include "game.h"
#include "hiding.h"
#include "identity.h"
#include "lean.h"
#include "log.h"
#include "mission.h"
#include "movement.h"
#include "natives.h"
#include "parts.h"
#include "placement.h"
#include "resolve.h"
#include "search.h"
#include "tactics.h"
#include "traps.h"
#include "vip.h"

namespace mod::hunt {
namespace {

namespace rules = neoai::hunt;
using neoai::Vec3;

// The object that answers for the numbers of the difficulty, by level: the game's Config\
// Difficulties, with whatever another mod put there. Its integers are at +0x2B8 of its table.
constexpr std::uintptr_t kDifficultyRva = 0x4E8CBD0;
constexpr const char* kDifficultyBytes =
    "48 83 EC 38 48 8D 44 24 40 48 89 44 24 28 48 8D 15 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 8D 4C 24 20 48 89 44 "
    "24 20 E8 ?? ?? ?? ?? 83 78 28 00";
constexpr std::ptrdiff_t kReadInteger = 0x2B8;
// FString from plain characters. The reader frees it.
constexpr std::uintptr_t kStringRva = 0xB2E5E0;
constexpr const char* kStringBytes =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 33 ED 48 8B DA 48 89 29";
// The entry a spawn point sends out next (identity.cpp).
constexpr std::ptrdiff_t kChosenEntry = 0x2B0;

constexpr float kBodyMiddle = 90.0f;     // a character's place above the floor
constexpr float kArrived = 110.0f;
constexpr float kSameGoal = 100.0f;
constexpr float kStopsApart = 400.0f;    // places to look at, thinned to this
constexpr double kInView = 1.2;          // s since a look that found the VIP: they still have them
constexpr double kGivesUpSending = 90.0;  // s a party waits for a way in
constexpr double kRoundEvery = 1.5;      // s before the ways in are gone round again
constexpr int kWeighedPerFrame = 3;      // ways in, each with a path and a few lines
constexpr double kSpeakSeconds = 12.0;   // TOC is let finish, but no longer than this

struct Origin {
    neoai::ActorId id;            // who came from it
    bool armed;                   // ...and has been seen with a gun of their own
    neoai::Faction faction;
    const SDK::UDataTable* table;
    int tableIndex;
    SDK::FName row;
};

// Those who go about it together. Each of those who come is one of their own, so that they come in
// all over the level and look for the VIP by ways of their own.
struct Party {
    neoai::Faction faction = neoai::Faction::Unlisted;
    std::uint64_t seed = 0;
    int want = 0, sent = 0, tries = 0;  // still to be sent in, and sent
    bool entered = false;
    Vec3 at;                      // where they come in
    std::vector<neoai::ActorId> members;
    std::vector<rules::Stop> stops;
    int stop = -1, legs = 0;
    Vec3 goal, heading;
    double until = -100;          // this leg has had its time
    double informed = -100;       // the newest thing known that has been acted on
    double nextNews = 0;
};

enum class Phase { Idle, Going, Looking };
struct Seeker {
    int party = -1;
    int place = 0;                // among the others
    Phase phase = Phase::Idle;
    int leg = -1;                 // the party's that they are on
    Vec3 goal;
    double slowAt = -100, askedAt = -100, lookUntil = -100;
    float doubt = 1;
    double vipSeen = -100, aloneSince = -1;
    neoai::ActorId prey = 0;
    double preyAt = -100;
    bool stood = false;
};

struct Sent {
    SDK::AReadyOrNotCharacter* actor;
    int index, party;
};

struct Weighed {
    rules::Entry entry;
};

std::uint64_t g_seed = 0;
std::map<neoai::ActorId, bool> g_listed;  // suspects of the level taken note of
std::vector<Origin> g_origins;
std::vector<Party> g_parties;
std::map<neoai::ActorId, Seeker> g_seekers;
std::vector<Sent> g_sent;                 // not yet on the roster
std::map<neoai::ActorId, int> g_answered;  // VIPs, and which time of being taken along was answered
neoai::ActorId g_vip = 0;                 // whom they are after; 0: nobody
double g_since = -100;
bool g_announced = false;
std::vector<rules::Stop> g_stops;
std::vector<Weighed> g_ways;
std::size_t g_nextWay = 0, g_nextParty = 0;  // of the round of them that is under way
double g_nextRound = -100;
int g_tabled = 0, g_came = 0, g_joined = 0, g_logged = 0;

float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }
Vec3 Below(const Vec3& v) { return {v.x, v.y, v.z - kBodyMiddle}; }
Vec3 Above(const Vec3& v) { return {v.x, v.y, v.z + kBodyMiddle}; }
bool Police(const Agent& agent) { return agent.role == neoai::Role::Swat || agent.role == neoai::Role::Player; }

SDK::AAIController* ControllerOf(const Agent& agent) {
    auto* controller = agent.actor->Controller;
    if (!game::IsAlive(controller) || !game::IsA(controller, SDK::AAIController::StaticClass())) return nullptr;
    return static_cast<SDK::AAIController*>(controller);
}

bool OnFloor(SDK::UWorld* world, const Vec3& point, Vec3& out) {
    SDK::FVector projected{}, extent{};
    extent.X = 150, extent.Y = 150, extent.Z = 200;
    if (!SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(world, game::ToGame(point), &projected, nullptr, {},
                                                               extent)) {
        return false;
    }
    out = game::ToCore(projected);
    return true;
}

// ---- What the level has -------------------------------------------------------

int ReadNumber(const char* key) {
    using ObjectFn = void*(__fastcall*)();
    using StringFn = void*(__fastcall*)(void* out, const char* text);
    using ReadFn = int(__fastcall*)(void* self, void* key, int otherwise);
    static const auto object = reinterpret_cast<ObjectFn>(Code(kDifficultyRva, kDifficultyBytes, "the difficulty's numbers"));
    static const auto string = reinterpret_cast<StringFn>(Code(kStringRva, kStringBytes, "FString from text"));
    void* difficulty = object && string ? object() : nullptr;
    if (!difficulty) return 0;
    struct {
        void* data = nullptr;
        int num = 0, max = 0;
    } name;
    string(&name, key);
    const auto table = *reinterpret_cast<std::uint8_t**>(difficulty);
    return (*reinterpret_cast<ReadFn*>(table + kReadInteger))(difficulty, &name, 0);
}

bool HasGun(const Agent& agent) {
    if (game::IsAlive(agent.actor->GetEquippedWeapon())) return true;
    const SDK::UInventoryComponent* inventory = agent.actor->InventoryComp;
    if (!game::IsAlive(inventory)) return false;
    for (int i = 0; i < std::min(inventory->InventoryItems.Num(), 32); ++i) {
        const SDK::ABaseItem* item = inventory->InventoryItems[i];
        if (game::IsAlive(item) && game::IsA(item, SDK::ABaseMagazineWeapon::StaticClass())) return true;
    }
    return false;
}

// Notes where each suspect the level began with came from, and whether they had a gun. VIPs are
// none of them. Nor is one without: Lantern lists its two prisoners as suspects, and has them in
// restraints only some time after they were noted here.
void Note(const Roster& roster) {
    for (const Agent* agent : roster.All()) {
        if (!agent->ai || agent->role != neoai::Role::Suspect || !agent->who.settled) continue;
        if (g_listed.contains(agent->id)) {
            if (!agent->Active()) continue;
            for (Origin& origin : g_origins) {
                if (origin.id == agent->id && !origin.armed) origin.armed = HasGun(*agent);
            }
            continue;
        }
        if (g_seekers.contains(agent->id) || vip::Is(*agent)) continue;
        g_listed[agent->id] = agent->Active();
        const SDK::FDataTableRowHandle* entry = identity::Origin(*agent);
        if (!agent->Active() || !entry) continue;
        g_origins.push_back({agent->id, HasGun(*agent), agent->who.faction, entry->DataTable, entry->DataTable->Index,
                             entry->RowName});
    }
}

rules::Field Field(const Roster& roster) {
    rules::Field field;
    field.tabled = g_tabled;
    for (const Agent* agent : roster.All()) {
        if (agent->ai && agent->role == neoai::Role::Suspect && agent->Active() && !vip::Is(*agent)) ++field.standing;
    }
    return field;
}

// ---- Coming in ----------------------------------------------------------------

void ReadPlaces(SDK::UWorld* world) {
    std::vector<Vec3> spots;
    SDK::TArray<SDK::AActor*> found;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::AAISpawn::StaticClass(), &found);
    for (int i = 0; i < found.Num(); ++i) {
        if (game::IsAlive(found[i])) spots.push_back(game::Location(found[i]));
    }
    const std::size_t spawns = spots.size();
    for (const Vec3& cover : placement::CoverPoints(world)) spots.push_back(cover);
    for (const placement::Doorway& door : placement::Doorways(world)) spots.push_back(door.middle);

    // Thinned, the spawn points first: those are where the game itself puts people.
    std::vector<Vec3> kept;
    std::vector<bool> mayEnter;
    for (std::size_t i = 0; i < spots.size(); ++i) {
        const Vec3& spot = spots[i];
        if (std::any_of(kept.begin(), kept.end(), [&](const Vec3& k) {
                return Flat(k, spot) < kStopsApart && std::fabs(k.z - spot.z) < 150;
            })) {
            continue;
        }
        kept.push_back(spot);
        mayEnter.push_back(i < spawns);
    }
    g_stops.clear();
    g_ways.clear();
    for (std::size_t i = 0; i < kept.size(); ++i) {
        Vec3 floor;
        if (!OnFloor(world, kept[i], floor)) continue;
        g_stops.push_back({floor, -1});
        if (!mayEnter[i]) continue;
        Weighed way;
        way.entry.at = floor;
        for (const Vec3& exit : vip::Exits(world)) way.entry.exit = std::min(way.entry.exit, Flat(exit, floor));
        g_ways.push_back(way);
    }
    g_nextWay = g_nextParty = 0;
}

bool SeenByPolice(SDK::UWorld* world, const Roster& roster, const Vec3& floor) {
    for (const Agent* agent : roster.All()) {
        if (!Police(*agent) || agent->down) continue;
        const Vec3 eyes = game::Eyes(agent->actor);
        for (const float up : {60.0f, 160.0f}) {
            if (game::ClearLine(world, eyes, {floor.x, floor.y, floor.z + up}, agent->actor, nullptr)) return true;
        }
    }
    return false;
}

float NearestPolice(const Roster& roster, const Vec3& at) {
    float nearest = 1e9f;
    for (const Agent* agent : roster.All()) {
        if (Police(*agent) && !agent->down) nearest = std::min(nearest, game::Distance(agent->location, at));
    }
    return nearest;
}

float Walk(SDK::UWorld* world, const Vec3& from, const Agent& to) {
    Vec3 floor;
    if (!OnFloor(world, Below(to.location), floor)) return -1;
    SDK::UNavigationPath* path =
        SDK::UNavigationSystemV1::FindPathToLocationSynchronously(world, game::ToGame(from), game::ToGame(floor), nullptr, {});
    if (!game::IsAlive(path) || path->IsPartial() || path->PathPoints.Num() < 2) return -1;
    return static_cast<float>(path->GetPathLength());
}

// Goes round the ways in, a few a frame. True once all have been looked at.
bool WeighWays(SDK::UWorld* world, const Roster& roster, const Agent& vip, float share) {
    for (int i = 0; i < kWeighedPerFrame && g_nextWay < g_ways.size(); ++i) {
        rules::Entry& entry = g_ways[g_nextWay++].entry;
        entry.police = NearestPolice(roster, entry.at);
        entry.seen = false;
        entry.walk = 1e9f;
        if (!rules::MayEnter(entry, share)) {  // too near: no need for the rest
            entry.walk = -1;
            continue;
        }
        entry.walk = Walk(world, entry.at, vip);
        if (rules::MayEnter(entry, share)) entry.seen = SeenByPolice(world, roster, entry.at);
    }
    return g_nextWay >= g_ways.size();
}

const Origin* Draw(neoai::Faction faction, std::uint64_t seed) {
    std::vector<const Origin*> of;
    for (const Origin& origin : g_origins) {
        if (origin.armed && origin.faction == faction && game::IsAlive(origin.table, origin.tableIndex)) {
            of.push_back(&origin);
        }
    }
    return of.empty() ? nullptr : of[seed % of.size()];
}

// What they do adds nothing to the mission's score and is not wanted for clearing it: the
// level's own suspects are. What the police do to them can still be held against them.
void Unscore(SDK::UWorld* world, const SDK::AActor* actor) {
    const SDK::AReadyOrNotGameState* state = game::GameState(world);
    if (!state || !game::IsAlive(state->ScoringManager)) return;
    auto& groups = state->ScoringManager->ObjectiveScoreGroups;
    for (int g = 0; g < groups.Num(); ++g) {
        for (int s = 0; s < groups[g].Scores.Num(); ++s) {
            SDK::FScoreData& score = groups[g].Scores[s];
            if (!game::IsAlive(score.FromScoringComponent) || score.FromScoringComponent->GetOwner() != actor) continue;
            for (int b = 0; b < score.Bonuses.Num(); ++b) score.Bonuses[b].bEnabled = 0;
        }
    }
}

// Sends one in from a spawn point of our own, as the game does from the level's.
bool SendOne(SDK::UWorld* world, Party& party, int number) {
    const Origin* origin = Draw(party.faction, neoai::MixSeed(party.seed, 0x726f77ull + party.tries));
    if (!origin) return false;
    Vec3 floor = party.at;
    // With fewer ways in than there are of them one is used again: beside whoever came there before.
    int before = party.sent;
    for (const Party& other : g_parties) {
        if (&other != &party && other.sent > 0 && game::Distance(other.at, party.at) < kSameGoal) before += other.sent;
    }
    if (before > 0) {
        const float turn = static_cast<float>(before) * 1.9f;
        const float off = 110.0f + 25.0f * static_cast<float>(before);
        Vec3 beside;
        if (OnFloor(world, {party.at.x + off * std::cos(turn), party.at.y + off * std::sin(turn), party.at.z}, beside) &&
            std::fabs(beside.z - party.at.z) < 120) {
            floor = beside;
        }
    }
    SDK::FTransform transform{};
    transform.Rotation.W = 1;
    transform.Translation = game::ToGame(Above(floor));
    transform.Scale3D.X = transform.Scale3D.Y = transform.Scale3D.Z = 1;
    SDK::AActor* actor = SDK::UGameplayStatics::BeginDeferredActorSpawnFromClass(
        world, SDK::AAISpawn::StaticClass(), transform, SDK::ESpawnActorCollisionHandlingMethod::AlwaysSpawn, nullptr,
        SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
    if (!game::IsA(actor, SDK::AAISpawn::StaticClass())) return false;
    auto* point = static_cast<SDK::AAISpawn*>(actor);
    point->bEnabled = 1;
    point->SpawnChance = 1;
    SDK::UGameplayStatics::FinishSpawningActor(actor, transform, SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
    // Only who they are: where the level had the first of them stand, and what for, is not theirs.
    auto* chosen = reinterpret_cast<SDK::FSpawnData*>(reinterpret_cast<std::uint8_t*>(point) + kChosenEntry);
    chosen->SpawnedAI.DataTable = const_cast<SDK::UDataTable*>(origin->table);
    chosen->SpawnedAI.RowName = origin->row;
    if (!point->DoSpawn() && !game::IsAlive(point->SpawnedCharacter)) return false;
    SDK::ACyberneticCharacter* character = point->SpawnedCharacter;
    if (!game::IsAlive(character)) return false;
    Unscore(world, character);
    g_sent.push_back({character, character->Index, number});
    return true;
}

void SendIn(SDK::UWorld* world, const Roster& roster, const Agent& vip, double now) {
    const bool waiting = std::any_of(g_parties.begin(), g_parties.end(), [](const Party& p) { return p.want > 0; });
    if (!waiting) return;
    // One a frame: each costs the game a hitch.
    for (std::size_t i = 0; i < g_parties.size(); ++i) {
        Party& party = g_parties[i];
        if (!party.entered || party.want <= 0) continue;
        ++party.tries;
        if (SendOne(world, party, static_cast<int>(i))) {
            --party.want;
            ++party.sent;
            ++g_came;
        } else if (party.tries > 3 * (party.sent + party.want)) {
            LogAlways("The hunt: one of %s could not be sent in", neoai::FactionName(party.faction));
            party.want = 0;
        }
        return;
    }
    const float share = rules::DistanceShare(now - g_since);
    if (now < g_nextRound || !WeighWays(world, roster, vip, share)) return;
    // Everyone who can be placed is, out of the one round, and one a frame.
    while (g_nextParty < g_parties.size() && (g_parties[g_nextParty].entered || g_parties[g_nextParty].want <= 0)) {
        ++g_nextParty;
    }
    if (g_nextParty >= g_parties.size()) {  // and round again for those who could not be
        g_nextWay = g_nextParty = 0;
        g_nextRound = now + kRoundEvery;
        return;
    }
    Party& party = g_parties[g_nextParty];
    std::vector<rules::Entry> ways;
    for (const Weighed& way : g_ways) ways.push_back(way.entry);
    std::vector<Vec3> taken;
    float nearest = 1e9f;
    for (const Party& other : g_parties) {
        if (other.entered) taken.push_back(other.at);
    }
    const int chosen = rules::ChooseEntry(ways, taken, neoai::MixSeed(party.seed, 0x776179ull), share);
    if (chosen < 0) {
        if (now - g_since > kGivesUpSending) {
            Log("hunt: no way in for one of %s", neoai::FactionName(party.faction));
            party.want = 0;
        }
        ++g_nextParty;
        return;
    }
    rules::Entry& way = g_ways[static_cast<std::size_t>(chosen)].entry;
    way.police = NearestPolice(roster, way.at);  // they have moved since it was weighed
    way.seen = SeenByPolice(world, roster, way.at);
    if (!rules::MayEnter(way, share)) return;  // another, next frame
    party.at = way.at;
    party.entered = true;
    for (const Vec3& other : taken) nearest = std::min(nearest, game::Distance(other, party.at));
    Log("hunt: one of %s comes in at %.0f %.0f %.0f, %.0f cm on foot from the VIP, %.0f cm from the next of them",
        neoai::FactionName(party.faction), party.at.x, party.at.y, party.at.z, way.walk, taken.empty() ? 0.0f : nearest);
}

// ---- Beginning and ending -----------------------------------------------------

void Join(const Agent& agent, int party) {
    Party& of = g_parties[static_cast<std::size_t>(party)];
    Seeker seeker;
    seeker.party = party;
    seeker.place = static_cast<int>(of.members.size());
    seeker.doubt = rules::DrawDoubt(neoai::MixSeed(agent.id, g_seed));
    of.members.push_back(agent.id);
    g_listed.try_emplace(agent.id, true);  // none of those the level began with, also once it is over
    g_seekers[agent.id] = seeker;
}

void Begin(SDK::UWorld* world, const Roster& roster, const vip::Vip& vip, rules::Answer answer, double now) {
    g_vip = vip.id;
    g_since = now;
    g_announced = false;
    g_came = g_joined = 0;
    g_parties.clear();
    g_seekers.clear();
    ReadPlaces(world);

    std::vector<rules::Side> level;
    for (const Origin& origin : g_origins) {
        if (!origin.armed) continue;
        const auto it = std::find_if(level.begin(), level.end(),
                                     [&](const rules::Side& side) { return side.faction == origin.faction; });
        if (it == level.end()) level.push_back({origin.faction, 1});
        else ++it->count;
    }
    const int size = rules::DrawSize(g_tabled, static_cast<int>(level.size()), neoai::MixSeed(g_seed, vip.id));
    for (const rules::Side& side : rules::Muster(level, size)) {
        for (int i = 0; i < side.count; ++i) {
            Party party;
            party.faction = side.faction;
            party.want = 1;
            party.seed = neoai::MixSeed(g_seed, 0x7061727479ull + g_parties.size());
            party.stops = g_stops;
            party.informed = now;
            g_parties.push_back(std::move(party));
        }
    }
    if (answer == rules::Answer::Everyone) {
        // Each from where they are, on their own.
        for (const Agent* agent : roster.All()) {
            if (!agent->ai || agent->role != neoai::Role::Suspect || !agent->Active() || vip::Is(*agent)) continue;
            Party party;
            party.faction = agent->who.faction;
            party.entered = true;
            party.at = Below(agent->location);  // the others come in away from them too
            party.seed = neoai::MixSeed(g_seed, agent->id);
            party.stops = g_stops;
            party.informed = now;
            g_parties.push_back(std::move(party));
            Join(*agent, static_cast<int>(g_parties.size()) - 1);
            ++g_joined;
        }
    }
    Log("hunt: %d sent for, of %zu factions; %d of those left join; %zu places to look at, %zu ways in", size,
        level.size(), g_joined, g_stops.size(), g_ways.size());
}

void End(Roster& roster, const char* why) {
    if (!g_vip) return;
    Log("hunt: over, %s", why);
    for (const auto& [id, seeker] : g_seekers) {
        Agent* agent = roster.ById(id);
        if (!agent || seeker.phase != Phase::Going || !game::IsAlive(agent->actor, agent->index)) continue;
        if (SDK::AAIController* controller = ControllerOf(*agent)) {
            controller->StopMovement();
            controller->K2_ClearFocus();
        }
    }
    g_vip = 0;
    g_parties.clear();
    g_seekers.clear();
}

void Announce(SDK::UWorld* world, double now) {
    if (g_announced || g_parties.empty()) return;
    SDK::ATOCManager* toc = SDK::ATOCManager::Get();
    const bool there = game::IsAlive(toc);
    if (now - g_since < 1.0 || (there && toc->IsTOCSpeaking() && now - g_since < kSpeakSeconds)) return;
    g_announced = true;
    // "Be aware of potential reinforcements of hostile cells. Adapt and neutralise without delay,
    // secure the area." One take of a line with others, so it is asked for by its file.
    if (there) toc->Multicast_PlayTOCSound2D(SDK::FString(L"StartGeneric_9"), SDK::FString(L"TOC_FISA"));
    mission::Tell(world, L"TOC: Hostile reinforcements inbound. They are after the VIP.");
}

// ---- Looking for them ---------------------------------------------------------

bool Able(const Agent& agent) {
    if (!agent.Active() || agent.Impairment() > 0.5f || resolve::HandsOff(agent)) return false;
    auto* character = static_cast<SDK::ACyberneticCharacter*>(agent.actor);
    return !character->bIsFleeing && !character->IsPlayingDead() && game::IsAlive(agent.actor->GetEquippedWeapon());
}

bool PoliceInView(const Roster& roster, const Agent& agent, double now) {
    for (const auto& [id, sight] : agent.sights) {
        if (sight.visible <= 0 || now - sight.last > kInView) continue;
        const Agent* other = roster.ById(id);
        if (other && other->Active() && IsThreat(agent, *other)) return true;
    }
    return false;
}

// The rest of what an AI does has them just now.
bool Taken(const Agent& agent) {
    return agent.search.phase != search::Phase::Idle || tactics::Busy(agent) || ambush::Owns(agent) || hiding::Owns(agent);
}

// What this one makes of the VIP: seen, alone, to be shot.
void Judge(const Roster& roster, const Agent& agent, Seeker& s, const Agent& vip, double now) {
    const auto seen = agent.others.find(vip.id);
    const bool inView = !vip.down && seen != agent.others.end() && now - seen->second.last <= kInView;
    if (!inView) {
        if (now - s.vipSeen > 3) s.aloneSince = -1;
        return;
    }
    s.vipSeen = now;
    rules::View view;
    view.vip = true;
    view.police = PoliceInView(roster, agent, now);
    view.held = game::IsAlive(vip.actor->EscortedByCharacter);
    for (const neoai::Contact& contact : agent.memory.Contacts(now)) {
        const Agent* other = roster.ById(contact.id);
        if (!other || other->down || !Police(*other)) continue;
        const float off = game::Distance(contact.believedLocation, vip.location);
        const float age = static_cast<float>(now - std::max(contact.lastSeen, contact.lastHeard));
        if (rules::Attended(off, age)) view.knownPolice = std::min(view.knownPolice, off);
    }
    const bool alone = !view.police && !view.held && view.knownPolice > 1e8f;
    if (!alone) s.aloneSince = -1;
    else if (s.aloneSince < 0) s.aloneSince = now;
    view.alone = alone ? static_cast<float>(now - s.aloneSince) : 0;
    if (rules::Choose(view, s.doubt) != rules::Prey::Vip) return;
    if (s.prey != vip.id && g_logged++ < 40) {
        Log("hunt: %s finds the VIP with nobody there", game::Name(agent.actor).c_str());
    }
    s.prey = vip.id;
    s.preyAt = now;
}

bool Idle(SDK::AAIController* controller) {
    return controller->GetMoveStatus() == SDK::EPathFollowingStatus::Idle;
}

bool Ours(SDK::AAIController* controller, const Vec3& goal) {
    auto* path = controller->GetPathFollowingComponent();
    return game::IsAlive(path) && Flat(game::ToCore(path->GetPathDestination()), goal) < kSameGoal;
}

void LookFrom(Agent& agent, Seeker& s, const Party& party, double now) {
    s.phase = Phase::Looking;
    const std::uint64_t seed = neoai::MixSeed(agent.id, static_cast<std::uint64_t>(party.legs));
    s.lookUntil = now + rules::LookSeconds(seed);
    // Each another way round, the first on along the way they came.
    const float turn = std::atan2(party.heading.y, party.heading.x) + 1.7f * static_cast<float>(s.place);
    if (SDK::AAIController* controller = ControllerOf(agent)) {
        controller->K2_SetFocalPoint(game::ToGame({agent.location.x + 400 * std::cos(turn),
                                                   agent.location.y + 400 * std::sin(turn), agent.location.z}));
    }
}

bool Go(Agent& agent, Seeker& s, double now) {
    SDK::AAIController* controller = ControllerOf(agent);
    if (!controller) return false;
    s.askedAt = now;
    if (controller->MoveToLocation(game::ToGame(s.goal), 40.0f, false, true, false, true, traps::Rules(agent, s.goal),
                                   false) == SDK::EPathFollowingRequestResult::Failed) {
        return false;
    }
    placement::Cancel(agent, now);
    lean::Want(agent, {});
    s.phase = Phase::Going;
    s.slowAt = now;
    controller->K2_SetFocalPoint(game::ToGame(Above(s.goal)));
    return true;
}

// Their own place at where the party goes: not all on one spot.
Vec3 Beside(SDK::UWorld* world, const Vec3& goal, int place) {
    if (place == 0) return goal;
    const float turn = 2.4f * static_cast<float>(place);
    const float off = 130.0f + 30.0f * static_cast<float>(place);
    Vec3 floor;
    const Vec3 at{goal.x + off * std::cos(turn), goal.y + off * std::sin(turn), goal.z};
    return OnFloor(world, at, floor) && std::fabs(floor.z - goal.z) < 100 ? floor : goal;
}

void Drive(SDK::UWorld* world, const Roster& roster, Agent& agent, Seeker& s, const Party& party, double now) {
    SDK::AAIController* controller = ControllerOf(agent);
    if (!controller) return;
    if (PoliceInView(roster, agent, now) || now - agent.woundedAt < 2 || Taken(agent)) {
        s.phase = Phase::Idle;  // the fight, or whatever has them, moves them
        return;
    }
    if (s.prey && now - s.preyAt < 1.0) {
        // Stands to shoot: nobody fires at a run.
        if (!s.stood && s.phase == Phase::Going) controller->StopMovement();
        s.stood = true;
        s.phase = Phase::Idle;
        return;
    }
    s.stood = false;
    if (party.stop < 0) return;
    if (s.leg != party.legs) {
        s.leg = party.legs;
        s.goal = Beside(world, party.goal, s.place);
        if (!Go(agent, s, now)) LookFrom(agent, s, party, now);
        return;
    }
    switch (s.phase) {
        case Phase::Going:
            if (std::hypot(agent.velocity.x, agent.velocity.y) > 15) s.slowAt = now;
            if (Flat(agent.location, s.goal) < kArrived || now - s.slowAt > 2.0) return LookFrom(agent, s, party, now);
            // The game took them somewhere else: on again once that is done.
            if (!Idle(controller) && !Ours(controller, s.goal)) s.phase = Phase::Idle;
            break;
        case Phase::Idle:
            if (now - s.askedAt > 1.5 && Idle(controller) && !Go(agent, s, now)) LookFrom(agent, s, party, now);
            break;
        case Phase::Looking: break;
    }
}

void SetOut(Party& party, int stop, const Vec3& goal, const Vec3& from, double now) {
    party.stop = stop;
    party.goal = goal;
    party.heading = {goal.x - from.x, goal.y - from.y, 0};
    party.until = now + 12.0 + Flat(from, goal) / 80.0;
    ++party.legs;
}

// Where one of them saw or heard something since: there next.
bool News(SDK::UWorld* world, const Roster& roster, Party& party, double now) {
    if (now < party.nextNews) return false;
    party.nextNews = now + 0.5;
    double newest = party.informed + 1.0;
    Vec3 where;
    const Agent* by = nullptr;
    for (const neoai::ActorId id : party.members) {
        const Agent* agent = roster.ById(id);
        if (!agent || !Able(*agent)) continue;
        for (const neoai::Contact& contact : agent->memory.Contacts(now)) {
            const Agent* other = roster.ById(contact.id);
            const double at = std::max(contact.lastSeen, contact.lastHeard);
            if (other && !other->down && IsThreat(*agent, *other) && at > newest) {
                newest = at, where = contact.believedLocation, by = agent;
            }
        }
        const auto vip = agent->others.find(g_vip);
        if (vip != agent->others.end() && vip->second.last > newest) {
            newest = vip->second.last, where = vip->second.location, by = agent;
        }
    }
    Vec3 floor;
    if (!by || !OnFloor(world, Below(where), floor)) return false;
    party.informed = newest;
    if (party.stop >= 0 && Flat(floor, party.goal) < 300) return false;  // on their way there already
    SetOut(party, 0, floor, Below(by->location), now);
    return true;
}

void Lead(SDK::UWorld* world, const Roster& roster, Party& party, double now) {
    const Agent* first = nullptr;
    bool done = true;
    for (const neoai::ActorId id : party.members) {
        const Agent* agent = roster.ById(id);
        if (!agent || !Able(*agent) || Taken(*agent) || PoliceInView(roster, *agent, now)) continue;
        if (!first) first = agent;
        const Seeker& s = g_seekers.at(id);
        if (s.phase != Phase::Looking || now < s.lookUntil) done = false;
        // What they pass on the way has been looked at too.
        for (rules::Stop& stop : party.stops) {
            if (Flat(stop.at, agent->location) < 250 && std::fabs(stop.at.z - agent->location.z) < 200) stop.lookedAt = now;
        }
    }
    if (!first || News(world, roster, party, now)) return;
    if (party.stop >= 0 && !done && now < party.until) return;
    const Vec3 from = Below(first->location);
    if (party.stop >= 0) {
        for (rules::Stop& stop : party.stops) {
            if (Flat(stop.at, party.goal) < 200) stop.lookedAt = now;  // or it could not be reached
        }
    }
    const int next = rules::NextStop(party.stops, from, party.heading, now,
                                     neoai::MixSeed(party.seed, static_cast<std::uint64_t>(party.legs)));
    if (next >= 0) SetOut(party, next, party.stops[static_cast<std::size_t>(next)].at, from, now);
}

void Enlist(SDK::UWorld* world, const Roster& roster) {
    for (std::size_t i = 0; i < g_sent.size();) {
        const Sent sent = g_sent[i];
        const Agent* agent = nullptr;
        for (const Agent* other : roster.All()) {
            if (other->actor == sent.actor && other->index == sent.index) agent = other;
        }
        if (agent) {
            if (g_vip && sent.party < static_cast<int>(g_parties.size())) Join(*agent, sent.party);
            else g_listed.try_emplace(agent->id, true);  // the hunt is over already
            Unscore(world, agent->actor);  // what was not there yet as they were spawned
        }
        if (agent || !game::IsAlive(sent.actor, sent.index)) g_sent.erase(g_sent.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    }
}

void Watch(SDK::UWorld* world, Roster& roster, double now) {
    for (const vip::Vip& vip : vip::All()) {
        if (vip.fate != vip::Fate::Here || !vip.escorted || g_answered[vip.id] >= vip.taken) continue;
        g_answered[vip.id] = vip.taken;
        if (g_tabled <= 0) g_tabled = std::max(ReadNumber("MaxSuspects"), 0);
        if (g_tabled <= 0) g_tabled = static_cast<int>(g_origins.size());
        const rules::Field field = Field(roster);
        const float threshold = rules::DrawThreshold(g_seed);
        const rules::Answer answer = rules::Decide(field, threshold);
        Log("hunt: %s taken along with %d suspects up of %d tabled, threshold %.2f: %s", vip.name.c_str(), field.standing,
            field.tabled, threshold, rules::AnswerName(answer));
        if (answer == rules::Answer::Nothing) continue;
        g_answered[vip.id] = 1 << 30;  // once for each of them
        Begin(world, roster, vip, answer, now);
        return;
    }
}

}  // namespace

bool Seeking(const Agent& agent) { return g_seekers.contains(agent.id); }

bool Walking(const Agent& agent) {
    const auto it = g_seekers.find(agent.id);
    return it != g_seekers.end() && it->second.phase != Phase::Idle;
}

const Agent* Target(const Roster& roster, const Agent& agent, double now) {
    const auto it = g_seekers.find(agent.id);
    if (it == g_seekers.end() || !it->second.prey || now - it->second.preyAt > 1.0) return nullptr;
    const Agent* vip = roster.ById(it->second.prey);
    return vip && !vip->down && !PoliceInView(roster, agent, now) ? vip : nullptr;
}

void Update(SDK::UWorld* world, Roster& roster, double now, bool change) {
    if (!change || !Cfg().vipHunt || !Cfg().senses) {
        End(roster, "switched off");
        return;
    }
    Enlist(world, roster);  // before the level's own are noted: they are none of those
    Note(roster);
    if (!g_vip) {
        Watch(world, roster, now);
        return;
    }
    const vip::Vip* vip = vip::Find(g_vip);
    const Agent* agent = roster.ById(g_vip);
    if (!vip || vip->fate != vip::Fate::Here || !agent) {
        End(roster, !vip || vip->fate == vip::Fate::Here ? "the VIP is gone"
                    : vip->fate == vip::Fate::Safe       ? "the VIP is out"
                                                         : "the VIP is dead");
        return;
    }
    Announce(world, now);
    SendIn(world, roster, *agent, now);
    for (Party& party : g_parties) {
        if (!party.members.empty()) Lead(world, roster, party, now);
    }
    for (auto& [id, seeker] : g_seekers) {
        Agent* self = roster.ById(id);
        if (!self || !Able(*self)) {
            seeker.phase = Phase::Idle;
            continue;
        }
        Judge(roster, *self, seeker, *agent, now);
        Drive(world, roster, *self, seeker, g_parties[static_cast<std::size_t>(seeker.party)], now);
    }
}

bool Force(Roster& roster, double now) {
    SDK::UWorld* world = game::World();
    if (!world || g_vip) return false;
    for (const vip::Vip& vip : vip::All()) {
        if (vip.fate != vip::Fate::Here) continue;
        if (g_tabled <= 0) g_tabled = std::max(ReadNumber("MaxSuspects"), static_cast<int>(g_origins.size()));
        g_answered[vip.id] = 1 << 30;
        Begin(world, roster, vip, rules::Answer::Everyone, now);
        return true;
    }
    return false;
}

std::string Describe(const Agent& agent) {
    const auto it = g_seekers.find(agent.id);
    if (it == g_seekers.end()) return {};
    const Seeker& s = it->second;
    if (s.prey) return "after the VIP: found";
    return s.phase == Phase::Going     ? "after the VIP: on the way"
           : s.phase == Phase::Looking ? "after the VIP: looking round"
                                       : "after the VIP";
}

std::string Status() {
    int waiting = 0, up = 0, looked = 0;
    for (const Party& party : g_parties) {
        waiting += party.want;
        looked += party.legs;
    }
    up = static_cast<int>(g_seekers.size());
    char text[200];
    snprintf(text, sizeof text, "active=%d tabled=%d origins=%zu parties=%zu came=%d waiting=%d joined=%d seekers=%d legs=%d",
             g_vip ? 1 : 0, g_tabled, g_origins.size(), g_parties.size(), g_came, waiting, g_joined, up, looked);
    return text;
}

void Reset() {
    g_seed = neoai::MixSeed(GetTickCount64(), 0x68756e74ull);
    g_listed.clear();
    g_origins.clear();
    g_parties.clear();
    g_seekers.clear();
    g_sent.clear();
    g_answered.clear();
    g_stops.clear();
    g_ways.clear();
    g_nextWay = g_nextParty = 0;
    g_nextRound = -100;
    g_vip = 0;
    g_since = -100;
    g_announced = false;
    g_tabled = g_came = g_joined = g_logged = 0;
}

}  // namespace mod::hunt
