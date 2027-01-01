#include "stage.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "activities.h"
#include "ambush.h"
#include "ammotypes.h"
#include "body.h"
#include "civilian.h"
#include "config.h"
#include "cover.h"
#include "crouch.h"
#include "director.h"
#include "doorpull.h"
#include "doors.h"
#include "fire.h"
#include "game.h"
#include "hiding.h"
#include "hook.h"
#include "hunt.h"
#include "kit.h"
#include "log.h"
#include "melee.h"
#include "mind.h"
#include "mission.h"
#include "movement.h"
#include "natives.h"
#include "officers.h"
#include "orders.h"
#include "parity.h"
#include "parts.h"
#include "resolve.h"
#include "rooms.h"
#include "tactics.h"
#include "traps.h"
#include "targeting.h"
#include "vip.h"
#include <neoai/names.h>

namespace mod::stage {
namespace {

constexpr float kRadians = 0.017453292f;
constexpr float kHalfHeight = 90.0f;       // of a standing character: actor location above the floor
constexpr int kPairsPerFrame = 60;         // spot pairs a `place` tries in one frame
constexpr float kPlayerStride = 100.0f;    // cm the player walks either side per second of period

struct Command {
    std::string seq, verb;
    std::map<std::string, std::string> args;

    std::string Text(const char* key, const char* fallback = "") const {
        const auto it = args.find(key);
        return it != args.end() ? it->second : std::string(fallback);
    }
    float Number(const char* key, float fallback) const {
        const auto it = args.find(key);
        return it != args.end() ? static_cast<float>(std::atof(it->second.c_str())) : fallback;
    }
};

constexpr int kNoFocus = -2;

struct Held {
    bool hold = false;              // stand where put
    bool crouch = false, crouchSet = false;
    float stress = -1, suppression = -1, health = -1, morale = -1;
    float nerve = -1;               // the game's own morale, kept at this share of full
    bool walk = false;              // at a steady velocity (cm/s), for the swing tests
    float walkX = 0, walkY = 0;
    bool strafe = false;
    int aim = -1;                   // the sights held up (1) or down (0), -1: left alone
    float period = 1.5f, scale = 1.0f;
    double since = 0;
    neoai::Vec3 anchor;             // where the player's strafe is centred
    int leg = -1;                   // which way the player is being walked
    double toggled = -100;          // the player's crouch is a toggle: give it time to take
    int focus = kNoFocus;           // whom a staged attacker keeps its eyes on (-1 the player)
};

struct Search {
    std::optional<neoai::Vec3> stays;  // the floor under a target that is not to be moved
    std::vector<std::pair<int, int>> pairs;  // indices into the nav points: shooter, target
    std::size_t next = 0;
    bool active = false;
};

std::deque<Command> g_commands;
std::map<int, Held> g_held;        // by object index; -1 is the player
std::vector<neoai::Vec3> g_points;
Search g_search;

// A use key put down by the `usekey` command for a set time: which handler, and when it comes up.
struct UseDown {
    int which = 0;
    double until = 0;
};
UseDown g_useDown;

// The player's use key, as the game's own handler takes it: see the `usekey` command.
bool PressUse(SDK::UWorld* world, int which, bool down) {
    SDK::APawn* pawn = SDK::UGameplayStatics::GetPlayerPawn(world, 0);
    if (!game::IsAlive(pawn) || !game::IsA(pawn, SDK::APlayerCharacter::StaticClass())) return false;
    struct Call {
        SDK::APlayerCharacter* player;
        int which;
        bool down, done;
    } call{static_cast<SDK::APlayerCharacter*>(pawn), which, down, false};
    // As the game: the press on a door that follows is one NeoAI sees.
    AsTheGame(
        [](void* context) {
            auto* k = static_cast<Call*>(context);
            k->done = UseKey(k->player, k->which, k->down);
        },
        &call);
    return call.done;
}

// An open, level patch of floor for staged swings, and the direction the swings face.
struct Arena {
    bool found = false;
    neoai::Vec3 floor;
    float yaw = 0;
    std::size_t next = 0;  // search position in g_points
    bool searching = false;
    float radius = 0;
} g_arena;

// A staged swing under way: the two placed, walking, waiting for the moment.
struct PendingSwing {
    bool active = false;
    double at = 0;
    neoai::Vec3 from, to;  // where the two were put
    bool still = false;    // neither of them walks
} g_swing;
ULONGLONG g_nextRead = 0, g_menuSince = 0;
bool g_announced = false;
unsigned g_random = 12345;

int Random(int below) {
    g_random = g_random * 1103515245u + 12345u;
    return below > 0 ? static_cast<int>((g_random >> 16) % static_cast<unsigned>(below)) : 0;
}

void Reply(const Command& c, const char* kind, const char* format, ...) {
    char text[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    // The replies alone do not say what was asked. Its own line, so that nothing that reads
    // the reply takes the arguments for part of it.
    if (std::strcmp(kind, "fail") == 0) {
        std::string asked = c.verb;
        for (const auto& [key, value] : c.args) asked += " " + key + "=" + value;
        Log("stage %s was: %s", c.seq.c_str(), asked.c_str());
    }
    Log("stage %s %s %s", c.seq.c_str(), kind, text);
}

std::wstring Wide(const std::string& text) { return std::wstring(text.begin(), text.end()); }

void ReadFile() {
    const std::wstring path = ConfigFolder() + L"stage.cmd";
    FILE* file = _wfsopen(path.c_str(), L"rb", _SH_DENYWR);
    if (!file) return;
    std::string text;
    char buffer[4096];
    for (std::size_t n; (n = fread(buffer, 1, sizeof buffer, file)) > 0 && text.size() < (1u << 16);) {
        text.append(buffer, n);
    }
    fclose(file);
    DeleteFileW(path.c_str());

    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(start, end - start);
        start = end + 1;

        Command c;
        std::size_t at = 0;
        int word = 0;
        while (at < line.size()) {
            const std::size_t from = line.find_first_not_of(" \t\r", at);
            if (from == std::string::npos) break;
            std::size_t to = line.find_first_of(" \t\r", from);
            if (to == std::string::npos) to = line.size();
            const std::string token = line.substr(from, to - from);
            at = to;
            if (word == 0) c.seq = token;
            else if (word == 1) c.verb = token;
            else if (const auto equals = token.find('='); equals != std::string::npos)
                c.args[token.substr(0, equals)] = token.substr(equals + 1);
            ++word;
        }
        if (!c.verb.empty()) g_commands.push_back(std::move(c));
    }
}

SDK::APlayerController* Controller(SDK::UWorld* world) {
    SDK::APlayerController* pc = SDK::UGameplayStatics::GetPlayerController(world, 0);
    return game::IsAlive(pc) ? pc : nullptr;
}

// A game text as one word, for the replies.
std::string Words(const SDK::FText& text) {
    std::string out = SDK::UKismetTextLibrary::Conv_TextToString(text).ToString();
    std::replace(out.begin(), out.end(), ' ', '_');
    return out;
}

Agent* ByIndex(Roster& roster, int index) {
    for (Agent* agent : roster.All()) {
        if (agent->index == index) return agent;
    }
    return nullptr;
}

Agent* Player(Roster& roster) {
    for (Agent* agent : roster.All()) {
        if (agent->role == neoai::Role::Player) return agent;
    }
    return nullptr;
}

// "player" or an object index from `list`.
Agent* Named(Roster& roster, const std::string& who) {
    if (who == "player") return Player(roster);
    return who.empty() ? nullptr : ByIndex(roster, std::atoi(who.c_str()));
}

int KeyOf(const Agent& agent) { return agent.role == neoai::Role::Player ? -1 : agent.index; }

SDK::AController* ControllerOf(SDK::AReadyOrNotCharacter* actor) { return actor->Controller; }

void StopMoving(SDK::AReadyOrNotCharacter* actor) {
    SDK::AController* controller = ControllerOf(actor);
    if (game::IsAlive(controller)) controller->StopMovement();
}

void Face(SDK::AReadyOrNotCharacter* actor, const neoai::Vec3& towards, float pitch, float turned = 0) {
    const neoai::Vec3 from = game::Location(actor);
    const float yaw = std::atan2(towards.y - from.y, towards.x - from.x) / kRadians + turned;
    SDK::FRotator body{};
    body.Yaw = yaw;
    actor->K2_SetActorRotation(body, true);
    if (SDK::AController* controller = ControllerOf(actor); game::IsAlive(controller)) {
        SDK::FRotator view = body;
        view.Pitch = pitch;
        controller->SetControlRotation(view);
    }
}

void Park(Agent& agent, int slot) {
    SDK::AReadyOrNotCharacter* actor = agent.actor;
    StopMoving(actor);
    if (game::IsAlive(actor->CharacterMovement)) actor->CharacterMovement->DisableMovement();
    actor->SetActorTickEnabled(false);
    actor->SetActorHiddenInGame(true);
    actor->SetActorEnableCollision(false);
    neoai::Vec3 at = agent.location;
    at.z = -20000.0f - 200.0f * static_cast<float>(slot);
    actor->K2_SetActorLocation(game::ToGame(at), false, nullptr, true);
}

void SampleNavigation(SDK::UWorld* world, Roster& roster, int count, float radius, const Agent* around = nullptr) {
    g_points.clear();
    std::vector<neoai::Vec3> origins;
    for (const Agent* agent : roster.All()) {
        if (agent->location.z > -5000.0f && (!around || agent == around)) origins.push_back(agent->location);
    }
    for (int i = 0; i < count * 3 && static_cast<int>(g_points.size()) < count && !origins.empty(); ++i) {
        SDK::FVector out{};
        const neoai::Vec3 origin = origins[static_cast<std::size_t>(Random(static_cast<int>(origins.size())))];
        if (!SDK::UNavigationSystemV1::K2_GetRandomReachablePointInRadius(world, game::ToGame(origin), &out, radius,
                                                                          nullptr, {})) {
            continue;
        }
        const neoai::Vec3 point = game::ToCore(out);
        bool crowded = false;  // "near" is a macro to windows.h
        for (const neoai::Vec3& other : g_points) crowded = crowded || game::Distance(other, point) < 60.0f;
        if (!crowded) g_points.push_back(point);
    }
}

// The share of a body standing (or crouched) on `floor` that eyes at `eye` could see,
// sampled at a dozen points: enough to choose a spot with; the shots measure the real one.
float TemplateCover(SDK::UWorld* world, const neoai::Vec3& eye, const neoai::Vec3& floor, bool crouched,
                    SDK::AActor* a, SDK::AActor* b) {
    struct Point {
        float side, up, weight;
    };
    // up is above the floor
    static constexpr Point kStanding[] = {{0, 168, 0.11f},  {-12, 138, 0.10f}, {12, 138, 0.10f}, {0, 118, 0.12f},
                                          {0, 95, 0.12f},   {-28, 120, 0.06f}, {28, 120, 0.06f}, {-12, 60, 0.09f},
                                          {12, 60, 0.09f},  {-12, 20, 0.075f}, {12, 20, 0.075f}};
    const float scale = crouched ? 0.68f : 1.0f;
    const neoai::Vec3 line{floor.x - eye.x, floor.y - eye.y, 0};
    const float length = std::max(std::hypot(line.x, line.y), 1.0f);
    const float rightX = -line.y / length, rightY = line.x / length;
    float seen = 0, whole = 0;
    for (const Point& p : kStanding) {
        const neoai::Vec3 at{floor.x + rightX * p.side, floor.y + rightY * p.side, floor.z + p.up * scale};
        whole += p.weight;
        if (game::ClearLine(world, eye, at, a, b)) seen += p.weight;
    }
    return seen / whole;
}

// Puts `who` on a nav point that `from` cannot see, `nearest`..`furthest` cm from them, and
// holds them there.
bool MoveOutOfSight(SDK::UWorld* world, Roster& roster, Agent& who, Agent& from, float nearest, float furthest,
                    neoai::Vec3* where = nullptr, const neoai::Vec3* keepClearOf = nullptr, float clearance = 0) {
    if (g_points.size() < 100) SampleNavigation(world, roster, 600, 6000.0f);
    if (g_points.empty()) return false;
    const neoai::Vec3 eyes = game::Eyes(from.actor);
    const neoai::Vec3 base = game::Location(from.actor);
    const std::size_t first = static_cast<std::size_t>(Random(static_cast<int>(g_points.size())));
    for (std::size_t i = 0; i < g_points.size(); ++i) {
        const neoai::Vec3 p = g_points[(first + i) % g_points.size()];
        const float distance = game::Distance(p, base);
        if (distance < nearest || distance > furthest || std::fabs(p.z + kHalfHeight - base.z) > 150.0f) continue;
        if (keepClearOf && game::Distance(p, *keepClearOf) < clearance) continue;
        if (!game::ClearLine(world, {p.x, p.y, p.z + 15}, {p.x, p.y, p.z + 175}, who.actor, from.actor)) continue;
        if (TemplateCover(world, eyes, p, false, from.actor, who.actor) > 0) continue;
        const neoai::Vec3 to{p.x, p.y, p.z + kHalfHeight + 2};
        StopMoving(who.actor);
        who.actor->K2_SetActorLocation(game::ToGame(to), false, nullptr, true);
        Held& held = g_held[KeyOf(who)];
        held.hold = true;
        held.since = 0;
        if (where) *where = to;
        return true;
    }
    return false;
}

void StartSearch(Roster& roster, const Command& c) {
    g_search = {};
    if (g_points.empty()) SampleNavigation(SDK::UWorld::GetWorld(), roster, 400, 6000.0f);
    const float wanted = c.Number("dist", 700.0f), tolerance = c.Number("tol", 0.1f);
    g_random = static_cast<unsigned>(c.Number("seed", 1.0f)) * 2654435761u + 7u;
    // stay=1: the target stays where they are, and only the shooter is put somewhere.
    const Agent* target = Named(roster, c.Text("target", "player"));
    if (c.Number("stay", 0) > 0 && target) {
        g_search.stays = {target->location.x, target->location.y, target->location.z - kHalfHeight};
    }
    for (std::size_t i = 0; i < g_points.size(); ++i) {
        for (std::size_t j = 0; j < (g_search.stays ? 1 : g_points.size()); ++j) {
            const neoai::Vec3 &a = g_points[i], &b = g_search.stays ? *g_search.stays : g_points[j];
            const float flat = std::hypot(a.x - b.x, a.y - b.y);
            if (std::fabs(flat - wanted) > tolerance * wanted || std::fabs(a.z - b.z) > 150.0f) continue;
            g_search.pairs.push_back({static_cast<int>(i), static_cast<int>(j)});
        }
    }
    for (std::size_t i = g_search.pairs.size(); i > 1; --i) {
        std::swap(g_search.pairs[i - 1], g_search.pairs[static_cast<std::size_t>(Random(static_cast<int>(i)))]);
    }
    g_search.active = true;
}

// Somebody else stands, or is to stand, within 3 m of `at`.
bool Crowded(Roster& roster, const Agent& self, const neoai::Vec3& at) {
    for (const Agent* other : roster.All()) {
        if (other == &self || !other->Active()) continue;
        if (std::hypot(other->location.x - at.x, other->location.y - at.y) < 300.0f) return true;
    }
    return false;
}

// True when the command is finished.
bool ContinueSearch(SDK::UWorld* world, Roster& roster, const Command& c) {
    Agent* shooter = Named(roster, c.Text("shooter"));
    Agent* target = Named(roster, c.Text("target", "player"));
    if (!shooter || !target) {
        Reply(c, "fail", "no such shooter or target");
        return true;
    }
    const float low = c.Number("covermin", 0.9f), high = c.Number("covermax", 1.01f);
    const bool targetCrouched = c.Number("tcrouch", 0) > 0, shooterCrouched = c.Number("scrouch", 0) > 0;
    for (int tried = 0; tried < kPairsPerFrame && g_search.next < g_search.pairs.size(); ++tried) {
        const auto [i, j] = g_search.pairs[g_search.next++];
        const neoai::Vec3 a = g_points[static_cast<std::size_t>(i)],
                          b = g_search.stays ? *g_search.stays : g_points[static_cast<std::size_t>(j)];
        // Nobody else within reach of them.
        if (g_search.stays && Crowded(roster, *shooter, a)) continue;
        const neoai::Vec3 eye{a.x, a.y, a.z + (shooterCrouched ? 105.0f : 155.0f)};
        // Room to stand in both places, and a floor under them.
        if (!game::ClearLine(world, {a.x, a.y, a.z + 15}, {a.x, a.y, a.z + 175}, shooter->actor, target->actor)) continue;
        if (!game::ClearLine(world, {b.x, b.y, b.z + 15}, {b.x, b.y, b.z + 175}, shooter->actor, target->actor)) continue;
        const float cover = TemplateCover(world, eye, b, targetCrouched, shooter->actor, target->actor);
        if (cover < low || cover > high) continue;

        StopMoving(shooter->actor);
        const neoai::Vec3 from{a.x, a.y, a.z + kHalfHeight + 2}, to{b.x, b.y, b.z + kHalfHeight + 2};
        shooter->actor->K2_SetActorLocation(game::ToGame(from), false, nullptr, true);
        if (!g_search.stays) target->actor->K2_SetActorLocation(game::ToGame(to), false, nullptr, true);
        Face(shooter->actor, to, std::atan2(to.z - from.z, std::max(std::hypot(to.x - from.x, to.y - from.y), 1.0f)) /
                                     kRadians);
        if (!g_search.stays) Face(target->actor, from, 0, c.Number("turn", 0));
        Held& held = g_held[KeyOf(*shooter)];
        held.hold = true;
        held.crouch = shooterCrouched;
        held.crouchSet = true;
        Held& other = g_held[KeyOf(*target)];
        other.hold = true;
        held.since = other.since = 0;  // a new spot: strafe about it
        other.crouch = targetCrouched;
        other.crouchSet = true;
        // apart=1: the shooter takes up the spot and watches it, the target waits out of
        // sight, so that the shooter has not seen them; `react at=` then brings them on.
        if (c.Number("apart", 0) > 0 && !MoveOutOfSight(world, roster, *target, *shooter, 300.0f, 2500.0f)) {
            Reply(c, "fail", "no hidden spot to wait in");
            return true;
        }
        Reply(c, "ok", "dist=%.0f cover=%.2f tried=%zu from=%.0f,%.0f,%.0f to=%.0f,%.0f,%.0f at=%.0f,%.0f,%.0f",
              std::hypot(a.x - b.x, a.y - b.y), cover, g_search.next, a.x, a.y, a.z, b.x, b.y, b.z, to.x, to.y, to.z);
        return true;
    }
    if (g_search.next >= g_search.pairs.size()) {
        Reply(c, "fail", "no spot: %zu pairs at that distance, none with that cover", g_search.pairs.size());
        return true;
    }
    return false;
}

// Gives the magazines of `weapon` the types listed ("0,1,1", numbers in the weapon's own list),
// the one in the gun first; a shotgun's shells in the gun get the first of them too.
void LoadTypes(SDK::ABaseMagazineWeapon* weapon, const std::string& list) {
    using SetTypeFn = void(__fastcall*)(SDK::ABaseWeapon*, SDK::FName);
    static const auto set = reinterpret_cast<SetTypeFn>(
        Code(0x49DDB40, "48 89 54 24 10 4C 8B DC 53 57 48 81 EC F8 01 00 00", "SetAmmoType"));
    std::vector<int> types;
    for (const char* at = list.c_str(); *at;) {
        char* end = nullptr;
        types.push_back(static_cast<int>(std::strtol(at, &end, 10)));
        if (end == at) return;
        at = *end == ',' ? end + 1 : end;
    }
    for (const int type : types) {
        if (type < 0 || type >= weapon->AmmunitionTypes.Num()) return;
    }
    if (types.empty() || !set) return;
    std::size_t next = 1;
    for (int i = 0; i < weapon->Magazines.Num(); ++i) {
        const bool inGun = i == weapon->MagIndex;
        const int type = inGun ? types[0] : types[std::min(next++, types.size() - 1)];
        weapon->Magazines[i].AmmoType = static_cast<std::uint16_t>(type);
    }
    if (game::IsA(weapon, SDK::AShotgun::StaticClass())) {
        auto& shells = static_cast<SDK::AShotgun*>(weapon)->Shells;
        for (int i = 0; i < shells.Num(); ++i) shells[i] = types[0];
    }
    weapon->QueuedAmmoType = types[0];
    set(weapon, weapon->AmmunitionTypes[types[0]]);
}

SDK::ABaseWeapon* Arm(SDK::UWorld* world, SDK::AReadyOrNotCharacter* who, const std::string& folder,
                      const std::string& name, std::string& why) {
    SDK::AActor* actor = kit::SpawnItem(world, who, folder, name, why);
    if (!actor) return nullptr;
    if (!game::IsA(actor, SDK::ABaseWeapon::StaticClass())) {
        why = "not a weapon";
        return nullptr;
    }
    auto* weapon = static_cast<SDK::ABaseWeapon*>(actor);
    if (!game::IsAlive(who->InventoryComp)) {
        why = "no inventory";
        return nullptr;
    }
    who->InventoryComp->AddInventoryItem(weapon);
    if (!who->InventoryComp->PutItemInHands(weapon, true, true, false)) {
        why = "not put in hands";
        return nullptr;
    }
    return weapon;
}

// The model part a struck bone belongs to, as a letter: head, torso, pelvis, a/A left and
// right arm, l/L left and right leg, o anything else of theirs.
char PartLetter(std::string bone) {
    for (char& c : bone) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));  // "Head", "hand_LE"
    auto has = [&](const char* word) { return bone.find(word) != std::string::npos; };
    const bool left = has("_le");
    if (has("head") || has("neck") || has("jaw") || has("eye")) return 'H';
    if (has("spine") || has("clavicle") || has("breast")) return 'T';
    if (has("pelvis")) return 'P';
    if (has("arm") || has("hand") || has("thumb") || has("index") || has("middle") || has("ring") || has("pinky"))
        return left ? 'a' : 'A';
    if (has("thigh") || has("calf") || has("foot") || has("ball") || has("toe")) return left ? 'l' : 'L';
    return 'o';
}

// What a bullet from the shooter's eyes would strike, cell by cell over the target, beside
// what the model says is there. Rows go down from above the head; '#' is something nearer
// than the target in the way.
void Scan(SDK::UWorld* world, Roster& roster, const Command& c) {
    Agent* shooter = Named(roster, c.Text("shooter"));
    Agent* target = Named(roster, c.Text("target", "player"));
    if (!shooter || !target || !game::IsAlive(target->actor->Mesh)) {
        Reply(c, "fail", "no such shooter or target");
        return;
    }
    static const SDK::FName spine = game::MakeName(L"spine_3");
    const neoai::Vec3 eyes = game::Eyes(shooter->actor);
    const neoai::Vec3 chest = game::ToCore(target->actor->Mesh->GetSocketLocation(spine));
    neoai::TargetView view;
    view.distance = game::Distance(eyes, chest);
    view.stance = game::Crouched(target->actor) ? neoai::Stance::Crouched : neoai::Stance::Standing;
    view.facingDegrees = game::BearingDegrees(game::Forward(target->actor), target->location, shooter->location);
    std::vector<body::Seen> seen;
    view.body = body::Measure(world, shooter->actor, target->actor, eyes, eyes, chest, view.facingDegrees, &seen);
    view.visibleFraction = view.body.measured ? neoai::VisibleShare(view) : 0.0f;

    neoai::AimSolution aim;
    if (const Gun gun = ReadGun(*shooter, game::Time(world)); gun.weapon) {
        aim = neoai::SolveAim(ShooterOf(*shooter, gun, game::Time(world)), view);
    }

    const float step = std::clamp(c.Number("step", 3.0f), 1.0f, 10.0f);
    const float wide = c.Number("wide", 66.0f), high = c.Number("high", 51.0f), low = c.Number("low", 150.0f);
    const int columns = static_cast<int>(2 * wide / step) + 1, rows = static_cast<int>((high + low) / step) + 1;

    std::string parts;
    for (const neoai::PartView& part : view.body.parts) {
        char one[48];
        std::snprintf(one, sizeof one, "%s%.3f,%.1f,%.1f", parts.empty() ? "" : ";", part.visible, part.right, part.up);
        parts += one;
    }
    Reply(c, "item",
          "view dist=%.1f crouch=%d facing=%.1f visible=%.3f role=%s aim=%.3f,%.3f step=%.1f wide=%.1f high=%.1f "
          "columns=%d rows=%d parts=%s",
          view.distance, view.stance == neoai::Stance::Crouched, view.facingDegrees, view.visibleFraction,
          target->role == neoai::Role::Player ? "player" : target->role == neoai::Role::Suspect ? "suspect" : "other",
          aim.yawDegrees, aim.pitchDegrees, step, wide, high, columns, rows, parts.c_str());

    // Where the joints are, cm right and up of the chest, for trying other shapes offline.
    static const char* const kJoints[] = {"head",        "neck_1",      "spine_3",     "spine_1",     "pelvis",
                                          "thigh_LE",    "thigh_RI",    "calf_LE",     "calf_RI",     "foot_LE",
                                          "foot_RI",     "upperarm_LE", "upperarm_RI", "lowerarm_LE", "lowerarm_RI",
                                          "hand_LE",     "hand_RI"};
    const float acrossYaw = std::atan2(chest.y - eyes.y, chest.x - eyes.x);
    std::string joints;
    for (const char* bone : kJoints) {
        const SDK::FName name = game::MakeName(Wide(bone).c_str());
        if (!target->actor->Mesh->DoesSocketExist(name)) continue;
        const neoai::Vec3 at = game::ToCore(target->actor->Mesh->GetSocketLocation(name));
        char one[64];
        std::snprintf(one, sizeof one, "%s%s:%.1f,%.1f", joints.empty() ? "" : ";", bone,
                      -(at.x - chest.x) * std::sin(acrossYaw) + (at.y - chest.y) * std::cos(acrossYaw),
                      at.z - chest.z);
        joints += one;
    }
    Reply(c, "item", "joints %s", joints.c_str());

    // The points the visibility came from, a dozen a line: part:cm right,cm up,clear.
    std::string points;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        char one[48];
        std::snprintf(one, sizeof one, "%s%d:%.1f,%.1f,%d", points.empty() ? "" : ";", static_cast<int>(seen[i].part),
                      seen[i].right, seen[i].up, static_cast<int>(seen[i].clear));
        points += one;
        if (i + 1 == seen.size() || i % 12 == 11) {
            Reply(c, "item", "samples %s", points.c_str());
            points.clear();
        }
    }

    const float yaw = std::atan2(chest.y - eyes.y, chest.x - eyes.x);
    const float pitch = std::atan2(chest.z - eyes.z, std::max(std::hypot(chest.x - eyes.x, chest.y - eyes.y), 1.0f));
    SDK::AActor* mine = shooter->actor->GetEquippedWeapon();
    if (!game::IsAlive(mine)) mine = nullptr;
    const float reach = view.distance + 400.0f;
    for (int row = 0; row < rows; ++row) {
        std::string real, model;
        const float up = std::atan((high - static_cast<float>(row) * step) / view.distance);
        for (int column = 0; column < columns; ++column) {
            const float right = std::atan((static_cast<float>(column) * step - wide) / view.distance);
            const int part = neoai::SilhouetteHit(view, {right / kRadians, up / kRadians});
            model += part < 0 ? '.' : "HTPaAlLo"[std::min(part, 7)];

            const float y = yaw + right, p = pitch + up;
            const neoai::Vec3 end{eyes.x + std::cos(p) * std::cos(y) * reach,
                                  eyes.y + std::cos(p) * std::sin(y) * reach, eyes.z + std::sin(p) * reach};
            SDK::FHitResult hit{};
            char letter = '.';
            if (game::LineHit(world, eyes, end, shooter->actor, mine, hit)) {
                SDK::UPrimitiveComponent* component = hit.Component.Get();
                SDK::AActor* actor = game::IsAlive(component) ? component->GetOwner() : nullptr;
                if (actor == target->actor) letter = PartLetter(hit.BoneName.ToString());
                else if (game::Distance(eyes, game::ToCore(hit.ImpactPoint)) < view.distance - 40.0f) letter = '#';
            }
            real += letter;
        }
        Reply(c, "item", "row %d %s %s", row, real.c_str(), model.c_str());
    }
    Reply(c, "ok", "rows=%d", rows);
}

SDK::ACyberneticController* BrainOf(const Agent& agent) {
    SDK::AController* controller = agent.actor->Controller;
    return game::IsA(controller, SDK::ACyberneticController::StaticClass())
               ? static_cast<SDK::ACyberneticController*>(controller)
               : nullptr;
}

int IndexOf(Roster& roster, const SDK::UObject* actor) {
    const Agent* agent = roster.Find(actor);
    return agent ? agent->index : -1;
}

// The stock AI's idea of `about`, beside NeoAI's and the truth.
void Beliefs(SDK::UWorld* world, Roster& roster, const Command& c) {
    Agent* who = Named(roster, c.Text("who"));
    Agent* about = Named(roster, c.Text("about", "player"));
    SDK::ACyberneticController* brain = who ? BrainOf(*who) : nullptr;
    if (!who || !about || !brain || !game::IsAlive(brain->TargetingComponent)) {
        Reply(c, "fail", "no such pair");
        return;
    }
    const double now = game::Time(world);
    auto* targeting = brain->TargetingComponent;
    float view = -9999.0f;  // no entry
    auto& seen = targeting->CharactersSeen;
    for (int i = 0; i < seen.NumAllocated(); ++i) {
        if (seen.IsValidIndex(i) && seen[i].First == about->actor) view = seen[i].Second;
    }
    const auto sight = who->sights.find(about->id);
    const double sightAge = sight == who->sights.end() ? -1.0 : now - sight->second.last;
    const auto contact = who->memory.Recall(about->id, now);
    const neoai::Vec3 believed = contact ? contact->believedLocation : neoai::Vec3{};
    const SDK::FVector& kept = targeting->LastKnownTargetPosition;
    const neoai::Vec3 lktp = game::ToCore(kept);
    auto* activity = brain->InvestigateStimulusActivity;
    const bool investigating = game::IsAlive(activity) && brain->CurrentActivity == activity;
    const SDK::UObject* doing = brain->CurrentActivity;
    Reply(c, "ok",
          "view=%.2f canSee=%d sightAge=%.2f lookAge=%.2f tracked=%d last=%d lktp=%.0f,%.0f,%.0f "
          "truth=%.0f,%.0f,%.0f believed=%.0f,%.0f,%.0f known=%d radius=%.0f toTruth=%.0f toBelief=%.0f "
          "instigator=%d investigating=%d activity=%s fired=%d pos=%.0f,%.0f,%.0f tickAge=%.2f tickOn=%d "
          "interval=%.2f heardAge=%.2f",
          view, static_cast<int>(targeting->CanCharacterBeSeen(about->actor)), sightAge, now - who->lookedAt,
          IndexOf(roster, targeting->TrackedTarget), IndexOf(roster, targeting->LastTrackedTarget), lktp.x, lktp.y,
          lktp.z, about->location.x, about->location.y, about->location.z, believed.x, believed.y, believed.z,
          contact ? 1 : 0, contact ? contact->uncertaintyRadius : -1.0f, game::Distance(lktp, about->location),
          contact ? game::Distance(lktp, believed) : -1.0f,
          game::IsAlive(activity) ? IndexOf(roster, activity->Instigator) : -1, investigating,
          doing ? game::ClassName(doing).c_str() : "-", who->fired, who->location.x, who->location.y,
          who->location.z, now - who->targetedAt, static_cast<int>(targeting->IsComponentTickEnabled()),
          targeting->PrimaryComponentTick.TickInterval,
          contact && contact->lastHeard >= 0 ? now - contact->lastHeard : -1.0);
}

// What NeoAI has the character doing: whom it takes on, searching, and placing.
void ReportTactics(SDK::UWorld* world, Roster& roster, const Command& c) {
    Agent* who = Named(roster, c.Text("who"));
    SDK::ACyberneticController* brain = who ? BrainOf(*who) : nullptr;
    if (!who || !brain || !game::IsAlive(brain->TargetingComponent)) {
        Reply(c, "fail", "no such AI");
        return;
    }
    const double now = game::Time(world);
    const auto index = [&](neoai::ActorId id) {
        const Agent* other = roster.ById(id);
        return other ? other->index : -1;
    };
    const search::State& s = who->search;
    const placement::State& p = who->place;
    static const char* const kSearch[] = {"idle", "going", "looking", "waiting"};
    static const char* const kPlace[] = {"idle", "moving", "holding"};
    Reply(c, "ok",
          "tracked=%d chosen=%d search=%s stops=%d quarry=%d searchGoal=%.0f,%.0f,%.0f opening=%d place=%s "
          "approach=%d watch=%.0f,%.0f,%.0f peek=%s hide=%s sees=%.2f shows=%.2f peeking=%d fitted=%d judges=%d "
          "enough=%.2f past=%.1f leanx=%.1f leanz=%.1f threatAge=%.1f still=%.1f skill=%d %s",
          IndexOf(roster, brain->TargetingComponent->TrackedTarget), index(who->chosenThreat),
          kSearch[static_cast<int>(s.phase)], s.stops, index(s.quarry), s.goal.x, s.goal.y, s.goal.z,
          static_cast<int>(s.opening), kPlace[static_cast<int>(p.phase)], static_cast<int>(p.approach), p.threatAt.x,
          p.threatAt.y, p.threatAt.z, lean::Name(p.peek), lean::Name(p.hide), p.sees, p.shows,
          static_cast<int>(p.peeking), static_cast<int>(p.fitted), static_cast<int>(p.draw.judges), p.enough, p.past,
          who->lean.x, who->lean.z, now - who->threatAt,
          p.stillSince < 0 ? -1.0 : now - p.stillSince, static_cast<int>(who->skill),
          tactics::Status(roster, *who, now).c_str());
}

bool ReadPoint(const Command& c, const char* key, neoai::Vec3& out) {
    const std::string text = c.Text(key);
    return std::sscanf(text.c_str(), "%f,%f,%f", &out.x, &out.y, &out.z) == 3;
}

struct Reaction {
    bool active = false;
    double start = 0, view = -1, seen = -1, can = -1, tracked = -1, fired = -1;
    int shots = 0;
} g_reaction;

struct Trigger {
    bool active = false, released = false;
    double start = 0;
    float base = 0, peak = 0;  // where the player looked, and the highest the kick took it
    int rounds = 0;
} g_trigger;

struct Use {
    bool active = false, released = false;
    double start = 0;
} g_use;

// The player fires for a moment, hands off the mouse: how far does the view climb?
// The player's weapon near a wall. "facewall dist=X" puts the camera X cm from a wall,
// looking straight at it; "lowready" says what the weapon's distances are and whether it is
// lowered.
bool LowReady(SDK::UWorld* world, Roster& roster, const Command& c) {
    Agent* player = Player(roster);
    SDK::APlayerController* pc = Controller(world);
    if (!player || !pc || !game::IsAlive(pc->PlayerCameraManager)) return Reply(c, "fail", "no player"), true;
    auto* who = static_cast<SDK::APlayerCharacter*>(player->actor);
    const neoai::Vec3 eye = game::ToCore(pc->PlayerCameraManager->GetCameraLocation());
    if (c.verb == "facewall") {
        const neoai::Vec3 body = game::Location(who);
        const float want = c.Number("dist", 200);
        for (int turn = 0; turn < 72; ++turn) {
            const float yaw = turn * 5 * kRadians;
            const neoai::Vec3 dir{std::cos(yaw), std::sin(yaw), 0};
            SDK::FHitResult hit{};
            const neoai::Vec3 reach{eye.x + dir.x * 1500, eye.y + dir.y * 1500, eye.z};
            if (!game::LineHit(world, eye, reach, who, nullptr, hit) || hit.Distance < want + 30) continue;
            // A wall met head on.
            if (hit.ImpactNormal.X * dir.x + hit.ImpactNormal.Y * dir.y > -0.98) continue;
            const float ahead = (eye.x - body.x) * dir.x + (eye.y - body.y) * dir.y;
            const float along = hit.Distance - want - ahead;
            const neoai::Vec3 to{body.x + dir.x * along, body.y + dir.y * along, body.z};
            SDK::FRotator view{};
            view.Yaw = yaw / kRadians;
            who->K2_SetActorRotation(view, true);
            pc->SetControlRotation(view);
            who->K2_SetActorLocation(game::ToGame(to), false, nullptr, true);
            return Reply(c, "ok", "dist=%.0f yaw=%.0f", want, view.Yaw), true;
        }
        return Reply(c, "fail", "no wall to face"), true;
    }
    SDK::ABaseMagazineWeapon* weapon = who->GetEquippedWeapon();
    if (!game::IsAlive(weapon)) return Reply(c, "fail", "no weapon"), true;
    const float yaw = static_cast<float>(pc->GetControlRotation().Yaw) * kRadians;
    SDK::FHitResult hit{};
    const neoai::Vec3 reach{eye.x + std::cos(yaw) * 3000, eye.y + std::sin(yaw) * 3000, eye.z};
    const float wall = game::LineHit(world, eye, reach, who, nullptr, hit) ? hit.Distance : -1.0f;
    Reply(c, "ok", "weapon=%s wall=%.0f range=%.1f pushback=%.1f offset=%.1f down=%d up=%d",
          game::ClassName(weapon).c_str(), wall, weapon->GetLowReadyRange(), weapon->GetPushbackRange(),
          weapon->LowReadyRangeOffset, static_cast<int>(who->bLowReadyPointDown), static_cast<int>(who->bLowReadyPointUp));
    return true;
}

bool Pull(SDK::UWorld* world, Roster& roster, const Command& c) {
    Agent* player = Player(roster);
    SDK::APlayerController* pc = Controller(world);
    SDK::ABaseMagazineWeapon* weapon = player ? player->actor->GetEquippedWeapon() : nullptr;
    if (!player || !pc || !game::IsAlive(weapon) || weapon->MagIndex < 0 || weapon->MagIndex >= weapon->Magazines.Num()) {
        Reply(c, "fail", "no armed player");
        g_trigger = {};
        return true;
    }
    auto* who = static_cast<SDK::APlayerCharacter*>(player->actor);
    const double now = game::Time(world);
    const float pitch = SDK::UKismetMathLibrary::NormalizeAxis(static_cast<float>(pc->GetControlRotation().Pitch));
    const int ammo = weapon->Magazines[weapon->MagIndex].Ammo;
    if (!g_trigger.active) {
        g_trigger = {true, false, now, pitch, 0, ammo};
        // As the game's own: a round fired in here still passes through the mod's hooks.
        AsTheGame([](void* context) { static_cast<SDK::APlayerCharacter*>(context)->PrimaryUse(); }, who);
        return false;
    }
    const double since = now - g_trigger.start;
    if (!g_trigger.released && since >= c.Number("secs", 0.05f)) {
        AsTheGame([](void* context) { static_cast<SDK::APlayerCharacter*>(context)->EndPrimaryUse(); }, who);
        g_trigger.released = true;
    }
    g_trigger.peak = std::max(g_trigger.peak, pitch - g_trigger.base);
    if (since < c.Number("secs", 0.05f) + 0.6) return false;
    Reply(c, "ok", "climb=%.3f rounds=%d weapon=%s", g_trigger.peak, g_trigger.rounds - ammo,
          game::ClassName(weapon).c_str());
    g_trigger = {};
    return true;
}

// Takes the zipcuffs out, and holds the use button, as the player does: "use secs=" holds it
// that long. True when the command is finished.
bool HoldUse(SDK::UWorld* world, Roster& roster, const Command& c) {
    Agent* player = Player(roster);
    if (!player) {
        Reply(c, "fail", "no player");
        g_use = {};
        return true;
    }
    auto* who = static_cast<SDK::APlayerCharacter*>(player->actor);
    const double now = game::Time(world);
    if (!g_use.active) {
        g_use = {true, false, now};
        AsTheGame([](void* context) { static_cast<SDK::APlayerCharacter*>(context)->PrimaryUse(); }, who);
        return false;
    }
    const float secs = c.Number("secs", 0.1f);
    if (!g_use.released && now - g_use.start >= secs) {
        AsTheGame([](void* context) { static_cast<SDK::APlayerCharacter*>(context)->EndPrimaryUse(); }, who);
        g_use.released = true;
    }
    if (now - g_use.start < secs + 0.5) return false;
    const SDK::UObject* held = who->GetEquippedItem();
    Reply(c, "ok", "held=%s", game::IsAlive(held) ? game::ClassName(held).c_str() : "-");
    g_use = {};
    return true;
}

// Turns `who` to `target` and times what follows. True when the command is finished.
bool React(SDK::UWorld* world, Roster& roster, const Command& c) {
    Agent* who = Named(roster, c.Text("who"));
    Agent* target = Named(roster, c.Text("target", "player"));
    SDK::ACyberneticController* brain = who ? BrainOf(*who) : nullptr;
    if (!who || !target || !brain || !game::IsAlive(brain->TargetingComponent)) {
        Reply(c, "fail", "no such pair");
        g_reaction = {};
        return true;
    }
    const double now = game::Time(world);
    if (!g_reaction.active) {
        g_reaction = {};
        g_reaction.active = true;
        g_reaction.start = now;
        g_reaction.shots = who->fired;
        neoai::Vec3 at;
        if (ReadPoint(c, "at", at)) {  // the target walks on: the clock starts as they appear
            StopMoving(target->actor);
            target->actor->K2_SetActorLocation(game::ToGame(at), false, nullptr, true);
            Face(who->actor, at, 0);
        } else {
            Face(who->actor, target->location, 0);
        }
        return false;
    }
    const double since = now - g_reaction.start;
    auto* targeting = brain->TargetingComponent;
    auto& seen = targeting->CharactersSeen;
    for (int i = 0; i < seen.NumAllocated(); ++i) {
        if (seen.IsValidIndex(i) && seen[i].First == target->actor && g_reaction.view < 0) g_reaction.view = since;
    }
    const auto sight = who->sights.find(target->id);
    if (g_reaction.seen < 0 && sight != who->sights.end() && sight->second.last > g_reaction.start) {
        g_reaction.seen = since;
    }
    if (g_reaction.can < 0 && targeting->CanCharacterBeSeen(target->actor)) g_reaction.can = since;
    if (g_reaction.tracked < 0 && targeting->TrackedTarget == target->actor) g_reaction.tracked = since;
    if (g_reaction.fired < 0 && who->fired > g_reaction.shots) g_reaction.fired = since;
    if (g_reaction.fired >= 0 || since > c.Number("timeout", 6.0f)) {
        Reply(c, "ok", "view=%.3f seen=%.3f can=%.3f tracked=%.3f fired=%.3f down=%d compliant=%d", g_reaction.view,
              g_reaction.seen, g_reaction.can, g_reaction.tracked, g_reaction.fired, who->down, who->compliant);
        g_reaction = {};
        return true;
    }
    return false;
}

// Puts `who` on a nav point that `from` cannot see, `min`..`max` cm from them.
void HideFrom(SDK::UWorld* world, Roster& roster, const Command& c) {
    Agent* who = Named(roster, c.Text("who", "player"));
    Agent* from = Named(roster, c.Text("from"));
    if (!who || !from) {
        Reply(c, "fail", "no such pair");
        return;
    }
    neoai::Vec3 to, clear;
    const bool apart = ReadPoint(c, "apartfrom", clear);
    if (MoveOutOfSight(world, roster, *who, *from, c.Number("min", 300.0f), c.Number("max", 1500.0f), &to,
                       apart ? &clear : nullptr, c.Number("far", 800.0f))) {
        Reply(c, "ok", "pos=%.0f,%.0f,%.0f dist=%.0f", to.x, to.y, to.z, game::Distance(to, from->location));
    } else {
        Reply(c, "fail", "no hidden spot among %zu points", g_points.size());
    }
}

// Open in all directions out to `radius` at knee, waist and head height, on a floor.
bool OpenAt(SDK::UWorld* world, const neoai::Vec3& floor, float radius, SDK::AActor* a, SDK::AActor* b) {
    for (int i = 0; i < 16; ++i) {
        const float yaw = static_cast<float>(i) * 22.5f * kRadians;
        const float x = std::cos(yaw), y = std::sin(yaw);
        for (const float up : {45.0f, 95.0f, 150.0f}) {
            if (!game::ClearLine(world, {floor.x, floor.y, floor.z + up},
                                 {floor.x + x * radius, floor.y + y * radius, floor.z + up}, a, b)) {
                return false;
            }
        }
        for (const float out : {radius * 0.5f, radius * 0.85f}) {
            const neoai::Vec3 top{floor.x + x * out, floor.y + y * out, floor.z + 60};
            SDK::FHitResult hit{};
            if (!game::LineHit(world, top, {top.x, top.y, floor.z - 40}, a, b, hit)) return false;
            if (std::fabs(static_cast<float>(hit.ImpactPoint.Z) - floor.z) > 25.0f) return false;
        }
    }
    return true;
}

// Finds the arena, a few spots a frame. True when the command is finished.
bool FindArena(SDK::UWorld* world, Roster& roster, const Command& c) {
    if (!g_arena.searching) {
        if (g_points.size() < 100) SampleNavigation(world, roster, 600, 7000.0f);
        g_arena = {};
        g_arena.searching = true;
        g_arena.radius = c.Number("radius", 350.0f);
    }
    Agent* player = Player(roster);
    SDK::AActor* me = player ? player->actor : nullptr;
    for (int tried = 0; tried < 6 && g_arena.next < g_points.size(); ++tried) {
        const neoai::Vec3 p = g_points[g_arena.next++];
        if (!OpenAt(world, p, g_arena.radius, me, nullptr)) continue;
        g_arena.found = true;
        g_arena.searching = false;
        g_arena.floor = p;
        g_arena.yaw = c.Number("yaw", 0.0f);
        Reply(c, "ok", "pos=%.0f,%.0f,%.0f tried=%zu", p.x, p.y, p.z, g_arena.next);
        return true;
    }
    if (g_arena.next >= g_points.size()) {
        g_arena.searching = false;
        Reply(c, "fail", "no open spot of %.0f cm among %zu points", g_arena.radius, g_points.size());
        return true;
    }
    return false;
}

void StopMontages(SDK::AReadyOrNotCharacter* actor) {
    if (!game::IsAlive(actor->Mesh)) return;
    SDK::UAnimInstance* anim = actor->Mesh->GetAnimInstance();
    if (game::IsAlive(anim)) anim->Montage_Stop(0.0f, nullptr);
}

// Where a staged swing puts the two: the attacker on the arena's middle, the target `dist`
// away `bearing` degrees right of where the attacker faces, facing back (`turn` off).
void PlaceSwing(Roster& roster, const Command& c, Agent& who, Agent& target, double lead) {
    const float yaw = g_arena.yaw + c.Number("face", 0);
    const float toTarget = (yaw + c.Number("bearing", 0)) * kRadians;
    const float dist = c.Number("dist", 100);
    const neoai::Vec3 from{g_arena.floor.x, g_arena.floor.y, g_arena.floor.z + kHalfHeight + 2};
    neoai::Vec3 to{from.x + std::cos(toTarget) * dist, from.y + std::sin(toTarget) * dist, from.z};

    Held& mine = g_held[KeyOf(who)];
    mine = {};
    mine.hold = c.Number("free", 0) <= 0;
    mine.crouch = c.Number("acrouch", 0) > 0;
    mine.crouchSet = true;
    mine.focus = KeyOf(target);
    Held& theirs = g_held[KeyOf(target)];
    theirs = {};
    theirs.hold = true;
    theirs.crouch = c.Number("tcrouch", 0) > 0;
    theirs.crouchSet = true;

    // Walking: angle from the line attacker->target, 0 away, 90 to the attacker's right.
    const auto walking = [&](Held& held, const char* speedKey, const char* angleKey, neoai::Vec3& place) {
        const float speed = c.Number(speedKey, 0);
        if (speed <= 0) return;
        const float heading = toTarget + c.Number(angleKey, 0) * kRadians;
        held.walk = true;
        held.walkX = std::cos(heading) * speed;
        held.walkY = std::sin(heading) * speed;
        place.x -= held.walkX * static_cast<float>(lead);
        place.y -= held.walkY * static_cast<float>(lead);
    };
    neoai::Vec3 start = from;
    walking(theirs, "speed", "angle", to);
    walking(mine, "aspeed", "aangle", start);

    g_swing.from = start;
    g_swing.to = to;
    g_swing.still = !mine.walk && !theirs.walk;
    StopMoving(who.actor);
    StopMontages(who.actor);
    who.actor->ResetHealth();  // a blow struck at close range costs its owner health
    who.actor->K2_SetActorLocation(game::ToGame(start), false, nullptr, true);
    target.actor->K2_SetActorLocation(game::ToGame(to), false, nullptr, true);
    Face(who.actor, {start.x + std::cos(yaw * kRadians) * 100, start.y + std::sin(yaw * kRadians) * 100, start.z}, 0);
    Face(target.actor, start, 0, c.Number("turn", 0));
    if (game::IsAlive(target.actor->CharacterMovement)) {
        target.actor->CharacterMovement->Velocity.X = theirs.walkX;
        target.actor->CharacterMovement->Velocity.Y = theirs.walkY;
    }
    // Someone else standing in the way, `at` of the distance along.
    if (Agent* blocker = Named(roster, c.Text("blocker")); blocker && blocker != &who && blocker != &target) {
        const float at = c.Number("at", 0.5f);
        Held& between = g_held[KeyOf(*blocker)];
        between = {};
        between.hold = true;
        StopMoving(blocker->actor);
        blocker->actor->ResetHealth();  // or the blows it stops kill it
        blocker->actor->K2_SetActorLocation(
            game::ToGame({start.x + (to.x - start.x) * at, start.y + (to.y - start.y) * at, start.z}), false,
            nullptr, true);
    }
}

// `swing who= target= dist= [bearing= face= turn= speed= angle= aspeed= aangle= lead=
// acrouch= tcrouch= free= force= blocker= at=]`: places the two in the arena, lets whoever walks get
// going and then calls the game's own swing. True when the command is finished.
bool Swing(SDK::UWorld* world, Roster& roster, const Command& c) {
    Agent* who = Named(roster, c.Text("who"));
    Agent* target = Named(roster, c.Text("target", "player"));
    if (!who || !target || !who->ai || !g_arena.found || !MeleeHooked()) {
        Reply(c, "fail", !MeleeHooked() ? "melee not hooked" : !g_arena.found ? "no arena" : "no such pair");
        g_swing = {};
        return true;
    }
    const double now = game::Time(world);
    const double lead = c.Number("lead", 0.3f);
    if (!g_swing.active) {
        g_swing.active = true;
        g_swing.at = now + lead;
        PlaceSwing(roster, c, *who, *target, lead);
        return false;
    }
    if (now < g_swing.at) return false;
    const PendingSwing placed = g_swing;
    g_swing = {};

    StopMontages(who->actor);  // nothing of the game's own may stand in the way
    if (placed.still) {  // a blow from the swing before may have pushed one of them since
        who->actor->K2_SetActorLocation(game::ToGame(placed.from), false, nullptr, true);
        target->actor->K2_SetActorLocation(game::ToGame(placed.to), false, nullptr, true);
        if (game::IsAlive(target->actor->CharacterMovement)) {
            target->actor->CharacterMovement->Velocity.X = target->actor->CharacterMovement->Velocity.Y = 0;
        }
    }
    Held& mine = g_held[KeyOf(*who)];
    if (mine.hold) {  // the AI may have turned in the meantime
        const float yaw = (g_arena.yaw + c.Number("face", 0)) * kRadians;
        const neoai::Vec3 at = game::Location(who->actor);
        Face(who->actor, {at.x + std::cos(yaw) * 100, at.y + std::sin(yaw) * 100, at.z}, 0);
    }
    // The attacker turns after whom it has its eye on; in play that is whom it swings at, and
    // it has been watching them: eyes on the target, wherever the body was left pointing.
    SDK::AController* mind = ControllerOf(who->actor);
    if (game::IsAlive(mind) && game::IsA(mind, SDK::AAIController::StaticClass())) {
        static_cast<SDK::AAIController*>(mind)->K2_SetFocus(target->actor);
        const neoai::Vec3 eye = game::Location(who->actor), at = game::Location(target->actor);
        SDK::FRotator view{};
        view.Yaw = std::atan2(at.y - eye.y, at.x - eye.x) / kRadians;
        mind->SetControlRotation(view);
    }
    struct Call {
        SDK::AReadyOrNotCharacter* who;
        SDK::AReadyOrNotCharacter* target;
    } call{who->actor, target->actor};
    const std::string tag = c.seq + ":" + c.Text("label");
    melee::Stage(tag, c.Number("force", 1) > 0);
    AsTheGame(
        [](void* context) {
            auto* s = static_cast<Call*>(context);
            CallMelee(s->who, s->target);
        },
        &call);
    const neoai::Vec3 a = game::Location(who->actor), b = game::Location(target->actor);
    Reply(c, "ok", "tag=%s dist=%.0f canmelee=%d", tag.c_str(), std::hypot(a.x - b.x, a.y - b.y),
          static_cast<int>(who->actor->CanMelee()));
    return true;
}

// `probe who= target=`: what the game's sweep would meet if the attacker stood shifted
// sideways by each of a row of offsets: the target's width as the sweep sees it.
void Probe(SDK::UWorld* world, Roster& roster, const Command& c) {
    Agent* who = Named(roster, c.Text("who"));
    Agent* target = Named(roster, c.Text("target", "player"));
    if (!who || !target) {
        Reply(c, "fail", "no such pair");
        return;
    }
    const neoai::Vec3 at = game::Location(who->actor);
    const neoai::Vec3 to = game::Location(target->actor);
    const float yaw = std::atan2(to.y - at.y, to.x - at.x);
    const neoai::Vec3 forward{std::cos(yaw), std::sin(yaw), 0}, right{-std::sin(yaw), std::cos(yaw), 0};
    const float step = c.Number("step", 4), wide = c.Number("wide", 72);
    std::string out;
    for (float offset = -wide; offset <= wide + 0.1f; offset += step) {
        const neoai::Vec3 from{at.x + right.x * offset, at.y + right.y * offset, at.z};
        const neoai::Vec3 end{from.x + forward.x * 150, from.y + forward.y * 150, from.z};
        SDK::FHitResult hit{};
        char one[64];
        int struck = 0;
        float depth = -1;
        if (game::SphereHit(world, from, end, 10.0f, who->actor, nullptr, hit)) {
            SDK::UPrimitiveComponent* component = hit.Component.Get();
            SDK::AActor* owner = game::IsAlive(component) ? component->GetOwner() : nullptr;
            struck = owner == target->actor ? 1 : 2;
            depth = hit.Distance;
        }
        std::snprintf(one, sizeof one, "%s%.0f:%d:%.0f", out.empty() ? "" : ";", offset, struck, depth);
        out += one;
    }
    static const SDK::FName hips = game::MakeName(L"pelvis");
    float behind = 0, aside = 0;  // the body's middle from the character's place, as the sweep goes
    if (game::IsAlive(target->actor->Mesh)) {
        const neoai::Vec3 bone = game::ToCore(target->actor->Mesh->GetSocketLocation(hips));
        behind = (bone.x - to.x) * forward.x + (bone.y - to.y) * forward.y;
        aside = (bone.x - to.x) * right.x + (bone.y - to.y) * right.y;
    }
    Reply(c, "ok", "dist=%.0f dz=%.0f body=%.0f,%.0f probe=%s", std::hypot(to.x - at.x, to.y - at.y), to.z - at.z,
          behind, aside, out.c_str());
}

std::vector<SDK::ADoor*> Doors(SDK::UWorld* world) {
    SDK::TArray<SDK::AActor*> found;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::ADoor::StaticClass(), &found);
    std::vector<SDK::ADoor*> doors;
    for (int i = 0; i < found.Num(); ++i) {
        if (game::IsAlive(found[i])) doors.push_back(static_cast<SDK::ADoor*>(found[i]));
    }
    return doors;
}

// A point given as pos= x,y,z, or else where someone named by `key` is.
bool ReadTarget(Roster& roster, const Command& c, const char* key, neoai::Vec3& out) {
    if (ReadPoint(c, key, out)) return true;
    const Agent* at = Named(roster, c.Text(key));
    if (at) out = at->location;
    return at != nullptr;
}

SDK::ADoor* DoorById(SDK::UWorld* world, int id) {
    for (SDK::ADoor* door : Doors(world)) {
        if (door->Index == id) return door;
    }
    return nullptr;
}

// Where a character put at `at` would stand, on the floor an AI walks. False: there is none
// within a step of it.
bool SnapToFloor(SDK::UWorld* world, neoai::Vec3& at) {
    SDK::FVector projected{};
    SDK::FVector extent{};
    extent.X = 60, extent.Y = 60, extent.Z = 150;
    if (!SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(world, game::ToGame(at), &projected, nullptr, {},
                                                              extent)) {
        return false;
    }
    at = game::ToCore(projected);
    at.z += kHalfHeight + 2;
    return true;
}

// The verbs of the suspect tactics' tests and probes. False: not one.
bool Tactical(SDK::UWorld* world, Roster& roster, const Command& c) {
    const double now = game::Time(world);
    if (c.verb == "squads") {
        SDK::TArray<SDK::AActor*> found;
        SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::ASquadManager::StaticClass(), &found);
        for (int i = 0; i < found.Num(); ++i) {
            const auto* squad = static_cast<const SDK::ASquadManager*>(found[i]);
            if (!game::IsAlive(squad)) continue;
            std::string members, activities;
            for (int m = 0; m < std::min(squad->SquadMembers.Num(), 16); ++m) {
                const Agent* member = roster.Find(squad->SquadMembers[m]);
                if (member) members += std::to_string(member->index) + ":" + member->archetype + ",";
            }
            for (int a = 0; a < std::min(squad->SquadActivities.Num(), 16); ++a) {
                const SDK::UObject* activity = squad->SquadActivities[a];
                if (game::IsAlive(activity)) activities += game::ClassName(activity) + ",";
            }
            const SDK::UObject* rules = squad->SquadActionRules;
            const SDK::UObject* active = squad->ActiveSquadActivity;
            Reply(c, "item", "squad=%s rules=%s members=%s activities=%s active=%s",
                  squad->SquadName.ToString().c_str(), game::IsAlive(rules) ? game::Name(rules).c_str() : "-",
                  members.c_str(), activities.c_str(), game::IsAlive(active) ? game::ClassName(active).c_str() : "-");
        }
        Reply(c, "ok", "squads=%d", found.Num());
        return true;
    }
    if (c.verb == "vip") {  // mode= status, make who=, escort who=, leave, hunt
        const std::string mode = c.Text("mode", "status");
        Agent* who = Named(roster, c.Text("who", ""));
        Agent* player = Player(roster);
        if (mode == "make") {
            const bool made = who && vip::Designate(*who);
            return Reply(c, made ? "ok" : "fail", "vip=%d", made ? 1 : 0), true;
        }
        if (mode == "escort" || mode == "leave") {
            if (!player || (mode == "escort" && !(who && who->ai))) return Reply(c, "fail", "nobody to take"), true;
            auto* you = static_cast<SDK::APlayerCharacter*>(player->actor);
            if (mode == "escort") you->Server_Escort(static_cast<SDK::ACyberneticCharacter*>(who->actor));
            else you->Server_CancelEscort();
            return Reply(c, "ok", "asked"), true;
        }
        if (mode == "objectives") return Reply(c, "ok", "%s", mission::Status(world).c_str()), true;
        if (mode == "hunt") {
            const bool begun = hunt::Force(roster, now);
            return Reply(c, begun ? "ok" : "fail", "%s", hunt::Status().c_str()), true;
        }
        int here = 0, safe = 0, lost = 0, escorted = 0;
        for (const vip::Vip& vip : vip::All()) {
            here += vip.fate == vip::Fate::Here;
            safe += vip.fate == vip::Fate::Safe;
            lost += vip.fate == vip::Fate::Lost;
            escorted += vip.escorted;
            Reply(c, "item", "id=%d stock=%d fate=%d taken=%d", vip.index, vip.stock ? 1 : 0,
                  static_cast<int>(vip.fate), vip.taken);
        }
        return Reply(c, "ok", "here=%d safe=%d lost=%d escorted=%d %s", here, safe, lost, escorted,
                     hunt::Status().c_str()),
               true;
    }
    if (c.verb == "part") {  // the part faults when next run: shows that only it goes off
        const std::string name = c.Text("name", "tactics");
        for (int i = 0; i < parts::kParts; ++i) {
            const auto part = static_cast<parts::Part>(i);
            if (name != parts::Name(part)) continue;
            if (c.Number("fault", 0) > 0) parts::FaultNext(part);
            return Reply(c, "ok", "on=%d", parts::On(part) ? 1 : 0), true;
        }
        return Reply(c, "fail", "no such part"), true;
    }
    if (c.verb == "rooms") {
        Agent* who = Named(roster, c.Text("who", "player"));
        if (!who) return Reply(c, "fail", "no such character"), true;
        const rooms::Building& building = rooms::Get(world);
        const int mine = rooms::RoomOf(world, who->location);
        // Where a character put at `at` would stand.
        const auto standing = [&](neoai::Vec3 at) {
            SDK::FVector projected{};
            SDK::FVector extent{};
            extent.X = 100, extent.Y = 100, extent.Z = 200;
            if (!SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(world, game::ToGame(at), &projected, nullptr, {},
                                                                      extent)) {
                return at;
            }
            neoai::Vec3 floor = game::ToCore(projected);
            floor.z += kHalfHeight + 2;
            return floor;
        };
        for (std::size_t i = 0; i < building.ways.size(); ++i) {
            const neoai::Portal& portal = building.portals[i];
            if (portal.a != mine && portal.b != mine && c.Number("all", 0) <= 0) continue;
            const rooms::Way& way = building.ways[i];
            const neoai::Vec3 a = standing(rooms::SideOf(building, static_cast<int>(i), portal.a, 150));
            const neoai::Vec3 b = standing(rooms::SideOf(building, static_cast<int>(i), portal.b, 150));
            const bool door = way.door && game::IsAlive(way.door, way.doorIndex);
            // With all=1 every way, its a= and b= sides telling which room is which.
            const auto named = [&](int room) {
                std::string name = room >= 0 && static_cast<std::size_t>(room) < building.names.size()
                                       ? building.names[static_cast<std::size_t>(room)] : "-";
                for (char& letter : name) {
                    if (letter == ' ' || letter == ',') letter = '_';
                }
                return name.empty() ? std::string("-") : name;
            };
            Reply(c, "item", "way=%zu door=%d open=%d rooms=%d,%d mid=%.0f,%.0f,%.0f mine=%.0f,%.0f,%.0f "
                  "beyond=%.0f,%.0f,%.0f a=%.0f,%.0f,%.0f b=%.0f,%.0f,%.0f names=%s,%s",
                  i, door ? way.doorIndex : -1, door && way.door->IsOpen() ? 1 : 0, portal.a, portal.b, way.middle.x,
                  way.middle.y, way.middle.z, (portal.a == mine ? a : b).x, (portal.a == mine ? a : b).y,
                  (portal.a == mine ? a : b).z, (portal.a == mine ? b : a).x, (portal.a == mine ? b : a).y,
                  (portal.a == mine ? b : a).z, a.x, a.y, a.z, b.x, b.y, b.z, named(portal.a).c_str(),
                  named(portal.b).c_str());
        }
        Reply(c, "ok", "rooms=%zu ways=%zu mine=%d", building.points.size(), building.ways.size(), mine);
        return true;
    }
    const bool known = c.verb == "cover" || c.verb == "give" || c.verb == "doing" || c.verb == "throwat" ||
                       c.verb == "firethrough" || c.verb == "activity" || c.verb == "exitpath" || c.verb == "actions";
    if (!known) return false;
    Agent* who = Named(roster, c.Text("who", "player"));
    if (!who) return Reply(c, "fail", "no such character"), true;

    if (c.verb == "cover") {
        // What a round from their muzzle would get through on the way to at=.
        neoai::Vec3 to;
        auto* weapon = who->actor->GetEquippedWeapon();
        if (!ReadTarget(roster, c, "at", to) || !game::IsAlive(weapon) || !game::IsAlive(weapon->BulletSpawn)) {
            return Reply(c, "fail", "need an armed who= and at="), true;
        }
        const neoai::Vec3 from = game::ToCore(weapon->BulletSpawn->K2_GetComponentLocation());
        const cover::Ammo ammo = cover::AmmoOf(weapon);
        const cover::Probe probe = cover::Measure(world, roster, from, to, ammo.level);
        const float factor = neoai::CoverFactor(ammo.distance, probe.path);
        for (std::size_t i = 0; i < probe.solids.size(); ++i) {
            const neoai::Solid& solid = probe.solids[i];
            Reply(c, "item", "name=%s cm=%.1f densityIn=%.2f densityOut=%.2f armour=%d penetrable=%d",
                  probe.names[i].c_str(), solid.thicknessCm, solid.densityIn, solid.densityOut, solid.armourLevel,
                  static_cast<int>(solid.penetrable));
        }
        Reply(c, "ok", "solids=%zu depth=%.1f stopped=%d factor=%.3f damage=%.1f capped=%.1f uncapped=%.1f "
              "ammoDistance=%.0f ammoLevel=%d dist=%.0f traces=%d",
              probe.solids.size(), probe.path.depth, static_cast<int>(probe.path.stopped), factor, ammo.damage,
              neoai::CoverDamage(ammo.damage, factor, true), neoai::CoverDamage(ammo.damage, factor, false),
              ammo.distance, ammo.level, game::Distance(from, to), probe.traces);
    } else if (c.verb == "give") {
        // Into their kit without taking it in hand: a grenade or a launcher.
        std::string why;
        const std::string item = c.Text("item", "Grenade_Flashbang_V2");
        SDK::AActor* actor = kit::SpawnItem(world, who->actor, c.Text("folder", "revised"), item, why);
        if (!actor || !game::IsAlive(who->actor->InventoryComp)) {
            return Reply(c, "fail", "%s", why.empty() ? "no inventory" : why.c_str()), true;
        }
        auto* given = static_cast<SDK::ABaseItem*>(actor);
        who->actor->InventoryComp->AddInventoryItem(given);
        if (game::IsA(given, SDK::ABaseMagazineWeapon::StaticClass())) {
            kit::Refill(static_cast<SDK::ABaseMagazineWeapon*>(actor));
        }
        Reply(c, "ok", "given=%s", game::ClassName(actor).c_str());
    } else if (c.verb == "actions") {
        // The game's decision system's own actions for them: the flags each keeps and the gait
        // it asks for. abort=1 asks each of them to give way.
        SDK::ACyberneticController* brain = BrainOf(*who);
        if (!brain) return Reply(c, "fail", "no controller"), true;
        const bool abort = c.Number("abort", 0) != 0;
        struct Ask {
            SDK::UAIAction* action;
            bool abort;
            SDK::FName style;
        };
        int count = 0;
        for (int i = 0; i < std::min(brain->CustomActions.Num(), 64); ++i) {
            SDK::UAIAction* action = brain->CustomActions[i];
            if (!game::IsAlive(action)) continue;
            Ask ask{action, abort, {}};
            AsTheGame(
                [](void* context) {
                    auto* a = static_cast<Ask*>(context);
                    a->style = a->action->GetMoveStyleOverride();
                    if (a->abort) a->action->AbortAction();
                },
                &ask);
            std::uint8_t flags = 0;
            std::memcpy(&flags, reinterpret_cast<const std::uint8_t*>(action) + 0x48, sizeof flags);
            Reply(c, "item", "name=%s flags=%02x style=%s", game::ClassName(action).c_str(), flags,
                  ask.style.ToString().c_str());
            ++count;
        }
        Reply(c, "ok", "actions=%d", count);
    } else if (c.verb == "doing") {
        // What the game has them at, for the probes.
        SDK::ACyberneticController* brain = BrainOf(*who);
        const SDK::UObject* activity = brain ? brain->CurrentActivity : nullptr;
        const SDK::UObject* combat = brain ? static_cast<const SDK::UObject*>(brain->CombatActivity) : nullptr;
        const SDK::UObject* move = game::IsAlive(combat) ? static_cast<const SDK::UBaseCombatActivity*>(combat)->CombatMoveActivity
                                                         : nullptr;
        const SDK::UObject* montage = who->actor->GetCurrentMontage();
        const SDK::UObject* held = who->actor->GetEquippedItem();
        // Where the walk under way ends, - when they are standing.
        char dest[64] = "-";
        if (brain && brain->GetMoveStatus() == SDK::EPathFollowingStatus::Moving) {
            if (auto* path = brain->GetPathFollowingComponent(); game::IsAlive(path)) {
                const neoai::Vec3 to = game::ToCore(path->GetPathDestination());
                std::snprintf(dest, sizeof dest, "%.0f,%.0f,%.0f", to.x, to.y, to.z);
            }
        }
        // Of a surrender: given up, its animation finished, and the seconds it has lasted (the
        // shipping code keeps them after the flags).
        float surrenderedFor = 0;
        std::memcpy(&surrenderedFor, reinterpret_cast<const std::uint8_t*>(who->actor) + 0x1228, sizeof surrenderedFor);
        // The walk itself: the path follower's state, how the body is moving, and where the
        // activity is bound (its state and location, as the shipping code keeps them).
        char walk[180] = "move=- mode=- max=- acts=- goal=-";
        if (brain) {
            auto* movement = who->actor->CharacterMovement;
            std::uint8_t state = 0, flags = 0, more = 0;
            float wait = 0;
            SDK::FVector goal{};
            if (game::IsAlive(activity)) {
                const auto* bytes = reinterpret_cast<const std::uint8_t*>(activity);
                std::memcpy(&wait, bytes + 0xa8, sizeof wait);
                std::memcpy(&flags, bytes + 0xe8, sizeof flags);
                std::memcpy(&more, bytes + 0xe9, sizeof more);
                std::memcpy(&state, bytes + 0x1dc, sizeof state);
                std::memcpy(&goal, bytes + 0x130, sizeof goal);
            }
            const neoai::Vec3 to = game::ToCore(goal);
            std::snprintf(walk, sizeof walk,
                          "move=%d mode=%d max=%.0f acts=%d goal=%.0f,%.0f,%.0f wait=%.1f flags=%02x%02x lock=%d",
                          static_cast<int>(brain->GetMoveStatus()),
                          game::IsAlive(movement) ? static_cast<int>(movement->MovementMode) : -1,
                          game::IsAlive(movement) ? movement->MaxWalkSpeed : 0.0f, static_cast<int>(state), to.x, to.y,
                          to.z, wait, flags, more, static_cast<int>(who->actor->bMovementLocked));
        }
        Reply(c, "ok", "activity=%s aware=%d queued=%d combatMove=%s montage=%s held=%s stunned=%d flashStun=%d "
              "blinded=%d health=%.2f fired=%d pos=%.0f,%.0f,%.0f dest=%s surr=%d complete=%d for=%.1f %s",
              game::IsAlive(activity) ? game::ClassName(activity).c_str() : "-",
              brain ? static_cast<int>(brain->GetAwarenessState()) : -1,
              brain ? brain->ActivityQueue.Num() : 0, game::IsAlive(move) ? game::ClassName(move).c_str() : "-",
              game::IsAlive(montage) ? game::Name(montage).c_str() : "-",
              game::IsAlive(held) ? game::ClassName(held).c_str() : "-", static_cast<int>(who->actor->IsStunned()),
              static_cast<int>(who->actor->IsStunnedWith(SDK::EStunType::ST_Flash)), static_cast<int>(who->Blinded()),
              who->health, who->fired, who->location.x, who->location.y, who->location.z, dest,
              static_cast<int>(who->actor->bSurrendered), static_cast<int>(who->actor->bSurrenderComplete),
              surrenderedFor, walk);
    } else if (c.verb == "exitpath") {
        // Where "Move To Exit" takes them from here, and the way the game finds to it, with its
        // own filter for that order and without.
        auto* manager = static_cast<SDK::USWATManager*>(
            SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(world, SDK::USWATManager::StaticClass()));
        if (!game::IsAlive(manager)) return Reply(c, "fail", "no squad manager"), true;
        // The point the exit activity walks to (the shipping code reads it from here).
        SDK::FVector goal{};
        std::memcpy(&goal, reinterpret_cast<const std::uint8_t*>(manager) + 0x40, sizeof goal);
        const neoai::Vec3 feet{who->location.x, who->location.y, who->location.z - 90};
        for (const bool exit : {true, false}) {
            SDK::UNavigationPath* path = SDK::UNavigationSystemV1::FindPathToLocationSynchronously(
                world, game::ToGame(feet), goal, who->actor,
                exit ? SDK::TSubclassOf<SDK::UNavigationQueryFilter>(SDK::UNavQuery_MoveToExit::StaticClass())
                     : SDK::TSubclassOf<SDK::UNavigationQueryFilter>{});
            if (!game::IsAlive(path)) {
                Reply(c, "item", "filter=%s none", exit ? "exit" : "plain");
                continue;
            }
            const int count = path->PathPoints.Num();
            const neoai::Vec3 end = count ? game::ToCore(path->PathPoints[count - 1]) : neoai::Vec3{};
            float length = 0;
            std::string way;
            for (int i = 0; i < count; ++i) {
                const neoai::Vec3 point = game::ToCore(path->PathPoints[i]);
                if (i) length += game::Distance(game::ToCore(path->PathPoints[i - 1]), point);
                char text[64];
                std::snprintf(text, sizeof text, "%s%.0f,%.0f,%.0f", i ? ";" : "", point.x, point.y, point.z);
                way += text;
            }
            Reply(c, "item", "filter=%s points=%d partial=%d length=%.0f end=%.0f,%.0f,%.0f path=%s",
                  exit ? "exit" : "plain", count, static_cast<int>(path->IsPartial()), length, end.x, end.y, end.z,
                  way.c_str());
        }
        const neoai::Vec3 to = game::ToCore(goal);
        auto* cybernetic = game::IsA(who->actor, SDK::ACyberneticCharacter::StaticClass())
                               ? static_cast<SDK::ACyberneticCharacter*>(who->actor)
                               : nullptr;
        Reply(c, "ok", "goal=%.0f,%.0f,%.0f tried=%d", to.x, to.y, to.z,
              cybernetic ? static_cast<int>(cybernetic->bTriedToMoveToExit) : -1);
    } else if (c.verb == "throwat" || c.verb == "firethrough") {
        neoai::Vec3 to;
        std::string why;
        if (!ReadTarget(roster, c, "at", to)) return Reply(c, "fail", "need at="), true;
        const bool done = c.verb == "throwat"
                              ? tactics::ForceThrow(world, *who, to, c.Text("with", "") == "launcher", now, why)
                              : tactics::ForceFire(world, *who, to, static_cast<int>(c.Number("rounds", 3)), now, why);
        Reply(c, done ? "ok" : "fail", "%s", done ? "started" : why.c_str());
    } else {
        // One of the game's activities handed to them as NeoAI would, to see what it does.
        const std::string kind = c.Text("kind", "move");
        SDK::ADoor* door = DoorById(world, static_cast<int>(c.Number("id", -1)));
        activities::Given given;
        if (kind == "move") {
            neoai::Vec3 to;
            if (!ReadTarget(roster, c, "pos", to)) return Reply(c, "fail", "need pos="), true;
            given = activities::MoveTo(world, *who, to);
        } else if (kind == "kick" && door) {
            given = activities::Kick(world, *who, door, who->location);
        } else if (kind == "flash" && door) {
            SDK::UClass* item = nullptr;
            SDK::TArray<SDK::AActor*> found;
            SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::ABaseGrenade::StaticClass(), &found);
            for (int i = 0; i < found.Num() && !item; ++i) {
                if (game::IsAlive(found[i]) && found[i]->GetOwner() == who->actor) item = found[i]->Class;
            }
            if (!item) return Reply(c, "fail", "they carry no grenade: give one first"), true;
            given = activities::ThrowThrough(world, *who, door, who->location, item);
        } else if ((kind == "shotgun" || kind == "charge") && door) {
            // With what they hold, or with item= spawned for them (a charge nobody carries).
            SDK::ABaseItem* item = who->actor->GetEquippedItem();
            const std::string wanted = c.Text("item");
            if (!wanted.empty()) {
                std::string why;
                SDK::AActor* made = kit::SpawnItem(world, who->actor, c.Text("folder", "revised"), wanted, why);
                if (!made || !game::IsAlive(who->actor->InventoryComp)) {
                    return Reply(c, "fail", "%s", why.empty() ? "no inventory" : why.c_str()), true;
                }
                item = static_cast<SDK::ABaseItem*>(made);
                who->actor->InventoryComp->AddInventoryItem(item);
            }
            given = activities::Breach(world, *who,
                                       kind == "shotgun" ? SDK::UShotgunDoorActivity::StaticClass()
                                                         : SDK::UC2DoorActivity::StaticClass(),
                                       door, who->location, item);
        } else {
            return Reply(c, "fail", "kind=move|kick|flash|shotgun|charge, all but move with id=<door>"), true;
        }
        Reply(c, given.Any() ? "ok" : "fail", "%s", given.Any() ? "given" : "the game would not take it");
    }
    return true;
}

// The player's own orders to one AI who has complied, as the command menu gives them
// (kind=exit, moveto with pos=, stop, turn). False: not one of those.
bool PersonalOrder(Roster& roster, const Command& c, const std::string& kind, const Agent* target) {
    if (kind != "exit" && kind != "moveto" && kind != "stop" && kind != "turn") return false;
    Agent* player = Player(roster);
    if (!player || !target || !target->ai) {
        Reply(c, "fail", "no player or target");
        return true;
    }
    struct Order {
        SDK::APlayerCharacter* from;
        SDK::ACyberneticCharacter* to;
        SDK::FVector at;
        const std::string* kind;
    } order{static_cast<SDK::APlayerCharacter*>(player->actor),
            static_cast<SDK::ACyberneticCharacter*>(target->actor), {}, &kind};
    neoai::Vec3 at = player->location;
    ReadPoint(c, "pos", at);
    order.at = game::ToGame(at);
    AsTheGame(
        [](void* context) {
            const auto& o = *static_cast<Order*>(context);
            if (*o.kind == "exit") o.from->Server_GiveAIMoveToExit(o.to);
            else if (*o.kind == "moveto") o.from->Server_GiveAIMoveTo(o.to, o.at);
            else if (*o.kind == "stop") o.from->Server_StopAIMoveTo(o.to);
            else o.from->Server_GiveAITurnAroundOrder(o.to);
        },
        &order);
    Reply(c, "ok", "ordered %s", kind.c_str());
    return true;
}

// The verbs that stage what a character hears, sees and is ordered to do. False: not one.
bool Situation(SDK::UWorld* world, Roster& roster, const Command& c, bool& finished) {
    finished = true;
    if (c.verb == "beliefs") {
        Beliefs(world, roster, c);
    } else if (c.verb == "tactics") {
        ReportTactics(world, roster, c);
    } else if (c.verb == "react") {
        finished = React(world, roster, c);
    } else if (c.verb == "hide") {
        HideFrom(world, roster, c);
    } else if (c.verb == "doors") {
        Agent* who = Named(roster, c.Text("near", "player"));
        const float range = c.Number("range", 3000.0f);
        const int only = static_cast<int>(c.Number("id", -1));
        int count = 0;
        for (SDK::ADoor* door : Doors(world)) {
            const neoai::Vec3 at = game::Location(door);
            const float distance = who ? game::Distance(at, who->location) : 0.0f;
            if (distance > range || (only >= 0 && door->Index != only)) continue;
            // pair: the other leaf of a double door.
            const SDK::ADoor* other = door->DriveSubDoor;
            Reply(c, "item", "id=%d dist=%.0f open=%d locked=%d broken=%d pair=%d pos=%.0f,%.0f,%.0f", door->Index,
                  distance, static_cast<int>(door->IsOpen()), static_cast<int>(door->IsLocked()),
                  static_cast<int>(door->IsDoorBroken()), game::IsAlive(other) ? other->Index : -1, at.x, at.y, at.z);
            ++count;
        }
        Reply(c, "ok", "doors=%d", count);
    } else if (c.verb == "door") {
        Agent* who = Named(roster, c.Text("who", "player"));
        const int id = static_cast<int>(c.Number("id", -1));
        const std::string action = c.Text("action", "kick");
        for (SDK::ADoor* door : Doors(world)) {
            if (door->Index != id || !who) continue;
            struct Breaking {
                SDK::ADoor* door;
                SDK::AReadyOrNotCharacter* by;
                const std::string* action;
            } breaking{door, who->actor, &action};
            AsTheGame(
                [](void* context) {
                    auto* b = static_cast<Breaking*>(context);
                    if (*b->action == "lock") b->door->SetLocked(true);
                    else if (*b->action == "forcelock") b->door->DebugForceLockedState(true);
                    else if (*b->action == "netlock") b->door->Multicast_SetLocked(true);
                    else if (*b->action == "unlock") b->door->SetLocked(false);
                    else if (*b->action == "open") b->door->OpenDoor(b->by, true, false, false);
                    else if (*b->action == "push") b->door->OpenDoor(b->by, false, true, false);  // as an AI does
                    else if (*b->action == "close") b->door->CloseDoor(b->by, true, false);
                    else if (*b->action == "kick") b->door->KickDoor(b->by, false, true);
                    else if (*b->action == "ram") b->door->RamDoor(b->by, true);
                    else if (*b->action == "oneway") b->door->bOneWay = !b->door->bOneWay;
                    else if (*b->action == "lock") b->door->LockDoor(false);
                    else if (*b->action == "unlock") b->door->UnlockDoor(false);
                    else if (*b->action == "forget") {  // as a door nobody has tried or moved
                        b->door->bSWATKnowsLockState = false;
                        b->door->bSuspectKnowsLockState = false;
                        // ADoor, unnamed in the SDK: the yaw the leaf last started to move from,
                        // which the game's lock check animates from.
                        if (game::IsAlive(b->door->DoorStatic)) {
                            *reinterpret_cast<float*>(reinterpret_cast<std::uint8_t*>(b->door) + 0x878) =
                                static_cast<float>(b->door->DoorStatic->RelativeRotation.Yaw);
                        }
                    }
                    else b->door->ExplodeDoor(b->by, b->by, false);
                },
                &breaking);
            Reply(c, "ok", "%s door %d locked=%d", action.c_str(), id, static_cast<int>(door->IsLocked()));
            return true;
        }
        Reply(c, "fail", "no such door or character");
    } else if (c.verb == "montage") {
        // Plays one of the game's animations on them, for the probes. path= is the asset's.
        Agent* who = Named(roster, c.Text("who", "player"));
        const std::string path = c.Text("path");
        const std::wstring wide(path.begin(), path.end());
        const auto soft = SDK::UKismetSystemLibrary::MakeSoftObjectPath(SDK::FString(wide.c_str()));
        SDK::UObject* asset = SDK::UKismetSystemLibrary::LoadAsset_Blocking(
            SDK::UKismetSystemLibrary::Conv_SoftObjPathToSoftObjRef(soft));
        if (!who || !game::IsA(asset, SDK::UAnimMontage::StaticClass())) Reply(c, "fail", "no such character or montage");
        else {
            auto* montage = static_cast<SDK::UAnimMontage*>(asset);
            const float seconds = who->actor->PlayAnimMontage(montage, 1.0f, SDK::FName{});
            std::string notes;  // what it tells the game, and when
            for (int i = 0; i < montage->Notifies.Num(); ++i) {
                const SDK::FAnimNotifyEvent& event = montage->Notifies[i];
                char note[120];
                std::snprintf(note, sizeof note, " %s@%.2f", event.NotifyName.ToString().c_str(),
                              static_cast<double>(event.LinkValue + event.TriggerTimeOffset));
                notes += note;
            }
            Reply(c, "ok", "seconds=%.2f%s", seconds, notes.c_str());
        }
    } else if (c.verb == "feet") {
        // Where their feet are, ahead of them and off the floor, and how far the animation
        // playing has got: for the probes that time a kick.
        Agent* who = Named(roster, c.Text("who", "player"));
        auto* mesh = who ? static_cast<SDK::ACharacter*>(who->actor)->Mesh : nullptr;
        if (!game::IsAlive(mesh)) {
            Reply(c, "fail", "no such character");
            return true;
        }
        auto* anim = mesh->GetAnimInstance();
        SDK::UAnimMontage* playing = game::IsAlive(anim) ? anim->GetCurrentActiveMontage() : nullptr;
        const neoai::Vec3 ahead = game::Forward(who->actor);
        float out[4];
        static const wchar_t* kFeet[] = {L"foot_l", L"foot_r"};
        const std::string left = c.Text("left"), right = c.Text("right");  // the skeleton's own names
        const std::wstring names[] = {left.empty() ? kFeet[0] : std::wstring(left.begin(), left.end()),
                                      right.empty() ? kFeet[1] : std::wstring(right.begin(), right.end())};
        for (int i = 0; i < 2; ++i) {
            const neoai::Vec3 foot = game::ToCore(mesh->GetSocketLocation(game::MakeName(names[i].c_str())));
            out[2 * i] = (foot.x - who->location.x) * ahead.x + (foot.y - who->location.y) * ahead.y;
            out[2 * i + 1] = foot.z - who->location.z;
        }
        std::string bones;  // list=1: those of the legs
        for (int i = 0; c.Number("list", 0) > 0 && i < mesh->GetNumBones(); ++i) {
            const std::string name = mesh->GetBoneName(i).ToString();
            for (const char* part : {"oot", "nkle", "oe", "alf", "eg"}) {
                if (!neoai::names::Has(name, part)) continue;
                bones += " " + name;
                break;
            }
        }
        Reply(c, "ok", "at=%.2f left=%.0f,%.0f right=%.0f,%.0f%s",
              game::IsAlive(playing) ? anim->Montage_GetPosition(playing) : -1.0f, out[0], out[1], out[2], out[3],
              bones.c_str());
    } else if (c.verb == "ticks") {
        // What of them the game is running, for the probes: it stops much of it far from the
        // player. on=1 starts it all again.
        Agent* who = Named(roster, c.Text("who", "player"));
        auto* controller = who ? who->actor->Controller : nullptr;
        if (!who || !game::IsA(controller, SDK::AAIController::StaticClass())) {
            Reply(c, "fail", "no such character, or not the game's own");
            return true;
        }
        auto* character = static_cast<SDK::ACharacter*>(who->actor);
        auto* ai = static_cast<SDK::AAIController*>(controller);
        auto* movement = character->CharacterMovement;
        if (!game::IsAlive(movement)) {
            Reply(c, "fail", "no movement component");
            return true;
        }
        SDK::UActorComponent* parts[] = {movement, character->Mesh, ai->GetPathFollowingComponent(),
                                         ai->BrainComponent};
        if (c.Number("on", 0) > 0) {
            who->actor->SetActorTickEnabled(true);
            who->actor->SetActorTickInterval(0);
            ai->SetActorTickEnabled(true);
            ai->SetActorTickInterval(0);
            for (SDK::UActorComponent* part : parts) {
                if (!game::IsAlive(part)) continue;
                part->SetComponentTickEnabled(true);
                part->SetComponentTickInterval(0);
            }
            movement->Activate(false);
            movement->bUpdateOnlyIfRendered = false;
        }
        std::string line;
        for (SDK::UActorComponent* part : parts) {
            line += !game::IsAlive(part) ? '-' : part->IsComponentTickEnabled() ? '1' : '0';
        }
        int order = -1;  // go= walks them with a plain move order
        neoai::Vec3 goal;
        if (ReadPoint(c, "go", goal)) {
            order = static_cast<int>(
                ai->MoveToLocation(game::ToGame(goal), 30.0f, false, true, false, true, {}, true));
        }
        Reply(c, "ok",
              "actor=%d controller=%d movement/mesh/path/brain=%s every=%.2f,%.2f,%.2f active=%d rendered=%d mode=%d "
              "speed=%.0f max=%.0f status=%d order=%d awake=%d",
              static_cast<int>(who->actor->IsActorTickEnabled()), static_cast<int>(ai->IsActorTickEnabled()),
              line.c_str(), who->actor->GetActorTickInterval(), ai->GetActorTickInterval(),
              movement->GetComponentTickInterval(), static_cast<int>(movement->IsActive()),
              static_cast<int>(movement->bUpdateOnlyIfRendered), static_cast<int>(movement->MovementMode),
              std::hypot(who->velocity.x, who->velocity.y), movement->GetMaxSpeed(),
              static_cast<int>(ai->GetMoveStatus()), order, static_cast<int>(game::Awake(world, who->actor)));
    } else if (c.verb == "ambush") {
        Agent* who = Named(roster, c.Text("who", "player"));
        if (!who) Reply(c, "fail", "no such character");
        else {
            // off: how many degrees their muzzle is from what they are lying in wait for.
            float off = -1;
            neoai::Vec3 watch;
            auto* weapon = who->actor->GetEquippedWeapon();
            if (ambush::Watching(*who, watch) && game::IsAlive(weapon) && game::IsAlive(weapon->BulletSpawn)) {
                const neoai::Vec3 from = game::ToCore(weapon->BulletSpawn->K2_GetComponentLocation());
                const neoai::Vec3 ahead = game::ToCore(weapon->BulletSpawn->GetForwardVector());
                const float between = std::atan2(ahead.y, ahead.x) - std::atan2(watch.y - from.y, watch.x - from.x);
                off = std::fabs(std::remainder(between, 6.2831853f)) * 57.29578f;
            }
            // What they watch: its door (-1: an open passageway) and where its middle is.
            const rooms::Building& building = rooms::Get(world);
            const int index = who->ambush.way;
            const rooms::Way* way = index >= 0 && static_cast<std::size_t>(index) < building.ways.size()
                                        ? &building.ways[static_cast<std::size_t>(index)]
                                        : nullptr;
            const neoai::Vec3 middle = way ? way->middle : neoai::Vec3{};
            // focus: the same, for where the game has them looking; -1 with no controller.
            float looked = -1;
            neoai::Vec3 at;  // ...and that point
            auto* brain = who->actor->Controller;
            if (game::IsAlive(brain) && game::IsA(brain, SDK::AAIController::StaticClass())) {
                at = game::ToCore(static_cast<SDK::AAIController*>(brain)->GetFocalPoint());
                const neoai::Vec3& from = who->location;
                const neoai::Vec3& watch = who->ambush.watch;
                const float between =
                    std::atan2(at.y - from.y, at.x - from.x) - std::atan2(watch.y - from.y, watch.x - from.x);
                looked = std::fabs(std::remainder(between, 6.2831853f)) * 57.29578f;
            }
            // aware: the game's own state, which decides how the gun is carried.
            const int aware = game::IsAlive(brain) && game::IsA(brain, SDK::ACyberneticController::StaticClass())
                                  ? static_cast<int>(static_cast<SDK::ACyberneticController*>(brain)->GetAwarenessState())
                                  : -1;
            const SDK::UObject* held = who->actor->GetEquippedItem();
            // body, view: how many degrees their body and their control rotation are off it.
            const neoai::Vec3& to = who->ambush.watch;
            const float want = std::atan2(to.y - who->location.y, to.x - who->location.x) * 57.29578f;
            const float bodyOff = std::fabs(std::remainder(
                want - static_cast<float>(who->actor->K2_GetActorRotation().Yaw), 360.0f));
            const float viewOff =
                game::IsAlive(brain)
                    ? std::fabs(std::remainder(want - static_cast<float>(brain->GetControlRotation().Yaw), 360.0f))
                    : -1.0f;
            // said: the trigger's last verdict, and how long ago.
            std::string said = who->decision.empty() ? "-" : who->decision;
            std::replace(said.begin(), said.end(), ' ', '_');
            Reply(c, "ok", "%s off=%.0f room=%d doorid=%d mid=%.0f,%.0f,%.0f focus=%.0f look=%.0f,%.0f,%.0f place=%d "
                  "aware=%d held=%s said=%s ago=%.1f body=%.0f view=%.0f",
                  ambush::Status(*who).c_str(), off, rooms::RoomOf(world, who->location),
                  way && way->door ? way->doorIndex : -1, middle.x, middle.y, middle.z, looked, at.x, at.y, at.z,
                  static_cast<int>(who->place.phase), aware,
                  game::IsAlive(held) ? game::ClassName(held).c_str() : "-", said.c_str(),
                  game::Time(world) - who->decisionAt, bodyOff, viewOff);
        }
    } else if (c.verb == "pull") {
        // An AI pulls a door, ajar=1 or open. ask=N: only how often of N times they would choose to,
        // for a peek and for going in, as they are.
        Agent* who = Named(roster, c.Text("who", ""));
        const int asks = static_cast<int>(std::clamp(c.Number("ask", 0), 0.0f, 5000.0f));
        SDK::ADoor* door = nullptr;
        for (SDK::ADoor* one : Doors(world)) {
            if (one->Index == static_cast<int>(c.Number("id", -1))) door = one;
        }
        if (!who || !who->ai || !door) Reply(c, "fail", "no such door or AI");
        else if (asks > 0) {
            int ajar = 0, open = 0;
            for (int i = 0; i < asks; ++i) {
                ajar += doorpull::Wanted(roster, *who, door, true, i);
                open += doorpull::Wanted(roster, *who, door, false, i);
            }
            Reply(c, "ok", "ajar=%d open=%d of=%d", ajar, open, asks);
        } else {
            const bool begun = doorpull::Begin(*who, door, c.Number("ajar", 0) > 0 ? doorpull::Kind::Ajar : doorpull::Kind::Open);
            Reply(c, begun ? "ok" : "fail", "begun=%d", static_cast<int>(begun));
        }
    } else if (c.verb == "trap") {
        // A trap on door id=. do=set puts one there as the game does, of the kind row= or else an
        // alarm; do=through has the suspect who= go through the door, taking it off on the way;
        // otherwise how it stands. side=1: who= is on the side it is on.
        SDK::ADoor* door = DoorById(world, static_cast<int>(c.Number("id", -1)));
        Agent* who = Named(roster, c.Text("who", "player"));
        const std::string what = c.Text("do", "info");
        if (!door || !who) Reply(c, "fail", "no such door or character");
        else if (what == "set") {
            using SpawnFn = void(__fastcall*)(void* door);
            const auto spawn = reinterpret_cast<SpawnFn>(
                Code(0x49E05E0, "40 55 53 48 8D AC 24 F8 FB FF FF 48 81 EC 08 05 00 00", "a door's trap put there"));
            SDK::UDataTable* table = const_cast<SDK::UDataTable*>(door->TypeOfTrap.DataTable);
            if (!spawn || !game::IsAlive(table)) {
                Reply(c, "fail", "no table of traps");
                return true;
            }
            SDK::TArray<SDK::FName> rows;
            SDK::UDataTableFunctionLibrary::GetDataTableRowNames(table, &rows);
            const std::string wanted = c.Text("row", "alarm");
            std::string names;
            int chosen = -1;
            for (int i = 0; i < rows.Num(); ++i) {
                const std::string name = rows[i].ToString();
                names += " " + name;
                if (chosen < 0 && neoai::names::Has(name, wanted.c_str())) chosen = i;
            }
            if (chosen < 0) {
                Reply(c, "fail", "no such trap; there are%s", names.c_str());
                return true;
            }
            // With one there already, used or not, the game would put no other.
            if (SDK::AActor* old = door->AttachedTrap; game::IsAlive(old)) old->K2_DestroyActor();
            door->AttachedTrap = nullptr;
            if (game::IsAlive(door->DriveSubDoor)) door->DriveSubDoor->AttachedTrap = nullptr;
            door->TypeOfTrap.RowName = rows[chosen];
            struct Call {
                SpawnFn spawn;
                SDK::ADoor* door;
            } call{spawn, door};
            AsTheGame(
                [](void* context) {
                    auto* k = static_cast<Call*>(context);
                    k->spawn(k->door);
                },
                &call);
            Reply(c, traps::On(door) ? "ok" : "fail", "row=%s of%s", rows[chosen].ToString().c_str(), names.c_str());
        } else if (what == "through") {
            std::string why;
            if (tactics::ForceThrough(world, *who, door, game::Time(world), why)) Reply(c, "ok", "on their way");
            else Reply(c, "fail", "%s", why.c_str());
        } else {
            const SDK::ATrapActorAttachedToDoor* trap = door->AttachedTrap;
            const bool there = game::IsAlive(trap);
            Reply(c, "ok", "there=%d status=%d knows=%d swat=%d side=%d open=%d broken=%d locked=%d", static_cast<int>(there),
                  there ? static_cast<int>(trap->TrapStatus) : -1, static_cast<int>(door->DoesSuspectKnowTrapState()),
                  static_cast<int>(door->DoesSWATKnowTrapState()),
                  there ? static_cast<int>(door->IsActorSameSideAsTrap(who->actor)) : -1,
                  static_cast<int>(door->IsOpen()), static_cast<int>(door->IsDoorBroken()),
                  static_cast<int>(door->IsLocked()));
        }
    } else if (c.verb == "doorinfo" || c.verb == "lookat") {
        // The door pull (doors.h): what the prompt and the door are doing; or turns the player
        // to look at a door's handle (part=open), panel (peek) or double-door (both) spot.
        SDK::ADoor* door = DoorById(world, static_cast<int>(c.Number("id", -1)));
        Agent* who = Named(roster, "player");
        neoai::Vec3 at;
        if (!door || !who) Reply(c, "fail", "no such door");
        else if (c.verb == "doorinfo") Reply(c, "ok", "%s", doors::Status(world, door, director::Changing()).c_str());
        else if (!doors::SpotAt(door, c.Text("part", "open"), at)) Reply(c, "fail", "no such spot");
        else {
            const neoai::Vec3 eyes = game::Eyes(who->actor);
            const float pitch = std::atan2(at.z - eyes.z, std::hypot(at.x - eyes.x, at.y - eyes.y)) / kRadians;
            Face(who->actor, at, pitch);
            Reply(c, "ok", "at=%.0f,%.0f,%.0f pitch=%.0f far=%.0f", at.x, at.y, at.z, pitch,
                  std::hypot(at.x - eyes.x, at.y - eyes.y));
        }
    } else if (c.verb == "promptsin") {
        // The game's World Space Action Prompts setting, for this run only (nothing is saved):
        // where=world floats a prompt on its thing, where=hud puts it on the screen.
        const bool floating = c.Text("where", "world") != "hud";
        SDK::UBpGameplayHelperLib::UpdateInteractableComponentsWorldSpaceActionPrompts(world, floating);
        Reply(c, "ok", "prompts=%s", floating ? "world" : "hud");
    } else if (c.verb == "usekey") {
        // The player's use key where the game window has no focus: down=1 or 0, or for=seconds
        // for a press that comes up by itself.
        const int which = c.Number("which", 1) > 1.5f ? 2 : 1;
        const float seconds = c.Number("for", 0);
        const bool down = seconds > 0 || c.Number("down", 1) > 0;
        if (!PressUse(world, which, down)) Reply(c, "fail", "no use key");
        else {
            if (seconds > 0) g_useDown = {which, game::Time(world) + seconds};
            Reply(c, "ok", "which=%d down=%d", which, static_cast<int>(down));
        }
    } else if (c.verb == "path") {
        // The way an AI would walk from= one point to= another, on the game's own navmesh;
        // who= names the one whose size picks that navmesh.
        neoai::Vec3 from, to;
        // Both put on the floor first: a character's own position is well above it.
        const auto ground = [world](neoai::Vec3& at) {
            SDK::FVector floor{}, reach{};
            reach.X = reach.Y = 75;
            reach.Z = 250;
            if (!SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(world, game::ToGame(at), &floor, nullptr, {},
                                                                       reach)) {
                return false;
            }
            at = game::ToCore(floor);
            return true;
        };
        if (!ReadPoint(c, "from", from) || !ReadPoint(c, "to", to)) Reply(c, "fail", "need from= and to=");
        else if (!ground(from) || !ground(to)) Reply(c, "ok", "found=0 partial=0 length=0 points=0 floor=0");
        else {
            Agent* walker = Named(roster, c.Text("who", "player"));
            SDK::UNavigationPath* path = SDK::UNavigationSystemV1::FindPathToLocationSynchronously(
                world, game::ToGame(from), game::ToGame(to), walker ? walker->actor : nullptr, {});
            const int points = game::IsAlive(path) ? path->PathPoints.Num() : 0;
            const bool found = points >= 2;
            Reply(c, "ok", "found=%d partial=%d length=%.0f points=%d", static_cast<int>(found),
                  static_cast<int>(found && path->IsPartial()), found ? path->GetPathLength() : 0.0, points);
        }
    } else if (c.verb == "senses") {
        const std::string report = targeting::Report();
        Reply(c, "ok", "%s", report.empty() ? "senses: nothing to report" : report.c_str());
    } else {
        Agent* who = Named(roster, c.Text("who", "player"));
        // Stands them `dist` cm from a door's panel, looking at it. nav=1: on floor an AI can walk
        // from, or not at all.
        if (c.verb == "atdoor") {
            SDK::ADoor* door = nullptr;
            for (SDK::ADoor* one : Doors(world)) {
                if (one->Index == static_cast<int>(c.Number("id", -1))) door = one;
            }
            if (!who || !door) Reply(c, "fail", "no such door or character");
            else {
                SDK::FVector origin{}, extent{};
                door->GetActorBounds(true, &origin, &extent, false);
                const neoai::Vec3 middle = game::ToCore(origin);
                const float side = c.Number("side", 1) < 0 ? -1.0f : 1.0f;
                // Across the panel: the narrower of its two level sides.
                neoai::Vec3 to = middle;
                if (extent.X < extent.Y) to.x += side * c.Number("dist", 150);
                else to.y += side * c.Number("dist", 150);
                if (c.Number("nav", 0) > 0) {
                    SDK::FVector floor{}, reach{};
                    reach.X = reach.Y = 75;
                    reach.Z = 250;
                    if (!SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(world, game::ToGame(to), &floor,
                                                                               nullptr, {}, reach)) {
                        Reply(c, "fail", "no floor there");
                        return true;
                    }
                    to = game::ToCore(floor);
                    to.z += 96;  // a capsule's half height above it
                }
                StopMoving(who->actor);
                who->actor->K2_SetActorLocation(game::ToGame(to), false, nullptr, true);
                Face(who->actor, middle, c.Number("pitch", -5));
                Reply(c, "ok", "pos=%.0f,%.0f,%.0f", to.x, to.y, to.z);
            }
        } else if (c.verb == "face") {
            // At somebody, or at pos= (where somebody is yet to be); pitch= tilts the view.
            neoai::Vec3 towards;
            const bool given = ReadPoint(c, "pos", towards);
            Agent* at = given ? nullptr : Named(roster, c.Text("at", "player"));
            if (!who || (!given && !at)) Reply(c, "fail", "no such pair");
            else {
                Face(who->actor, given ? towards : at->location, c.Number("pitch", 0), c.Number("turn", 0));
                Reply(c, "ok", "turned=%.0f", c.Number("turn", 0));
            }
        } else if (c.verb == "teleport") {
            neoai::Vec3 to;
            const bool given = who && ReadPoint(c, "pos", to);
            // nav=1: only onto floor an AI can walk, so that nobody is dropped off the map.
            const bool onFloor = c.Number("nav", 0) <= 0 || (given && SnapToFloor(world, to));
            if (!given) Reply(c, "fail", "need who= and pos=x,y,z");
            else if (!onFloor) Reply(c, "fail", "no floor there");
            else {
                StopMoving(who->actor);
                who->actor->K2_SetActorLocation(game::ToGame(to), false, nullptr, true);
                Reply(c, "ok", "pos=%.0f,%.0f,%.0f", to.x, to.y, to.z);
            }
        } else if (c.verb == "noise") {
            neoai::Vec3 at = who ? who->location : neoai::Vec3{};
            ReadPoint(c, "pos", at);
            // gun=1: made by the weapon they hold, as the game reports gunfire. The game hands a
            // suspect's noise to no listener when the suspect themself is named as its maker.
            SDK::AActor* maker = who ? who->actor : nullptr;
            if (who && c.Number("gun", 0) > 0) maker = who->actor->GetEquippedWeapon();
            if (!who) Reply(c, "fail", "no such character");
            else if (!maker) Reply(c, "fail", "they hold no weapon");
            else {
                const std::string tag = c.Text("tag", "Gunshot");
                SDK::UAISense_Hearing::ReportNoiseEvent(world, game::ToGame(at), c.Number("loud", 2.5f), maker,
                                                        c.Number("range", 0), game::MakeName(Wide(tag).c_str()));
                Reply(c, "ok", "%s at %.0f,%.0f,%.0f", tag.c_str(), at.x, at.y, at.z);
            }
        } else if (c.verb == "shot") {
            // What a round fired at pos= by `who` is to whoever hears it, without one being
            // fired: the game's hearing hands a staged gunshot on to few listeners.
            if (!who) Reply(c, "fail", "no such character");
            else {
                neoai::Vec3 at = who->location;
                ReadPoint(c, "pos", at);
                int heard = 0;
                for (Agent* other : roster.All()) {
                    if (other == who || other->down) continue;
                    if (fire::HearShot(*other, *who, at, game::Time(world))) ++heard;
                }
                Reply(c, "ok", "heard by %d", heard);
            }
        } else if (c.verb == "voice") {
            if (!who) Reply(c, "fail", "no such character");
            else {
                const std::wstring key = Wide(c.Text("key", "[BARK]Pain"));
                struct Line {
                    SDK::AReadyOrNotCharacter* who;
                    const wchar_t* key;
                    bool said;
                } line{who->actor, key.c_str(), false};
                AsTheGame(
                    [](void* context) {
                        auto* l = static_cast<Line*>(context);
                        l->said = l->who->PlayRawVO(SDK::FString(l->key), SDK::FString(L""), false);
                    },
                    &line);
                Reply(c, "ok", "said=%d", static_cast<int>(line.said));
            }
        } else if (c.verb == "yell") {
            // The player's (or anyone's) compliance yell, as the game's own key does it.
            if (!who) Reply(c, "fail", "no such character");
            else {
                AsTheGame([](void* context) { static_cast<SDK::AReadyOrNotCharacter*>(context)->Server_Yell(); },
                          who->actor);
                Reply(c, "ok", "yelled");
            }
        } else if (c.verb == "refuge") {
            // Spots weighed for them as state= (flee, hide or cower) from a danger at danger=.
            neoai::Vec3 danger;
            const std::string as = c.Text("state", "flee");
            if (!who || !who->ai || !ReadPoint(c, "danger", danger)) Reply(c, "fail", "need who= and danger=");
            else {
                const neoai::CivilianState state = as == "hide"    ? neoai::CivilianState::Hide
                                                   : as == "cower" ? neoai::CivilianState::Cower
                                                                   : neoai::CivilianState::Flee;
                const std::vector<std::string> lines = civilian::Survey(world, roster, *who, state, danger,
                                                                        static_cast<int>(c.Number("samples", 100)));
                for (std::size_t i = 0; i + 1 < lines.size(); ++i) Reply(c, "item", "%s", lines[i].c_str());
                Reply(c, "ok", "%s", lines.back().c_str());
            }
        } else if (c.verb == "civ") {
            // A civilian's state. temper= sets the temperament, reset=1 forgets what they are doing.
            // as=hesitate, argue, back or bolt: that, whatever the odds, to the officer they know of.
            if (!who || who->role != neoai::Role::Civilian) Reply(c, "fail", "need a civilian who=");
            else {
                const std::string temper = c.Text("temper");
                if (!temper.empty()) {
                    int found = -1;
                    for (int i = 0; i < neoai::kTemperaments; ++i) {
                        if (temper == neoai::TemperamentName(static_cast<neoai::Temperament>(i))) found = i;
                    }
                    if (found < 0) {
                        Reply(c, "fail", "unknown temperament %s", temper.c_str());
                        return true;
                    }
                    who->civ.forced = found;
                    who->civ.temperament = static_cast<neoai::Temperament>(found);
                }
                if (c.Number("reset", 0) > 0) {
                    civilian::Release(*who, "reset by the test");
                    who->civ.shoutedAt = -1000;
                    who->civ.answer = {};
                    who->civ.inputs = {};  // or the reply shows what was sensed before
                    who->bangAt = -1000;
                    who->stress = 0;
                    who->memory = neoai::Memory{};
                    who->sights.clear();
                    who->others.clear();
                }
                const std::string as = c.Text("as");
                if (!as.empty()) {
                    const neoai::Refusal what = as == "argue"  ? neoai::Refusal::Argue
                                                : as == "back" ? neoai::Refusal::BackAway
                                                : as == "bolt" ? neoai::Refusal::Bolt
                                                               : neoai::Refusal::Hesitate;
                    std::string why;
                    if (!civilian::Force(*who, what, game::Time(world), why)) {
                        Reply(c, "fail", "%s", why.c_str());
                        return true;
                    }
                }
                Reply(c, "ok", "%s", civilian::Status(*who).c_str());
            }
        } else if (c.verb == "pace") {
            // The speed multiplier and the figures round it; mult= sets one, mult=-1 gives it back.
            if (!who || !who->ai) Reply(c, "fail", "no such AI");
            else if (!c.Text("mult").empty() && !movement::Force(*who, c.Number("mult", -1.0f))) {
                Reply(c, "fail", "speeds are not available");
            } else {
                Reply(c, "ok", "%s", movement::Status(*who).c_str());
            }
        } else if (c.verb == "surrender") {
            if (!who || !who->ai) Reply(c, "fail", "no such AI");
            else {
                // Latched, so that nothing takes it for the game's own idea.
                if (!mind::GiveUp(*who, game::Time(world), "staged")) static_cast<SDK::ACyberneticCharacter*>(who->actor)->Surrender();
                Reply(c, "ok", "surrendered");
            }
        } else if (c.verb == "odds") {
            // Who has them, and what they would do about it.
            if (!who || !who->ai) Reply(c, "fail", "no such AI");
            else Reply(c, "ok", "%s", resolve::Status(world, roster, *who, game::Time(world)).c_str());
        } else if (c.verb == "stand") {
            // as=yield, stall, retreat, fight, fake or grab: that, whatever the odds, to the nearest officer.
            // lurk=1: and, having backed away, lie in wait. For yield and fake: how=toss or lay, ruse=gun or
            // sidearm.
            const std::string as = c.Text("as", "stall");
            neoai::Defiance what = neoai::Defiance::Stall;
            for (const auto one : {neoai::Defiance::Yield, neoai::Defiance::Retreat, neoai::Defiance::Fight, neoai::Defiance::Fake,
                                   neoai::Defiance::Grab}) {
                if (as == neoai::DefianceName(one)) what = one;
            }
            handover::Draw how;
            if (c.Text("how") == "toss") how.how = neoai::Handover::Toss;
            if (c.Text("how") == "lay") how.how = neoai::Handover::Place;
            if (c.Text("ruse") == "gun") how.ruse = neoai::Ruse::BreakOff;
            if (c.Text("ruse") == "sidearm") how.ruse = neoai::Ruse::Sidearm;
            std::string why;
            if (!who || !who->ai) Reply(c, "fail", "no such AI");
            else if (!resolve::Force(world, roster, *who, what, game::Time(world), why, how)) Reply(c, "fail", "%s", why.c_str());
            else {
                if (!c.Text("lurk").empty()) who->stand.lurks = c.Number("lurk", 0) > 0;
                Reply(c, "ok", "as=%s", neoai::DefianceName(what));
            }
        } else if (c.verb == "hidespot") {
            // Into the nearest hiding spot, away from from= (else from the player).
            neoai::Vec3 from;
            const bool given = ReadPoint(c, "from", from);
            for (const Agent* one : roster.All()) {
                if (!given && one->role == neoai::Role::Player) from = one->location;
            }
            if (!who || !who->ai) Reply(c, "fail", "no such AI");
            else if (!hiding::Send(world, roster, *who, from, game::Time(world))) Reply(c, "fail", "nowhere, or not now");
            else Reply(c, "ok", "going");
        } else if (c.verb == "state") {
            if (!who) Reply(c, "fail", "no such character");
            else {
                // name: how the log names them.
                Reply(c, "ok", "down=%d compliant=%d surrendered=%d arrested=%d stress=%.2f morale=%.2f fired=%d "
                      "pos=%.0f,%.0f,%.0f health=%.2f name=%s",
                      who->down, who->compliant, static_cast<int>(who->actor->IsSurrendered()),
                      static_cast<int>(who->actor->IsArrested()), who->stress, who->morale, who->fired,
                      who->location.x, who->location.y, who->location.z, who->health,
                      game::Name(who->actor).c_str());
            }
        } else if (c.verb == "bodyparts") {
            // The bone lists the game reads a hit's part from.
            if (!who) Reply(c, "fail", "no such character");
            else {
                const auto say = [&](const char* part, const SDK::TArray<SDK::FName>& bones) {
                    std::string list;
                    for (int i = 0; i < bones.Num(); ++i) list += (list.empty() ? "" : ",") + bones[i].ToString();
                    Reply(c, "item", "part=%s bones=%s", part, list.c_str());
                };
                const SDK::AReadyOrNotCharacter* a = who->actor;
                say("head", a->HeadBones), say("upper", a->UpperBody), say("lower", a->LowerBody);
                say("larm", a->L_Arm), say("rarm", a->R_Arm), say("lhand", a->L_Hand), say("rhand", a->R_Hand);
                say("lleg", a->L_Leg), say("rleg", a->R_Leg), say("lfoot", a->L_Foot), say("rfoot", a->R_Foot);
                Reply(c, "ok", "listed");
            }
        } else if (c.verb == "aimat") {
            // Turns the player's view so that the middle of it is on a bone of who's.
            SDK::APlayerController* pc = Controller(world);
            const std::string bone = c.Text("bone", "spine_2");
            if (!who || !pc || !game::IsAlive(pc->PlayerCameraManager) || !game::IsAlive(who->actor->Mesh)) {
                Reply(c, "fail", "no such character");
            } else {
                const neoai::Vec3 at = game::ToCore(who->actor->Mesh->GetSocketLocation(
                    game::MakeName(std::wstring(bone.begin(), bone.end()).c_str())));
                const neoai::Vec3 eye = game::ToCore(pc->PlayerCameraManager->GetCameraLocation());
                const float dx = at.x - eye.x, dy = at.y - eye.y, dz = at.z + c.Number("dz", 0) - eye.z;
                SDK::FRotator view{};
                view.Yaw = std::atan2(dy, dx) / kRadians + c.Number("yaw", 0);
                view.Pitch = std::atan2(dz, std::hypot(dx, dy)) / kRadians + c.Number("pitch", 0);
                pc->SetControlRotation(view);
                Reply(c, "ok", "dist=%.0f pitch=%.1f bone=%.0f,%.0f,%.0f", std::hypot(dx, dy), view.Pitch, at.x, at.y,
                      at.z);
            }
        } else if (c.verb == "sheet") {
            // One character's health, arrest and score sheet.
            if (!who) Reply(c, "fail", "no such character");
            else {
                SDK::AReadyOrNotCharacter* a = who->actor;
                SDK::UCharacterHealthComponent* pool = a->CharacterHealth;
                if (game::IsAlive(a) && game::IsA(a, SDK::ACyberneticCharacter::StaticClass())) {
                    SDK::UScoringComponent* score = static_cast<SDK::ACyberneticCharacter*>(a)->ScoringComponent;
                    if (game::IsAlive(score)) {
                        // What has been given is kept in the manager's copy, not the character's.
                        const SDK::FScoreData* data = &score->ScoringData;
                        SDK::AScoringManager* manager = SDK::AScoringManager::Get();
                        const auto groups = game::IsAlive(manager) ? manager->GetScoreGroups()
                                                                   : SDK::TArray<SDK::FScoreGroup>{};
                        for (int i = 0; i < groups.Num(); ++i) {
                            for (const auto* list : {&groups[i].Scores, &groups[i].InactiveScores}) {
                                for (int j = 0; j < list->Num(); ++j) {
                                    if ((*list)[j].FromScoringComponent == score) data = &(*list)[j];
                                }
                            }
                        }
                        const auto& bonuses = data->Bonuses;
                        for (int i = 0; i < bonuses.Num(); ++i) {
                            Reply(c, "item", "bonus=%s score=%d given=%d", Words(bonuses[i].ScoreName).c_str(),
                                  bonuses[i].Score, static_cast<int>(bonuses[i].bGiven));
                        }
                        const auto& penalties = data->Penalties;
                        for (int i = 0; i < penalties.Num(); ++i) {
                            Reply(c, "item", "penalty=%s score=%d given=%d", Words(penalties[i].ScoreName).c_str(),
                                  penalties[i].Score, static_cast<int>(penalties[i].bGiven));
                        }
                    }
                }
                std::string armour = "-";
                if (game::IsAlive(a) && game::IsA(a, SDK::ACyberneticCharacter::StaticClass())) {
                    const SDK::UObject* worn = static_cast<SDK::ACyberneticCharacter*>(a)->GetArmour();
                    if (game::IsAlive(worn)) armour = game::ClassName(worn);
                }
                const bool alive = game::IsAlive(pool);
                if (alive) {
                    const std::pair<const char*, const SDK::FLimbHealthData*> limbs[] = {
                        {"head", &pool->Head},         {"rleg", &pool->RightLeg}, {"lleg", &pool->LeftLeg},
                        {"rarm", &pool->RightArm},     {"larm", &pool->LeftArm}};
                    for (const auto& [name, limb] : limbs) {
                        Reply(c, "item", "limb=%s health=%.0f tickets=%d", name, limb->Health, limb->Tickets);
                    }
                }
                Reply(c, "ok",
                      "health=%.1f max=%.1f status=%d incapable=%d mult=%.2f arrested=%d complete=%d ragdoll=%d "
                      "down=%d armour=%s",
                      alive ? pool->Resource : -1.0f, alive ? pool->MaxResource : -1.0f,
                      alive ? static_cast<int>(pool->HealthStatus) : -1,
                      alive ? static_cast<int>(pool->bEnableIncapacitation) : -1,
                      alive ? pool->IncapacitationHealthMultiplier : -1.0f, static_cast<int>(a->IsArrested()),
                      static_cast<int>(a->bArrestComplete), static_cast<int>(a->bArrestedAsRagdoll), who->down,
                      armour.c_str());
            }
        } else if (c.verb == "restrain") {
            // The player's zipcuffs, in hand, start on who, as they do when the use button finds
            // somebody: the game's own checks, animation and arrest follow.
            Agent* by = Player(roster);
            SDK::AActor* held = by ? by->actor->GetEquippedItem() : nullptr;
            if (!who || !game::IsAlive(held) || !game::IsA(held, SDK::AZipcuffs::StaticClass())) {
                Reply(c, "fail", "no zipcuffs in hand");
            } else {
                struct Restraining {
                    SDK::AActor* cuffs;
                    SDK::AActor* who;
                } restraining{held, who->actor};
                AsTheGame([](void* context) {
                    const auto* r = static_cast<Restraining*>(context);
                    using StartFn = void(__fastcall*)(SDK::AActor*, SDK::AActor*);
                    reinterpret_cast<StartFn>((*reinterpret_cast<void***>(r->cuffs))[288])(r->cuffs, r->who);
                }, &restraining);
                Reply(c, "ok", "started");
            }
        } else if (c.verb == "cuff") {
            // What the zipcuffs do when the player has finished with them.
            Agent* by = Player(roster);
            if (!who || !by) Reply(c, "fail", "no such pair");
            else {
                struct Cuffing {
                    SDK::AReadyOrNotCharacter* who;
                    SDK::AReadyOrNotCharacter* by;
                } cuffing{who->actor, by->actor};
                AsTheGame([](void* context) {
                    const auto* c2 = static_cast<Cuffing*>(context);
                    // As the zipcuffs mark somebody they lift off the floor.
                    if (c2->who->IsIncapacitated() || c2->who->IsDeadOrUnconscious() || c2->who->IsInRagdoll()) {
                        c2->who->bArrestedAsRagdoll = true;
                    }
                    c2->who->ArrestComplete(c2->by, nullptr);
                }, &cuffing);
                Reply(c, "ok", "arrested=%d complete=%d", static_cast<int>(who->actor->IsArrested()),
                      static_cast<int>(who->actor->bArrestComplete));
            }
        } else if (c.verb == "ammo") {
            // The ammunition in who's weapon, by its row in the game's table, as choosing it
            // in the loadout does.
            using SetAmmoFn = void(__fastcall*)(SDK::ABaseWeapon*, SDK::FName);
            static const auto set = reinterpret_cast<SetAmmoFn>(
                Code(0x49DDB40, "48 89 54 24 10 4C 8B DC 53 57 48 81 EC F8 01 00 00", "SetAmmoType"));
            SDK::ABaseMagazineWeapon* weapon = who ? who->actor->GetEquippedWeapon() : nullptr;
            const std::string row = c.Text("row");
            if (!set || !game::IsAlive(weapon)) Reply(c, "fail", "no weapon");
            else {
                int at = -1;
                std::string rows;
                for (int i = 0; i < weapon->AmmunitionTypes.Num(); ++i) {
                    const std::string name = weapon->AmmunitionTypes[i].ToString();
                    rows += (rows.empty() ? "" : ",") + name;
                    if (neoai::names::Is(name, row)) at = i;
                }
                if (row.empty()) Reply(c, "ok", "rows=%s", rows.c_str());
                else if (at < 0) Reply(c, "fail", "not among %s", rows.c_str());
                else {
                    for (int i = 0; i < weapon->Magazines.Num(); ++i) {
                        weapon->Magazines[i].AmmoType = static_cast<std::uint16_t>(at);
                    }
                    set(weapon, weapon->AmmunitionTypes[at]);
                    Reply(c, "ok", "row=%s rows=%s", row.c_str(), rows.c_str());
                }
            }
        } else if (c.verb == "loads") {
            // Every gun who carries, its magazines by type and the type wanted. switch=ROW has the
            // player change to that type as with the game's keys; mags=0,1,1 gives the magazines
            // of the gun held those types, the one in the gun first; rounds=N leaves that one N.
            SDK::ABaseMagazineWeapon* weapon = who ? who->actor->GetEquippedWeapon() : nullptr;
            const std::string row = c.Text("switch"), mags = c.Text("mags");
            if (!who || !game::IsAlive(weapon)) Reply(c, "fail", "no weapon");
            else if (!row.empty() && (who->ai || !ammotypes::PlayerSwitch(
                                                     static_cast<SDK::APlayerCharacter*>(who->actor), row))) {
                Reply(c, "fail", "cannot change to %s", row.c_str());
            } else {
                if (!mags.empty()) LoadTypes(weapon, mags);
                const int rounds = static_cast<int>(c.Number("rounds", -1));
                if (rounds >= 0 && weapon->MagIndex >= 0 && weapon->MagIndex < weapon->Magazines.Num()) {
                    weapon->Magazines[weapon->MagIndex].Ammo = static_cast<std::uint16_t>(rounds);
                }
                for (const std::string& line : ammotypes::Describe(*who)) Reply(c, "item", "%s", line.c_str());
                Reply(c, "ok", "guns");
            }
        } else if (c.verb == "gun") {
            // The shells of who's shotgun, held or not, as the game stores them: in the gun, and
            // in each slot they carry. spares= leaves them that many; nopistol=1 empties every
            // other gun they carry, so that they stay with the shotgun.
            SDK::AShotgun* shotgun = nullptr;
            SDK::UInventoryComponent* inventory = who ? who->actor->InventoryComp : nullptr;
            const int items = game::IsAlive(inventory) ? inventory->InventoryItems.Num() : 0;
            for (int i = 0; i < std::min(items, 32); ++i) {
                SDK::ABaseItem* item = inventory->InventoryItems[i];
                if (!game::IsAlive(item) || !game::IsA(item, SDK::ABaseMagazineWeapon::StaticClass())) continue;
                if (game::IsA(item, SDK::AShotgun::StaticClass())) {
                    shotgun = static_cast<SDK::AShotgun*>(item);
                } else if (c.Number("nopistol", 0) > 0) {
                    auto* other = static_cast<SDK::ABaseMagazineWeapon*>(item);
                    for (int m = 0; m < other->Magazines.Num(); ++m) other->Magazines[m].Ammo = 0;
                }
            }
            if (!shotgun) Reply(c, "fail", "no shotgun");
            else {
                const int spares = static_cast<int>(c.Number("spares", -1));
                std::string slots;
                for (int i = 0; i < std::clamp(shotgun->Magazines.Num(), 0, 32); ++i) {
                    if (spares >= 0) shotgun->Magazines[i].Ammo = static_cast<std::uint16_t>(i ? 0 : spares);
                    slots += (i ? "," : "") + std::to_string(shotgun->Magazines[i].Ammo);
                }
                Reply(c, "ok", "gun=%s held=%d shells=%d slots=%s reloading=%d fired=%d",
                      game::ClassName(shotgun).c_str(), static_cast<int>(who->actor->GetEquippedWeapon() == shotgun),
                      shotgun->Shells.Num(), slots.empty() ? "-" : slots.c_str(),
                      static_cast<int>(shotgun->bReloading), who->fired);
            }
        } else if (c.verb == "quarry") {
            // Names whom an investigator is after, as the game does when it ties a noise to
            // somebody: it then walks to where that character really is.
            SDK::ACyberneticController* brain = who ? BrainOf(*who) : nullptr;
            Agent* target = Named(roster, c.Text("target", "player"));
            auto* activity = brain ? brain->InvestigateStimulusActivity : nullptr;
            if (!game::IsAlive(activity) || brain->CurrentActivity != activity || !target) {
                Reply(c, "fail", "not investigating");
            } else {
                activity->Instigator = target->actor;
                Reply(c, "ok", "quarry=%d", target->index);
            }
        } else if (c.verb == "config") {
            SDK::ACyberneticController* brain = who ? BrainOf(*who) : nullptr;
            if (!brain || !game::IsAlive(brain->SightConfig) || !game::IsAlive(brain->HearingConfig)) {
                Reply(c, "fail", "no AI");
            } else {
                Reply(c, "ok", "sight=%.0f lose=%.0f halfAngle=%.0f hearing=%.0f", brain->SightConfig->SightRadius,
                      brain->SightConfig->LoseSightRadius, brain->SightConfig->PeripheralVisionAngleDegrees,
                      brain->HearingConfig->HearingRange);
            }
        } else if (c.verb == "order") {
            auto* manager = static_cast<SDK::USWATManager*>(
                SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(world, SDK::USWATManager::StaticClass()));
            Agent* target = Named(roster, c.Text("target"));
            const std::string kind = c.Text("kind", "restrain");
            if (PersonalOrder(roster, c, kind, target)) {
            } else if (!game::IsAlive(manager) || !target) {
                Reply(c, "fail", "no SWAT manager or target");
            } else {
                const SDK::FVector at = game::ToGame(target->location);
                if (kind == "restrain") manager->GiveRestrainCommand(target->actor, SDK::ETeamType::TT_SQUAD, at);
                else if (kind == "move") manager->GiveMoveCommand(SDK::ETeamType::TT_SQUAD, at);
                else if (kind == "hold") manager->GiveHoldCommand(SDK::ETeamType::TT_SQUAD);
                else manager->GiveSearchAndSecureCommand(SDK::ETeamType::TT_SQUAD, at, false);
                Reply(c, "ok", "ordered %s", kind.c_str());
            }
        } else if (c.verb == "mind") {
            // NeoAI's state of them, and what it has done to the game's.
            if (!who || !who->ai) Reply(c, "fail", "no such AI");
            else {
                auto* body = static_cast<SDK::ACyberneticCharacter*>(who->actor);
                const double now = game::Time(world);
                const neoai::ShooterState shooter = ShooterOf(*who, ReadGun(*who, now), now);
                const neoai::Vec3 v = game::Velocity(who->actor);
                const SDK::ACyberneticController* brain = BrainOf(*who);
                const SDK::UMoraleComponent* nerve = brain ? brain->MoraleComponent : nullptr;
                Reply(c, "ok",
                      "surprise=%.2f noticed=%.2f mustered=%d blind=%d stress=%.3f gamestress=%.3f skill=%d "
                      "aiming=%d aimflag=%d sights=%.2f placing=%d speed=%.0f surrendered=%d morale=%.3f "
                      "gamemorale=%.3f surprised=%d contact=%.1f odds=%.2f company=%d stand=%s stood=%d "
                      "chance=%.3f believed=%.3f archetype=%s",
                      who->Surprise(now), now - who->noticedAt, static_cast<int>(who->memory.Mustered(now)),
                      static_cast<int>(who->Blinded()), who->stress, body->Stress, static_cast<int>(who->skill),
                      static_cast<int>(body->bAiming), static_cast<int>(body->bAimingAtTarget),
                      shooter.aimingDownSights ? shooter.sightsUp : 0.0f,
                      static_cast<int>(who->place.phase == placement::Phase::Moving), std::hypot(v.x, v.y),
                      static_cast<int>(who->actor->IsSurrendered()), who->morale,
                      game::IsAlive(nerve) ? nerve->GetMorale() : -1.0f,
                      static_cast<int>(who->surrenderLatched), who->threatAt > 0 ? now - who->threatAt : -1.0,
                      who->surrenderOdds, who->company,
                      resolve::Standing(*who, now) ? neoai::DefianceName(who->stand.what) : "-", who->stand.stood,
                      // The last shot weighed, fired or not: its true chance and theirs of it.
                      now - who->chanceAt < 1.0 ? who->trueChance : -1.0f,
                      now - who->chanceAt < 1.0 ? who->perceivedChance : -1.0f, who->archetype.c_str());
            }
        } else if (c.verb == "kneel") {
            // Down into a suspect's crouch, or up, whatever is being fired at them.
            if (!who || !who->ai) Reply(c, "fail", "no such AI");
            else {
                lean::Crouch(*who, c.Number("on", 1) > 0);
                Reply(c, "ok", "animated=%d", static_cast<int>(who->lean.animated));
            }
        } else if (c.verb == "lean") {
            // x= and z= (the game's measure) have them lean that far until told otherwise, with
            // placement off (keep=1: still measured against how they stood last time). Then, or
            // without, where that has their eyes, in cm from where they were upright (ahead,
            // right, up), and where NeoAI expects them; and how far to the right of where they
            // face the gun points, and the body is turned.
            if (!who || !who->ai) Reply(c, "fail", "no such AI");
            else {
                if (!c.Text("x").empty() || !c.Text("z").empty()) {
                    if (c.Number("keep", 0) <= 0) lean::Look(*who, game::Time(world), true);
                    lean::Want(*who, {c.Number("x", 0), c.Number("z", 0)});
                }
                const neoai::Vec3 ahead = game::Forward(who->actor);
                const float yaw = std::atan2(ahead.y, ahead.x);
                const neoai::Vec3 gun = game::WeaponDirection(who->actor);
                const auto turned = [&](float to) { return std::remainder(to - yaw, 6.2831853f) * 57.29578f; };
                // The body blueprints have their mesh a quarter turn to the left.
                const float body = static_cast<float>(who->actor->Mesh->K2_GetComponentRotation().Yaw) / 57.29578f + 1.5707963f;
                lean::Points upright, leaned;
                const bool known = lean::Leaned(*who, lean::Amount{}, upright) && lean::Leaned(*who, lean::Now(*who), leaned);
                const neoai::Vec3 eyes = lean::ToLocal(game::Eyes(who->actor), game::Location(who->actor), yaw);
                Reply(c, "ok", "x=%.1f z=%.1f known=%d there=%d eyes=%.1f,%.1f,%.1f expected=%.1f,%.1f,%.1f gun=%.0f body=%.0f",
                      who->lean.x, who->lean.z, static_cast<int>(known),
                      static_cast<int>(lean::Settled(*who, game::Time(world), 0.2)), eyes.x - upright.eye.x,
                      eyes.y - upright.eye.y, eyes.z - upright.eye.z, leaned.eye.x - upright.eye.x,
                      leaned.eye.y - upright.eye.y, leaned.eye.z - upright.eye.z, turned(std::atan2(gun.y, gun.x)),
                      turned(body));
            }
        } else if (c.verb == "parity") {
            // What officers and suspects are to have alike, and how somebody is crouched.
            if (!who || !who->ai) Reply(c, "fail", "no such AI");
            else {
                const SDK::UCharacterHealthComponent* pool = who->actor->CharacterHealth;
                // The game's own question before any gas does anything.
                using HurtsFn = bool(__fastcall*)(const void* self, const void* damageType);
                const auto hurts = (*reinterpret_cast<const HurtsFn* const*>(who->actor))[0xF30 / 8];
                const auto* style = static_cast<SDK::ACyberneticCharacter*>(who->actor)->MoveStyle;
                const auto bone = [&](const wchar_t* name) {
                    return game::ToCore(who->actor->Mesh->GetSocketLocation(game::MakeName(name)));
                };
                const neoai::Vec3 head = bone(L"head"), hips = bone(L"pelvis"), left = bone(L"foot_LE"),
                                  right = bone(L"foot_RI");
                const float floor = std::min(left.z, right.z);
                const neoai::Vec3 gun = game::WeaponDirection(who->actor), facing = game::Forward(who->actor);
                Reply(c, "ok",
                      "health=%.0f max=%.0f gas=%d flashproof=%d stunned=%d flashed=%d style=%s overriding=%d "
                      "hold=%d animated=%d crouch=%.2f head=%.0f hips=%.0f gunoff=%.0f speed=%.0f montage=%s",
                      game::IsAlive(pool) ? pool->Resource : -1.0f, game::IsAlive(pool) ? pool->MaxResource : -1.0f,
                      static_cast<int>(hurts(who->actor, SDK::UCSGasDamageType::GetDefaultObj())),
                      static_cast<int>(parity::FlashProof(who->actor)), static_cast<int>(who->actor->IsStunned()),
                      static_cast<int>(who->Blinded()),
                      game::IsAlive(style) ? style->ActiveMoveStyle.Name.ToString().c_str() : "-",
                      game::IsAlive(style) ? static_cast<int>(style->bIsOverriding) : -1,
                      static_cast<int>(crouch::Holding(*who)), static_cast<int>(who->lean.animated), who->lean.crouch,
                      head.z - floor, hips.z - floor,
                      std::remainder(std::atan2(gun.y, gun.x) - std::atan2(facing.y, facing.x), 6.2831853f) * 57.29578f,
                      std::hypot(who->velocity.x, who->velocity.y),
                      game::IsAlive(who->actor->GetCurrentMontage()) ? game::Name(who->actor->GetCurrentMontage()).c_str()
                                                                     : "-");
            }
        } else if (c.verb == "aim") {
            // As an ImproveAim verdict does: the sights come up and stay for so long.
            if (!who || !who->ai) Reply(c, "fail", "no such AI");
            else {
                who->aimUntil = game::Time(world) + c.Number("seconds", 3.0f);
                Reply(c, "ok", "aiming");
            }
        } else if (c.verb == "stun") {
            if (!who) Reply(c, "fail", "no such character");
            else {
                const std::string type = c.Text("type", "flash");
                struct Stunned {
                    SDK::AReadyOrNotCharacter* who;
                    SDK::EStunType type;
                    float seconds;
                } stunned{who->actor, SDK::EStunType::ST_Flash, c.Number("seconds", 5.0f)};
                if (type == "gas") stunned.type = SDK::EStunType::ST_Gassed;
                else if (type == "sting") stunned.type = SDK::EStunType::ST_Stung;
                else if (type == "beanbag") stunned.type = SDK::EStunType::ST_Beanbag;
                else if (type == "taser") stunned.type = SDK::EStunType::ST_Tased;
                else if (type == "pepper") stunned.type = SDK::EStunType::ST_Pepperspray;
                AsTheGame(
                    [](void* context) {
                        auto* s = static_cast<Stunned*>(context);
                        s->who->StartStun(s->type, s->who, s->seconds);
                    },
                    &stunned);
                Reply(c, "ok", "stunned=%d flashed=%d", static_cast<int>(who->actor->IsStunned()),
                      static_cast<int>(who->Blinded()));
            }
        } else if (c.verb == "character") {
            // Who NeoAI takes them for. faction= (part of its name) and skill=0..4 make them
            // somebody else; drugged=, firm= and caught= (0..1) then change that one.
            if (!who || !who->ai) Reply(c, "fail", "no such AI");
            else {
                const std::string wanted = c.Text("faction");
                neoai::Faction faction = who->traits.faction;
                for (int i = 0; i < neoai::kFactions && !wanted.empty(); ++i) {
                    const auto one = static_cast<neoai::Faction>(i);
                    if (std::string(neoai::FactionName(one)).find(wanted) != std::string::npos) faction = one;
                }
                const int skill = std::clamp(static_cast<int>(c.Number("skill", static_cast<float>(who->skill))), 0, 4);
                if (!wanted.empty() || skill != static_cast<int>(who->skill)) {
                    identity::Stage(*who, faction, static_cast<neoai::Skill>(skill));
                }
                neoai::Traits& t = who->traits;
                const neoai::Traits was = t;
                t.drugged = c.Number("drugged", t.drugged ? 1.0f : 0.0f) != 0;
                t.standsFirm = c.Number("firm", t.standsFirm);
                if (t.drugged != was.drugged || t.standsFirm != was.standsFirm) {
                    who->who.staged = true;
                }
                std::string row = who->who.table + "/" + who->who.row, name = neoai::FactionName(t.faction);
                std::replace(row.begin(), row.end(), ' ', '_');
                std::replace(name.begin(), name.end(), ' ', '_');
                Reply(c, "ok",
                      "faction=%s row=%s skill=%d drugged=%d will=%d firm=%.2f mood=%.2f commander=%d "
                      "settled=%d aim=%.2f notice=%.2f under=%d shrugged=%d",
                      name.c_str(), row.c_str(), static_cast<int>(who->skill), static_cast<int>(t.drugged),
                      static_cast<int>(t.will), t.standsFirm, who->who.mood,
                      static_cast<int>(who->who.commander), static_cast<int>(who->who.settled), who->aim.built,
                      who->noticeSeconds, static_cast<int>(who->duel.under), static_cast<int>(who->shrugged));
            }
        } else if (c.verb == "bang") {
            // Sets off a flashbang from somebody's kit at pos=, as thrown by who=.
            neoai::Vec3 to;
            SDK::TArray<SDK::AActor*> found;
            SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::ABaseGrenade::StaticClass(), &found);
            SDK::ABaseGrenade* grenade = nullptr;
            for (int i = 0; i < found.Num() && !grenade; ++i) {
                auto* g = static_cast<SDK::ABaseGrenade*>(found[i]);
                if (game::IsAlive(g) && g->Type == SDK::EGrenadeType::Flashbang && !g->bDetonationEffectsPlayed) {
                    grenade = g;
                }
            }
            if (!who || !ReadPoint(c, "pos", to)) Reply(c, "fail", "need who= and pos=x,y,z");
            else if (!grenade) Reply(c, "fail", "no flashbang among %d grenades", found.Num());
            else {
                grenade->K2_DetachFromActor(SDK::EDetachmentRule::KeepWorld, SDK::EDetachmentRule::KeepWorld,
                                            SDK::EDetachmentRule::KeepWorld);
                grenade->K2_SetActorLocation(game::ToGame(to), false, nullptr, true);
                grenade->ThrownBy = who->actor;
                AsTheGame([](void* context) { static_cast<SDK::ABaseGrenade*>(context)->Detonate(); }, grenade);
                Reply(c, "ok", "bang at %.0f,%.0f,%.0f", to.x, to.y, to.z);
            }
        } else if (c.verb == "walk") {
            // A move order of somebody else's, over whatever they are doing: to a place they
            // can get to, min= to max= cm off.
            SDK::AController* controller = who ? who->actor->Controller : nullptr;
            if (!who || !who->ai || !game::IsA(controller, SDK::AAIController::StaticClass())) {
                Reply(c, "fail", "need an AI who=");
                return true;
            }
            // A held character is stopped every frame: let go of them, but not of a stance.
            if (const auto held = g_held.find(KeyOf(*who)); held != g_held.end()) {
                Held stance;
                stance.crouch = held->second.crouch;
                stance.crouchSet = held->second.crouchSet;
                stance.stress = held->second.stress;
                stance.suppression = held->second.suppression;
                if (stance.crouchSet) held->second = stance;
                else g_held.erase(held);
            }
            auto* ai = static_cast<SDK::AAIController*>(controller);
            const float least = c.Number("min", 500.0f), most = c.Number("max", 2000.0f);
            auto result = SDK::EPathFollowingRequestResult::Failed;
            neoai::Vec3 to{};
            int asked = 0;
            // to=x,y,z: there and nowhere else.
            if (ReadPoint(c, "to", to)) {
                result = ai->MoveToLocation(game::ToGame(to), 30.0f, false, true, true, true, {}, true);
                asked = 12;
            }
            for (int i = 0; i < 200 && asked < 12 && result != SDK::EPathFollowingRequestResult::RequestSuccessful; ++i) {
                SDK::FVector out{};
                if (!SDK::UNavigationSystemV1::K2_GetRandomReachablePointInRadius(world, game::ToGame(who->location),
                                                                                  &out, most, nullptr, {})) {
                    continue;
                }
                to = game::ToCore(out);
                if (game::Distance(to, who->location) < least) continue;
                // Should the move under way not give up its place, it is stopped first.
                if (++asked > 6) ai->StopMovement();
                result = ai->MoveToLocation(out, 30.0f, false, true, true, true, {}, true);
            }
            if (result == SDK::EPathFollowingRequestResult::RequestSuccessful) {
                Reply(c, "ok", "result=%d pos=%.0f,%.0f,%.0f asked=%d", static_cast<int>(result), to.x, to.y, to.z, asked);
            } else {
                SDK::ACyberneticController* brain = BrainOf(*who);
                const SDK::UObject* doing = brain ? brain->CurrentActivity : nullptr;
                Reply(c, "fail", "no move taken: asked=%d result=%d status=%d activity=%s", asked,
                      static_cast<int>(result), static_cast<int>(ai->GetMoveStatus()),
                      doing ? game::ClassName(doing).c_str() : "-");
            }
        } else {
            return false;
        }
    }
    return true;
}

// The grenades and launchers in somebody's kit, by class, or "-".
std::string Throwables(const Agent& agent) {
    std::string out;
    const SDK::UInventoryComponent* inventory = game::IsAlive(agent.actor) ? agent.actor->InventoryComp : nullptr;
    if (!game::IsAlive(inventory)) return "-";
    const int count = std::min(inventory->InventoryItems.Num(), 32);
    for (int i = 0; i < count; ++i) {
        SDK::ABaseItem* item = inventory->InventoryItems[i];
        if (!game::IsAlive(item) || !(game::IsA(item, SDK::ABaseGrenade::StaticClass()) ||
                                      game::IsA(item, SDK::AGrenadeLauncher::StaticClass()))) {
            continue;
        }
        out += (out.empty() ? "" : ",") + game::ClassName(item);
    }
    return out.empty() ? "-" : out;
}

// The mission roster entry an AI came from, or "-".
std::string RowText(const Agent& agent) {
    std::string out;
    if (game::IsAlive(agent.actor)) {
        for (const std::string& row : kit::RosterRows(agent)) out += (out.empty() ? "" : ",") + row;
    }
    return out.empty() ? "-" : out;
}

// True when the command is finished.
bool OfficerVerb(SDK::UWorld* world, const Command& c);  // at the end

bool Run(SDK::UWorld* world, Roster* roster, const Command& c) {
    SDK::APlayerController* pc = Controller(world);
    if (c.verb == "open") {
        const std::wstring command = L"open " + Wide(c.Text("map"));
        SDK::UKismetSystemLibrary::ExecuteConsoleCommand(world, SDK::FString(command.c_str()), pc);
        Reply(c, "ok", "opening %s", c.Text("map").c_str());
        return true;
    }
    if (c.verb == "world") {
        Reply(c, "ok", "world=%s live=%d characters=%zu", game::Name(world).c_str(), roster != nullptr,
              roster ? roster->All().size() : 0);
        return true;
    }
    if (c.verb == "difficulty") {  // in the menus too; set= chooses one, without writing it to a save
        SDK::UDifficultySubsystem* subsystem = game::Difficulties();
        if (!subsystem) {
            Reply(c, "fail", "no difficulty settings");
            return true;
        }
        if (const std::string set = c.Text("set"); !set.empty()) {
            SDK::FGameplayTag tag{};
            tag.TagName = game::MakeName(Wide(set).c_str());
            subsystem->SetDifficulty(tag, false, true);
        }
        const SDK::TArray<SDK::FGameplayTag> all = subsystem->GetOrderedDifficulties(true);
        for (int i = 0; i < all.Num() && i < 16; ++i) {
            std::string name = "-";
            bool hidden = false;
            for (const auto& entry : subsystem->DifficultyDataMap) {
                if (entry.Key().TagName != all[i].TagName) continue;
                name = SDK::UKismetTextLibrary::Conv_TextToString(entry.Value().DifficultyName).ToString();
                hidden = entry.Value().bIsHidden;
            }
            std::replace(name.begin(), name.end(), ' ', '_');
            Reply(c, "item", "tag=%s hidden=%d name=%s", all[i].TagName.ToString().c_str(), static_cast<int>(hidden),
                  name.c_str());
        }
        Reply(c, "ok", "tag=%s asked=%s", game::DifficultyTag().c_str(),
              subsystem->GetCurrentDifficulty().TagName.ToString().c_str());
        return true;
    }
    if (!roster) {
        Reply(c, "fail", "not in a mission");
        return true;
    }

    if (c.verb == "list") {
        for (const Agent* agent : roster->All()) {
            SDK::ABaseMagazineWeapon* weapon = agent->actor->GetEquippedWeapon();
            const bool armed = game::IsAlive(weapon);
            const char* role = agent->role == neoai::Role::Suspect ? "suspect"
                               : agent->role == neoai::Role::Swat  ? "swat"
                               : agent->role == neoai::Role::Player ? "player"
                                                                    : "civilian";
            Reply(c, "item",
                  "id=%d role=%s ai=%d armed=%d weapon=%s archetype=%s down=%d pos=%.0f,%.0f,%.0f carries=%s row=%s",
                  agent->index, role, agent->ai, armed, armed ? game::ClassName(weapon).c_str() : "-",
                  agent->archetype.empty() ? "-" : agent->archetype.c_str(), agent->down, agent->location.x,
                  agent->location.y, agent->location.z, Throwables(*agent).c_str(), RowText(*agent).c_str());
        }
        Reply(c, "ok", "characters=%zu", roster->All().size());
        return true;
    }
    if (c.verb == "navsample") {
        // around=: near that one only, else near everybody.
        const std::string around = c.Text("around");
        SampleNavigation(world, *roster, static_cast<int>(c.Number("count", 400)), c.Number("radius", 6000),
                         around.empty() ? nullptr : Named(*roster, around));
        Reply(c, "ok", "points=%zu", g_points.size());
        return true;
    }
    if (c.verb == "scan") {
        Scan(world, *roster, c);
        return true;
    }
    if (c.verb == "mark") {  // names what follows in the log, for the analyzers
        Reply(c, "ok", "mark=%s", c.Text("label").c_str());
        return true;
    }
    if (c.verb == "master") {  // what the master switch key does
        director::SetMaster(c.Number("on", 1) > 0);
        Reply(c, "ok", "master=%d", static_cast<int>(c.Number("on", 1) > 0));
        return true;
    }
    if (c.verb == "squad") {  // codename, queue place and weapons of each SWAT member
        const std::vector<std::string> lines = orders::Squad(world);
        for (const std::string& line : lines) Reply(c, "item", "%s", line.c_str());
        Reply(c, "ok", "members=%zu", lines.size());
        return true;
    }
    if (c.verb == "facewall" || c.verb == "lowready") return LowReady(world, *roster, c);
    if (c.verb == "screens") {  // the controls screen's member keys, and the squad list's names
        const std::string act = c.Text("do", "keys");
        const std::vector<std::string> lines =
            orders::Screens(world, act, static_cast<int>(c.Number("member", 0)), c.Text("key", "F7"));
        for (const std::string& line : lines) Reply(c, "item", "%s", line.c_str());
        Reply(c, lines.empty() ? "fail" : "ok", "%s", act.c_str());
        return true;
    }
    if (c.verb == "menu") {  // presses the menu's keys, and lists the page it shows
        const std::string act = c.Text("do", "show");
        bool done = true;
        if (act == "member") done = orders::PressMember(world, static_cast<int>(c.Number("pos", 0)));
        else if (act == "team") done = orders::PressTeam(world, static_cast<int>(c.Number("team", 5)));
        else if (act == "back") done = orders::PressBack(world);
        else if (act == "line") done = orders::PressLine(world, static_cast<int>(c.Number("line", 1)));
        else if (act == "queue") done = orders::PressLine(world, static_cast<int>(c.Number("line", 1)), true);
        else if (act == "close") done = orders::CloseMenu(world);
        else if (act == "open") done = orders::PressOpen(world);  // the game's own button
        else if (act == "fault") orders::FaultNext();  // the next member page faults half-way
        else if (act == "flash") {
            for (const std::string& line : orders::Flash(world)) Reply(c, "item", "%s", line.c_str());
        } else if (act != "show") done = false;
        for (const std::string& line : orders::Menu(world)) Reply(c, "item", "%s", line.c_str());
        Reply(c, done ? "ok" : "fail", "%s", act.c_str());
        return true;
    }
    if (c.verb == "arena") return FindArena(world, *roster, c);
    if (c.verb == "swing") return Swing(world, *roster, c);
    if (c.verb == "probe") {
        Probe(world, *roster, c);
        return true;
    }
    if (c.verb == "trigger") return Pull(world, *roster, c);
    if (c.verb == "use") return HoldUse(world, *roster, c);
    if (c.verb == "zipcuffs") {
        Agent* player = Player(*roster);
        if (!player) {
            Reply(c, "fail", "no player");
            return true;
        }
        AsTheGame([](void* context) { static_cast<SDK::APlayerCharacter*>(context)->EquipZipcuffs(); },
                  player->actor);
        Reply(c, "ok", "taken out");
        return true;
    }
    if (c.verb == "pose") {  // who=: kept posed off screen too, so their gun can be measured there
        Agent* who = Named(*roster, c.Text("who", "player"));
        if (!who || !game::IsAlive(who->actor->Mesh)) {
            Reply(c, "fail", "no such character");
            return true;
        }
        who->actor->Mesh->VisibilityBasedAnimTickOption =
            SDK::EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        who->actor->Mesh->bEnableUpdateRateOptimizations = false;
        Reply(c, "ok", "posed");
        return true;
    }
    if (c.verb == "status") {
        Agent* who = Named(*roster, c.Text("who", "player"));
        if (!who) {
            Reply(c, "fail", "no such character");
            return true;
        }
        static const SDK::FName head = game::MakeName(L"head"), foot = game::MakeName(L"foot_LE");
        auto* mesh = who->actor->Mesh;
        const float tall = game::IsAlive(mesh)
                               ? game::ToCore(mesh->GetSocketLocation(head)).z - game::ToCore(mesh->GetSocketLocation(foot)).z
                               : 0.0f;
        const neoai::Vec3 v = game::Velocity(who->actor);
        const bool cowering = who->role == neoai::Role::Civilian &&
                              who->actor->IsTableMontagePlayingByName(game::MakeName(L"tp_civ_cower"));
        // How the game holds their gun: lowered or raised for what is near it, and where it points.
        auto* gun = who->actor->GetEquippedWeapon();
        float lowRange = -1, pitch = 0;
        if (game::IsAlive(gun)) {
            lowRange = gun->GetLowReadyRange();
            if (game::IsAlive(gun->BulletSpawn)) {
                const neoai::Vec3 ahead = game::ToCore(gun->BulletSpawn->GetForwardVector());
                pitch = std::atan2(ahead.z, std::hypot(ahead.x, ahead.y)) * 57.29578f;
            }
        }
        // What is in front of their right shoulder, at a standing gun's height and lower down.
        const float yaw = static_cast<float>(who->actor->K2_GetActorRotation().Yaw) * kRadians;
        const neoai::Vec3 facing{std::cos(yaw), std::sin(yaw), 0};
        const auto clear = [&](float height) {
            const neoai::Vec3 from{who->location.x - facing.y * 18, who->location.y + facing.x * 18,
                                   who->location.z - kHalfHeight + height};
            SDK::FHitResult hit{};
            const neoai::Vec3 to{from.x + facing.x * 200, from.y + facing.y * 200, from.z};
            return game::LineHit(world, from, to, who->actor, nullptr, hit) ? hit.Distance : 200.0f;
        };
        // What the animation makes of it: whether it holds the gun down, and how much it aims.
        std::string anim = "-";
        const auto read = [&](auto* body) {
            char text[120];
            snprintf(text, sizeof text, "down:%d,lowered:%d,offset:%d,alpha:%.1f/%.1f,pose:%.1f,strafe:%d",
                     static_cast<int>(body->bWeaponDown), static_cast<int>(body->bIsLoweredSet),
                     static_cast<int>(body->bEnableAimOffset), body->AimOffsetAlpha, body->FinalAimOffsetAlpha,
                     body->WeaponOverridePoseAlpha, static_cast<int>(body->bIsStrafing));
            anim = text;
        };
        if (game::IsAlive(who->actor->Mesh)) {
            SDK::UAnimInstance* body = who->actor->Mesh->GetAnimInstance();
            if (game::IsAlive(body) && body->IsA(SDK::URoNAnimInstance_HumanBase_V2::StaticClass())) {
                read(static_cast<SDK::URoNAnimInstance_HumanBase_V2*>(body));
            } else if (game::IsAlive(body) && body->IsA(SDK::URoNAnimInstance_HumanBase::StaticClass())) {
                read(static_cast<SDK::URoNAnimInstance_HumanBase*>(body));
            }
        }
        // With at=: how many degrees their gun is from pointing at it, up and down as well.
        float gunOff = -1;
        neoai::Vec3 aimedAt;
        if (!c.Text("at").empty() && ReadTarget(*roster, c, "at", aimedAt) && game::IsAlive(gun) &&
            game::IsAlive(gun->BulletSpawn)) {
            const neoai::Vec3 from = game::ToCore(gun->BulletSpawn->K2_GetComponentLocation());
            const neoai::Vec3 ahead = game::ToCore(gun->BulletSpawn->GetForwardVector());
            const float x = aimedAt.x - from.x, y = aimedAt.y - from.y, z = aimedAt.z - from.z;
            const float length = std::sqrt(x * x + y * y + z * z);
            if (length > 1.0f) {
                const float cosine = (x * ahead.x + y * ahead.y + z * ahead.z) / length;
                gunOff = std::acos(std::clamp(cosine, -1.0f, 1.0f)) * 57.29578f;
            }
        }
        Reply(c, "ok",
              "crouch=%d cower=%d speed=%.0f tall=%.0f pos=%.0f,%.0f,%.0f relevant=%d yaw=%.0f "
              "lowdown=%d lowup=%d lowrange=%.0f pitch=%.0f clear135=%.0f clear105=%.0f strafing=%d anim=%s gunoff=%.0f",
              static_cast<int>(game::Crouched(who->actor)), static_cast<int>(cowering), std::hypot(v.x, v.y), tall,
              who->location.x, who->location.y, who->location.z, static_cast<int>(game::Awake(world, who->actor)),
              who->actor->K2_GetActorRotation().Yaw, static_cast<int>(who->actor->bLowReadyPointDown),
              static_cast<int>(who->actor->bLowReadyPointUp), lowRange, pitch, clear(135), clear(105),
              static_cast<int>(static_cast<SDK::ACyberneticCharacter*>(who->actor)->bIsStrafing), anim.c_str(),
              gunOff);
        return true;
    }
    // The game's own clock and frame count: a game in the background runs slowly, and what is
    // timed against it then says nothing.
    if (c.verb == "clock") {
        Reply(c, "ok", "time=%.3f frames=%lld", game::Time(world),
              static_cast<long long>(SDK::UKismetSystemLibrary::GetFrameCount()));
        return true;
    }
    if (c.verb == "park") {
        std::set<int> keep;
        const std::string list = c.Text("keep");
        for (std::size_t from = 0; from < list.size();) {
            std::size_t to = list.find(',', from);
            if (to == std::string::npos) to = list.size();
            keep.insert(std::atoi(list.substr(from, to - from).c_str()));
            from = to + 1;
        }
        int parked = 0;
        for (Agent* agent : roster->All()) {
            if (agent->ai && !keep.count(agent->index)) Park(*agent, parked++);
        }
        Reply(c, "ok", "parked=%d", parked);
        return true;
    }
    if (c.verb == "place") {
        if (!g_search.active) StartSearch(*roster, c);
        const bool done = ContinueSearch(world, *roster, c);
        if (done) g_search.active = false;
        return done;
    }
    if (c.verb == "mission") {
        // Whether the mission still runs: once it is over the game takes every AI out of play,
        // and they refuse activities and do not fire.
        SDK::AGameStateBase* state = SDK::UGameplayStatics::GetGameState(world);
        if (!game::IsAlive(state) || !game::IsA(state, SDK::AReadyOrNotGameState::StaticClass())) {
            Reply(c, "fail", "no game state");
            return true;
        }
        const SDK::EMatchState match = static_cast<SDK::AReadyOrNotGameState*>(state)->MatchState;
        Reply(c, "ok", "state=%d over=%d", static_cast<int>(match),
              static_cast<int>(match >= SDK::EMatchState::MS_RoundEnded));
        return true;
    }
    if (c.verb == "totals") {  // the mission's score as the game has it
        struct Totals {
            int score = 0, pool = 0, penalties = 0, reported = 0, arrested = 0, killed = 0, suspects = 0;
            int civReported = 0, injured = 0, civKilled = 0, civArrested = 0, civilians = 0;
        } totals;
        // As the game's own: the counts pass through the mod's hooks.
        AsTheGame([](void* context) {
            auto& t = *static_cast<Totals*>(context);
            SDK::AScoringManager* manager = SDK::AScoringManager::Get();
            if (!game::IsAlive(manager)) return;
            manager->GetTotalScore(&t.score, true);
            manager->GetTotalScorePool(&t.pool);
            const auto penalties = manager->GetPenaltyScoreGroups();
            for (int i = 0; i < penalties.Num(); ++i) t.penalties += penalties[i].PenaltyCount;
            SDK::AScoringManager::GetSuspectCount(&t.reported, &t.arrested, &t.killed, &t.suspects);
            SDK::AScoringManager::GetCivilianCount(&t.civReported, &t.injured, &t.civKilled, &t.civArrested,
                                                   &t.civilians);
        }, &totals);
        SDK::AScoringManager* manager = SDK::AScoringManager::Get();
        if (game::IsAlive(manager)) {
            const auto penalties = manager->GetPenaltyScoreGroups();
            for (int i = 0; i < penalties.Num(); ++i) {
                if (penalties[i].PenaltyCount > 0) {
                    Reply(c, "item", "penalty=%s score=%d count=%d", Words(penalties[i].GroupName).c_str(),
                          penalties[i].Score, penalties[i].PenaltyCount);
                }
            }
        }
        Reply(c, "ok",
              "score=%d pool=%d penalties=%d suspects=%d arrested=%d killed=%d reported=%d civilians=%d "
              "civarrested=%d civkilled=%d injured=%d",
              totals.score, totals.pool, totals.penalties, totals.suspects, totals.arrested, totals.killed,
              totals.reported, totals.civilians, totals.civArrested, totals.civKilled, totals.injured);
        return true;
    }
    if (c.verb == "god") {  // the player's, or who='s
        Agent* who = Named(*roster, c.Text("who", "player"));
        if (!who) {
            Reply(c, "fail", "no such character");
            return true;
        }
        who->actor->bGodMode = c.Number("on", 1) > 0;
        Reply(c, "ok", "god=%d", static_cast<int>(who->actor->bGodMode));
        return true;
    }
    if (c.verb == "release") {
        g_held.clear();
        Reply(c, "ok", "released");
        return true;
    }
    if (Tactical(world, *roster, c)) return true;
    if (bool finished = true; Situation(world, *roster, c, finished)) return finished;
    if (OfficerVerb(world, c)) return true;

    Agent* who = Named(*roster, c.Text("who", c.Text("shooter").c_str()));
    if (!who) {
        Reply(c, "fail", "no such character");
        return true;
    }
    Held& held = g_held[KeyOf(*who)];
    if (c.verb == "motion") {
        const std::string mode = c.Text("mode", "strafe");
        held.walk = false;
        if (mode == "walk") {  // at a steady speed= towards at= or to=x,y,z
            neoai::Vec3 to{};
            const bool given = ReadPoint(c, "to", to);
            const Agent* at = given ? nullptr : Named(*roster, c.Text("at"));
            if (!given && !at) {
                Reply(c, "fail", "need at= or to=");
                return true;
            }
            if (at) to = at->location;
            const float dx = to.x - who->location.x, dy = to.y - who->location.y;
            const float length = std::max(std::hypot(dx, dy), 1.0f);
            const float speed = c.Number("speed", 200.0f);
            held.walk = true;
            held.walkX = dx / length * speed;
            held.walkY = dy / length * speed;
        }
        held.strafe = mode == "strafe";
        if (!held.strafe && !held.walk && who->role == neoai::Role::Player &&
            game::IsAlive(who->actor->CharacterMovement)) {
            who->actor->CharacterMovement->Velocity.X = who->actor->CharacterMovement->Velocity.Y = 0;
        }
        held.period = c.Number("period", 1.5f);
        held.scale = c.Number("scale", 1.0f);
        held.since = 0;
        Reply(c, "ok", "strafe=%d walk=%d", held.strafe, held.walk);
    } else if (c.verb == "hold") {
        held.hold = c.Number("on", 1) > 0;
        held.focus = kNoFocus;
        Reply(c, "ok", "hold=%d", held.hold);
    } else if (c.verb == "set") {
        held.stress = c.Number("stress", held.stress);
        held.suppression = c.Number("suppression", held.suppression);
        held.health = c.Number("health", held.health);
        held.morale = c.Number("morale", held.morale);
        held.nerve = c.Number("nerve", held.nerve);
        // The character's own too: what NeoAI reads of it is read again every frame. Written to
        // the pool itself: the game's DecreaseHealth faults on someone who has never been hit.
        // Never on the dead: bringing the player back would hide that the mission has ended.
        if (const float share = c.Number("health", -1.0f); share >= 0 && !who->down) {
            SDK::UCharacterHealthComponent* pool = who->actor->CharacterHealth;
            if (game::IsAlive(pool) && pool->MaxResource > 0) {
                if (share >= 1 && pool->Resource < pool->MaxResource) who->actor->ResetHealth();  // what bleeds too
                pool->Resource = pool->MaxResource * std::clamp(share, 0.05f, 1.0f);
            }
        }
        // max= makes the pool that large and full, so that rounds can be measured on somebody
        // they do not put down.
        if (const float max = c.Number("max", 0); max > 0 && !who->down && game::IsAlive(who->actor->CharacterHealth)) {
            who->actor->CharacterHealth->MaxResource = max;
            who->actor->CharacterHealth->Resource = max;
        }
        // crouch=1 or 0 holds the stance, crouch=free lets it go.
        if (const std::string crouch = c.Text("crouch"); !crouch.empty()) {
            held.crouchSet = crouch != "free";
            held.crouch = crouch == "1";
            if (!held.crouchSet && game::IsAlive(who->actor)) who->actor->bIsCrouching = false;
        }
        // selector=auto or single: the fire selector of the weapon in hand.
        if (const std::string selector = c.Text("selector"); !selector.empty() && game::IsAlive(who->actor)) {
            if (SDK::ABaseMagazineWeapon* weapon = who->actor->GetEquippedWeapon(); game::IsAlive(weapon)) {
                weapon->CurrentFireMode = selector == "auto" ? SDK::EFireMode::FM_Auto : SDK::EFireMode::FM_Single;
            }
        }
        // cower=1 or 0: the montage the game has for a cowering civilian.
        if (const std::string cower = c.Text("cower"); !cower.empty() && game::IsAlive(who->actor)) {
            static const SDK::FName name = game::MakeName(L"tp_civ_cower");
            if (cower == "1") who->actor->PlayMontageFromTableByName(name);
            else who->actor->StopTPMontageFromTable(name, 0.3f);
        }
        // uecrouch=1 or 0: the engine's own crouch, to compare with the flag above.
        if (const std::string crouch = c.Text("uecrouch"); !crouch.empty() && game::IsAlive(who->actor)) {
            if (crouch == "1") who->actor->Crouch(false);
            else who->actor->UnCrouch(false);
        }
        // aim=1 holds the sights up, aim=0 lowers them and lets go.
        if (const std::string aim = c.Text("aim"); !aim.empty()) {
            held.aim = aim == "1" ? 1 : 0;
        }
        Reply(c, "ok", "stress=%.2f suppression=%.2f crouch=%s", held.stress, held.suppression,
              held.crouchSet ? (held.crouch ? "1" : "0") : "free");
    } else if (c.verb == "holster") {
        // Empty hands without being disarmed, which makes a suspect give up.
        if (game::IsAlive(who->actor->InventoryComp)) who->actor->InventoryComp->HolsterEquippedItem(true);
        Reply(c, "ok", "held=%s", game::ClassName(who->actor->GetEquippedItem()).c_str());
    } else if (c.verb == "disarm") {
        if (game::IsAlive(who->actor->InventoryComp)) who->actor->InventoryComp->DestroyAllEquippedItems();
        Reply(c, "ok", "held=%s", game::ClassName(who->actor->GetEquippedItem()).c_str());
    } else if (c.verb == "arm") {
        std::string why;
        SDK::ABaseWeapon* weapon = Arm(world, who->actor, c.Text("folder", "revised"), c.Text("weapon"), why);
        if (!weapon) Reply(c, "fail", "%s", why.c_str());
        else {
            const int magazines = game::IsA(weapon, SDK::ABaseMagazineWeapon::StaticClass())
                                      ? kit::Refill(static_cast<SDK::ABaseMagazineWeapon*>(weapon))
                                      : 0;
            Reply(c, "ok", "weapon=%s magazines=%d", game::ClassName(weapon).c_str(), magazines);
        }
    } else if (c.verb == "fit") {
        // The first part the weapon in hand takes whose class name holds part=.
        SDK::ABaseMagazineWeapon* weapon = who->actor->GetEquippedWeapon();
        const std::string wanted = c.Text("part");
        std::string fitted;
        if (game::IsAlive(weapon) && !wanted.empty()) {
            for (auto* list : {&weapon->AvailableMuzzleAttachments, &weapon->AvailableOverbarrelAttachments,
                               &weapon->AvailableUnderbarrelAttachments, &weapon->AvailableIlluminatorAttachments}) {
                for (int i = 0; fitted.empty() && i < list->Num(); ++i) {
                    SDK::UClass* type = SDK::UKismetSystemLibrary::LoadClassAsset_Blocking((*list)[i]);
                    if (!type || !neoai::names::Has(game::Name(type), wanted)) continue;
                    weapon->AddAttachment(type, true);
                    fitted = game::Name(type);
                }
            }
        }
        Reply(c, fitted.empty() ? "fail" : "ok", "%s", fitted.empty() ? "no such part for it" : ("part=" + fitted).c_str());
    } else if (c.verb == "refill") {
        SDK::ABaseMagazineWeapon* weapon = who->actor->GetEquippedWeapon();
        if (!game::IsAlive(weapon)) Reply(c, "fail", "no weapon");
        else Reply(c, "ok", "magazines=%d", kit::Refill(weapon));
    } else if (c.verb == "down") {
        // Dead, or with how=incap only unable to get up.
        if (c.Text("how", "kill") == "incap") who->actor->Incapacitate();
        else who->actor->Kill();
        Reply(c, "ok", "down");
    } else if (c.verb == "wayto") {  // who= pos=: the way the navmesh gives them there
        neoai::Vec3 to;
        if (!who || !ReadPoint(c, "pos", to)) {
            Reply(c, "fail", "need who= and pos=x,y,z");
        } else {
            neoai::Vec3 from = who->location;
            from.z -= kHalfHeight;
            SDK::UNavigationPath* way = SDK::UNavigationSystemV1::FindPathToLocationSynchronously(
                world, game::ToGame(from), game::ToGame({to.x, to.y, to.z - kHalfHeight}), who->actor, {});
            if (!game::IsAlive(way)) {
                Reply(c, "fail", "no path");
            } else {
                for (int i = 0; i < way->PathPoints.Num(); ++i) {
                    const neoai::Vec3 point = game::ToCore(way->PathPoints[i]);
                    Reply(c, "item", "pos=%.0f,%.0f,%.0f", point.x, point.y, point.z);
                }
                Reply(c, "ok", "valid=%d partial=%d", way->IsValid() ? 1 : 0, way->IsPartial() ? 1 : 0);
            }
        }
    } else {
        Reply(c, "fail", "unknown verb %s", c.verb.c_str());
    }
    return true;
}

// What each officer is at, what there is to secure, the ways between rooms with no door, and
// the Deploy Shield order. False: not one of these.
bool OfficerVerb(SDK::UWorld* world, const Command& c) {
    if (c.verb == "officers" || c.verb == "securables" || c.verb == "openings" || c.verb == "looked") {
        const std::vector<std::string> lines = c.verb == "officers"     ? officers::Report(world)
                                               : c.verb == "securables" ? officers::Securables(world)
                                               : c.verb == "looked"     ? officers::Looked(world)
                                                                        : officers::Openings(world);
        for (const std::string& line : lines) Reply(c, "item", "%s", line.c_str());
        Reply(c, "ok", "count=%zu", lines.size());
    } else if (c.verb == "things") {  // the meshes standing in room= (an id of "rooms"), to tell which room it is
        const int wanted = static_cast<int>(c.Number("room", -1));
        SDK::TArray<SDK::AActor*> found;
        SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::AStaticMeshActor::StaticClass(), &found);
        std::map<std::string, int> meshes;
        for (SDK::AActor* actor : found) {
            if (!game::IsAlive(actor)) continue;
            auto* component = static_cast<SDK::AStaticMeshActor*>(actor)->StaticMeshComponent;
            if (!game::IsAlive(component) || !game::IsAlive(component->StaticMesh)) continue;
            neoai::Vec3 at = game::ToCore(actor->K2_GetActorLocation());
            at.z += kHalfHeight;
            if (rooms::RoomOf(world, at) == wanted) ++meshes[game::Name(component->StaticMesh)];
        }
        for (const auto& [name, count] : meshes) Reply(c, "item", "%dx%s", count, name.c_str());
        Reply(c, "ok", "kinds=%zu", meshes.size());
    } else if (c.verb == "clearpoints") {  // of door id=
        const std::vector<std::string> lines = officers::ClearPoints(world, static_cast<int>(c.Number("id", -1)));
        for (const std::string& line : lines) Reply(c, "item", "%s", line.c_str());
        Reply(c, "ok", "count=%zu", lines.size());
    } else if (c.verb == "shield") {  // to team= (5: everyone), as the menu gives it
        auto* manager = static_cast<SDK::USWATManager*>(
            SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(world, SDK::USWATManager::StaticClass()));
        if (!game::IsAlive(manager)) {
            Reply(c, "fail", "no SWAT manager");
        } else {
            manager->GiveDeployShield(static_cast<SDK::ETeamType>(static_cast<int>(c.Number("team", 5))));
            Reply(c, "ok", "shield");
        }
    } else {
        return false;
    }
    return true;
}

}  // namespace

void Frame(SDK::UWorld* world, Roster* roster, double now) {
    if (!Cfg().stage || !world) return;
    if (g_useDown.which && now >= g_useDown.until) {
        PressUse(world, g_useDown.which, false);
        g_useDown = {};
    }
    const ULONGLONG ticks = GetTickCount64();
    // Say once, when the game has been up with a player for a while, that commands are taken.
    if (!g_announced) {
        if (!Controller(world)) g_menuSince = 0;
        else if (!g_menuSince) g_menuSince = ticks;
        else if (ticks - g_menuSince > 5000) {
            g_announced = true;
            Log("stage ready in %s", game::Name(world).c_str());
        }
    }
    if (ticks >= g_nextRead) {
        g_nextRead = ticks + 100;
        ReadFile();
    }
    if (!g_commands.empty() && Run(world, roster, g_commands.front())) g_commands.pop_front();
}

void Tick(SDK::UWorld* world, Roster& roster, double now) {
    if (!Cfg().stage || g_held.empty()) return;
    Agent* player = Player(roster);
    // Where the movement is across to: the line between the shooter under hold and the player.
    const Agent* other = nullptr;
    for (const auto& [key, held] : g_held) {
        if (key != -1 && held.hold) other = ByIndex(roster, key);
    }
    for (auto& [key, held] : g_held) {
        Agent* agent = key == -1 ? player : ByIndex(roster, key);
        if (!agent || !game::IsAlive(agent->actor, agent->index)) continue;
        SDK::AReadyOrNotCharacter* actor = agent->actor;
        if (held.crouchSet && key != -1 && actor->bIsCrouching != held.crouch) {
            actor->bIsCrouching = held.crouch;  // the AI's; the game takes it back unless held
        } else if (held.crouchSet && key == -1 && actor->bIsCrouched != held.crouch &&
                   (now - held.toggled > 0.8 || now < held.toggled)) {
            held.toggled = now;
            static_cast<SDK::APlayerCharacter*>(actor)->ToggleCrouch();  // the player's
        }
        if (held.aim >= 0) {
            actor->bAiming = held.aim == 1;
            if (!held.aim) held.aim = -1;
        }
        if (held.stress >= 0) agent->stress = held.stress;
        if (held.suppression >= 0) agent->suppression = held.suppression;
        if (held.health >= 0) agent->health = held.health;
        if (held.morale >= 0) agent->morale = held.morale;
        if (held.nerve >= 0 && agent->ai) {
            SDK::ACyberneticController* brain = BrainOf(*agent);
            SDK::UMoraleComponent* pool = brain ? brain->MoraleComponent : nullptr;
            if (game::IsAlive(pool)) pool->Resource = pool->MaxResource * std::clamp(held.nerve, 0.0f, 1.0f);
        }
        if (held.walk) {
            if (game::IsAlive(actor->CharacterMovement)) {
                actor->CharacterMovement->Velocity.X = held.walkX;
                actor->CharacterMovement->Velocity.Y = held.walkY;
            }
        } else if (held.strafe) {
            const Agent* toward = key == -1 ? other : player;
            if (!toward) continue;
            const bool start = held.since == 0;
            if (start) {
                held.since = now;
                held.anchor = agent->location;
                held.leg = -1;
            }
            const float dx = toward->location.x - held.anchor.x, dy = toward->location.y - held.anchor.y;
            const float length = std::max(std::hypot(dx, dy), 1.0f);
            const float rightX = -dy / length, rightY = dx / length;
            if (game::IsAlive(actor->CharacterMovement)) {
                // The player's pawn ignores added input and the AI fights it: set the walking
                // speed itself, turning round this far either side of where it was put.
                const float offset = (agent->location.x - held.anchor.x) * rightX +
                                     (agent->location.y - held.anchor.y) * rightY;
                const float reach = kPlayerStride * held.period;
                if (held.leg < 0 || offset < -reach) held.leg = 1;
                else if (offset > reach) held.leg = 0;
                const float speed = actor->CharacterMovement->MaxWalkSpeed * held.scale * (held.leg ? 1.0f : -1.0f);
                actor->CharacterMovement->Velocity.X = rightX * speed;
                actor->CharacterMovement->Velocity.Y = rightY * speed;
            }
        } else if (held.hold && key != -1) {
            StopMoving(actor);
        }
        // In play a swing is at whom the AI has its eyes on; a staged one must keep them there.
        if (held.focus != kNoFocus && key != -1) {
            const Agent* at = held.focus == -1 ? player : ByIndex(roster, held.focus);
            SDK::AController* mind = ControllerOf(actor);
            if (at && game::IsAlive(mind) && game::IsA(mind, SDK::AAIController::StaticClass())) {
                static_cast<SDK::AAIController*>(mind)->K2_SetFocus(at->actor);
            }
        }
    }
    (void)world;
}

void Reset() {
    g_held.clear();
    g_points.clear();
    g_search = {};
    g_reaction = {};
    g_arena = {};
    g_swing = {};
}

}  // namespace mod::stage
