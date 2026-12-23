#include "stage.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "body.h"
#include "config.h"
#include "game.h"
#include "log.h"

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

struct Held {
    bool hold = false;              // stand where put
    bool crouch = false, crouchSet = false;
    float stress = -1, suppression = -1, health = -1;
    bool strafe = false;
    float period = 1.5f, scale = 1.0f;
    double since = 0;
    neoai::Vec3 anchor;             // where the player's strafe is centred
    int leg = -1;                   // which way the player is being walked
    double toggled = -100;          // the player's crouch is a toggle: give it time to take
};

struct Search {
    std::vector<std::pair<int, int>> pairs;  // indices into the nav points: shooter, target
    std::size_t next = 0;
    bool active = false;
};

std::deque<Command> g_commands;
std::map<int, Held> g_held;        // by object index; -1 is the player
std::vector<neoai::Vec3> g_points;
Search g_search;
ULONGLONG g_nextRead = 0, g_menuSince = 0;
bool g_announced = false;
unsigned g_random = 12345;

int Random(int below) {
    g_random = g_random * 1103515245u + 12345u;
    return below > 0 ? static_cast<int>((g_random >> 16) % static_cast<unsigned>(below)) : 0;
}

void Reply(const Command& c, const char* kind, const char* format, ...) {
    char text[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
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

void SampleNavigation(SDK::UWorld* world, Roster& roster, int count, float radius) {
    g_points.clear();
    std::vector<neoai::Vec3> origins;
    for (const Agent* agent : roster.All()) {
        if (agent->location.z > -5000.0f) origins.push_back(agent->location);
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

void StartSearch(Roster& roster, const Command& c) {
    g_search = {};
    if (g_points.empty()) SampleNavigation(SDK::UWorld::GetWorld(), roster, 400, 6000.0f);
    const float wanted = c.Number("dist", 700.0f), tolerance = c.Number("tol", 0.1f);
    g_random = static_cast<unsigned>(c.Number("seed", 1.0f)) * 2654435761u + 7u;
    for (std::size_t i = 0; i < g_points.size(); ++i) {
        for (std::size_t j = 0; j < g_points.size(); ++j) {
            const neoai::Vec3 &a = g_points[i], &b = g_points[j];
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
        const neoai::Vec3 a = g_points[static_cast<std::size_t>(i)], b = g_points[static_cast<std::size_t>(j)];
        const neoai::Vec3 eye{a.x, a.y, a.z + (shooterCrouched ? 105.0f : 155.0f)};
        // Room to stand in both places, and a floor under them.
        if (!game::ClearLine(world, {a.x, a.y, a.z + 15}, {a.x, a.y, a.z + 175}, shooter->actor, target->actor)) continue;
        if (!game::ClearLine(world, {b.x, b.y, b.z + 15}, {b.x, b.y, b.z + 175}, shooter->actor, target->actor)) continue;
        const float cover = TemplateCover(world, eye, b, targetCrouched, shooter->actor, target->actor);
        if (cover < low || cover > high) continue;

        StopMoving(shooter->actor);
        const neoai::Vec3 from{a.x, a.y, a.z + kHalfHeight + 2}, to{b.x, b.y, b.z + kHalfHeight + 2};
        shooter->actor->K2_SetActorLocation(game::ToGame(from), false, nullptr, true);
        target->actor->K2_SetActorLocation(game::ToGame(to), false, nullptr, true);
        Face(shooter->actor, to, std::atan2(to.z - from.z, std::max(std::hypot(to.x - from.x, to.y - from.y), 1.0f)) /
                                     kRadians);
        Face(target->actor, from, 0, c.Number("turn", 0));
        Held& held = g_held[KeyOf(*shooter)];
        held.hold = true;
        held.crouch = shooterCrouched;
        held.crouchSet = true;
        Held& other = g_held[KeyOf(*target)];
        other.hold = true;
        held.since = other.since = 0;  // a new spot: strafe about it
        other.crouch = targetCrouched;
        other.crouchSet = true;
        Reply(c, "ok", "dist=%.0f cover=%.2f tried=%zu from=%.0f,%.0f,%.0f to=%.0f,%.0f,%.0f",
              std::hypot(a.x - b.x, a.y - b.y), cover, g_search.next, a.x, a.y, a.z, b.x, b.y, b.z);
        return true;
    }
    if (g_search.next >= g_search.pairs.size()) {
        Reply(c, "fail", "no spot: %zu pairs at that distance, none with that cover", g_search.pairs.size());
        return true;
    }
    return false;
}

SDK::ABaseMagazineWeapon* Arm(SDK::UWorld* world, SDK::AReadyOrNotCharacter* who, const std::string& folder,
                             const std::string& name, std::string& why) {
    const std::wstring asset = Wide(name);
    const std::wstring path = L"/Game/Blueprints/Items/" +
                              std::wstring(folder == "suspect" ? L"WeaponsSuspect/" : L"WeaponsRevised/") + asset +
                              L"." + asset + L"_C";
    const SDK::FSoftClassPath soft = SDK::UKismetSystemLibrary::MakeSoftClassPath(SDK::FString(path.c_str()));
    const auto reference = SDK::UKismetSystemLibrary::Conv_SoftClassPathToSoftClassRef(soft);
    SDK::UClass* type = SDK::UKismetSystemLibrary::LoadClassAsset_Blocking(reference);
    if (!type) {
        why = "no such weapon class";
        return nullptr;
    }
    SDK::FTransform transform{};
    const SDK::FVector at = who->K2_GetActorLocation();
    transform.Rotation.W = 1;
    transform.Translation = at;
    transform.Scale3D.X = transform.Scale3D.Y = transform.Scale3D.Z = 1;
    SDK::AActor* actor = SDK::UGameplayStatics::BeginDeferredActorSpawnFromClass(
        world, type, transform, SDK::ESpawnActorCollisionHandlingMethod::AlwaysSpawn, who,
        SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
    if (actor) actor = SDK::UGameplayStatics::FinishSpawningActor(actor, transform, SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
    if (!game::IsA(actor, SDK::ABaseMagazineWeapon::StaticClass())) {
        why = "spawn failed";
        return nullptr;
    }
    auto* weapon = static_cast<SDK::ABaseMagazineWeapon*>(actor);
    weapon->SetOwner(who);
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

int Refill(SDK::ABaseMagazineWeapon* weapon) {
    int magazines = 0;
    const int count = std::clamp(weapon->Magazines.Num(), 0, 32);
    for (int i = 0; i < count; ++i) {
        weapon->Magazines[i].Ammo = static_cast<std::uint16_t>(std::max(weapon->AmmoMax, 1.0f));
        ++magazines;
    }
    return magazines;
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

// True when the command is finished.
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
            Reply(c, "item", "id=%d role=%s ai=%d armed=%d weapon=%s archetype=%s down=%d pos=%.0f,%.0f,%.0f",
                  agent->index, role, agent->ai, armed, armed ? game::ClassName(weapon).c_str() : "-",
                  agent->archetype.empty() ? "-" : agent->archetype.c_str(), agent->down, agent->location.x,
                  agent->location.y, agent->location.z);
        }
        Reply(c, "ok", "characters=%zu", roster->All().size());
        return true;
    }
    if (c.verb == "navsample") {
        SampleNavigation(world, *roster, static_cast<int>(c.Number("count", 400)), c.Number("radius", 6000));
        Reply(c, "ok", "points=%zu", g_points.size());
        return true;
    }
    if (c.verb == "scan") {
        Scan(world, *roster, c);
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
        Reply(c, "ok", "crouch=%d speed=%.0f tall=%.0f pos=%.0f,%.0f,%.0f",
              static_cast<int>(game::Crouched(who->actor)), std::hypot(v.x, v.y), tall, who->location.x,
              who->location.y, who->location.z);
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
    if (c.verb == "god") {
        Agent* player = Player(*roster);
        if (!player) {
            Reply(c, "fail", "no player");
            return true;
        }
        player->actor->bGodMode = c.Number("on", 1) > 0;
        Reply(c, "ok", "god=%d", static_cast<int>(player->actor->bGodMode));
        return true;
    }
    if (c.verb == "release") {
        g_held.clear();
        Reply(c, "ok", "released");
        return true;
    }

    Agent* who = Named(*roster, c.Text("who", c.Text("shooter").c_str()));
    if (!who) {
        Reply(c, "fail", "no such character");
        return true;
    }
    Held& held = g_held[KeyOf(*who)];
    if (c.verb == "motion") {
        held.strafe = c.Text("mode", "strafe") == "strafe";
        if (!held.strafe && who->role == neoai::Role::Player && game::IsAlive(who->actor->CharacterMovement)) {
            who->actor->CharacterMovement->Velocity.X = who->actor->CharacterMovement->Velocity.Y = 0;
        }
        held.period = c.Number("period", 1.5f);
        held.scale = c.Number("scale", 1.0f);
        held.since = 0;
        Reply(c, "ok", "strafe=%d", held.strafe);
    } else if (c.verb == "hold") {
        held.hold = c.Number("on", 1) > 0;
        Reply(c, "ok", "hold=%d", held.hold);
    } else if (c.verb == "set") {
        held.stress = c.Number("stress", held.stress);
        held.suppression = c.Number("suppression", held.suppression);
        held.health = c.Number("health", held.health);
        Reply(c, "ok", "stress=%.2f suppression=%.2f", held.stress, held.suppression);
    } else if (c.verb == "arm") {
        std::string why;
        SDK::ABaseMagazineWeapon* weapon =
            Arm(world, who->actor, c.Text("folder", "revised"), c.Text("weapon"), why);
        if (!weapon) Reply(c, "fail", "%s", why.c_str());
        else Reply(c, "ok", "weapon=%s magazines=%d", game::ClassName(weapon).c_str(), Refill(weapon));
    } else if (c.verb == "refill") {
        SDK::ABaseMagazineWeapon* weapon = who->actor->GetEquippedWeapon();
        if (!game::IsAlive(weapon)) Reply(c, "fail", "no weapon");
        else Reply(c, "ok", "magazines=%d", Refill(weapon));
    } else {
        Reply(c, "fail", "unknown verb %s", c.verb.c_str());
    }
    return true;
}

}  // namespace

void Frame(SDK::UWorld* world, Roster* roster, double now) {
    (void)now;
    if (!Cfg().stage || !world) return;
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
        if (held.stress >= 0) agent->stress = held.stress;
        if (held.suppression >= 0) agent->suppression = held.suppression;
        if (held.health >= 0) agent->health = held.health;
        if (held.strafe) {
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
    }
    (void)world;
}

void Reset() {
    g_held.clear();
    g_points.clear();
    g_search = {};
}

}  // namespace mod::stage
