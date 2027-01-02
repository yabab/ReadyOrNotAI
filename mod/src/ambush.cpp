#include "ambush.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <neoai/movement.h>
#include <neoai/tactics.h>

#include "agents.h"
#include "body.h"
#include "config.h"
#include "fire.h"
#include "game.h"
#include "log.h"
#include "natives.h"
#include "parts.h"
#include "perf.h"
#include "placement.h"
#include "resolve.h"
#include "rooms.h"
#include "hunt.h"
#include "search.h"
#include "senses.h"
#include "traps.h"

namespace mod::ambush {
namespace {

using neoai::Vec3;
using parts::Part;

constexpr double kLookAgain = 1.0;    // s between looks at what the walls let through
constexpr float kBodyHeight = 90.0f;  // an actor's location above the floor it stands on
constexpr float kEye = 160.0f;        // cm above the floor: standing eyes
constexpr float kChest = 100.0f;      // ...and the height they watch
constexpr float kGun = 135.0f;        // ...and that of a gun held up,
constexpr float kGunHunched = 95.0f;   // ...or aimed hunched, as suspects do (the floor found for a
                                       // spot can lie some cm above the one stood on),
constexpr float kGunSide = 18.0f;     // at the right shoulder,
constexpr float kGunRoom = 90.0f;     // wanting this much clear before it
constexpr float kUnknownBlockedCm = 80.0f;  // a gun not in hand to ask: a long one's low-ready range
constexpr float kLookFor = 1.5f;      // s of the game's scripted look, renewed while they wait
constexpr float kStepIn = 40.0f;      // cm into the room from an opening: who steps through it
constexpr float kArrived = 60.0f;
constexpr float kOnSpot = 20.0f;      // as near as a walk can be asked to end
constexpr float kAdrift = 250.0f;     // taken this far from their place while waiting
constexpr double kRoomAgain = 1.0;    // s between looks at the room before the gun
constexpr int kSteps = 3;             // to make room, at most, in one wait
constexpr float kStepSpare = 30.0f;   // further back than the room that is short
constexpr float kStepAside = 60.0f;
constexpr float kClose = 300.0f;      // an enemy this near, from whatever side, ends the waiting
constexpr float kOpening = 120.0f;    // cm: the width taken for a passageway with no door
constexpr float kSameAim = 50.0f;     // cm: a focal point this near what they watch is on it
constexpr int kPerFrame = 3;          // places weighed in a frame, all told
constexpr double kRestance = 1.0;    // s between telling the animation of the fighting stance again
constexpr double kRearm = 3.0;        // s between asking one with nothing in hand to draw
constexpr float kAngles[] = {25, -25, 45, -45, 65, -65, 80, -80};  // off straight out of a doorway
constexpr float kReach[] = {250, 400, 600, 850};
constexpr std::size_t kCoverPoints = 16;
constexpr int kLogLines = 300;
constexpr float kUnseenPace = 150.0f;      // cm/s: the walk counted off for those the game holds still
constexpr float kUnseenNearest = 1000.0f;  // no officer this near either end of it
constexpr float kPosedNear = 2000.0f;      // cm from the player: waiting this near, kept posed
constexpr double kWatchedFor = 60.0;       // s past its end that someone may go on looking
constexpr double kListen = 0.25;           // s between listening for someone running
constexpr float kOnTheMove = 20.0f;       // cm/s: slower than this makes no steps
constexpr float kOwnDoor = 600.0f;        // cm: a door broken in further off than this is not fired at unseen
constexpr double kTurnTo = 1.0;            // s between turning a braced one after the steps
constexpr double kInItFor = 5.0;           // seen an enemy or been shot at within this: no bracing
constexpr double kParanoidAgain = 6.0;     // s between two drugged strings at a way in
constexpr float kOfThatDoor = 150.0f;      // cm between a door's own place and the middle of its opening
constexpr double kUrge = 0.3;              // s the pull of a late shot stays asked for
constexpr float kTurnRate = 270.0f;        // degrees a second a braced one comes round
constexpr float kTurnSlack = 10.0f;        // ...and near enough

struct Tally {
    int heard = 0, joined = 0, declined = 0, nowhere = 0, set = 0, sprung = 0, left = 0;
    int runners = 0, braced = 0, pressed = 0, paranoid = 0;
};
Tally g_tally;
int g_logged = 0;
std::size_t g_turn = 0;  // whose places are weighed first this frame

float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }
Vec3 Up(const Vec3& v, float by) { return {v.x, v.y, v.z + by}; }
Vec3 Feet(const Agent& agent) { return Up(agent.location, -kBodyHeight); }

Vec3 Unit(const Vec3& v) {
    const float length = std::hypot(v.x, v.y);
    return length > 0.001f ? Vec3{v.x / length, v.y / length, 0} : Vec3{1, 0, 0};
}

template <class... Args>
void Note(const Agent& agent, const char* format, Args... args) {
    if (!Cfg().trace && !Cfg().stage && g_logged >= kLogLines) return;
    ++g_logged;
    char what[256];
    snprintf(what, sizeof what, format, args...);
    Log("ambush %s: %s", game::Name(agent.actor).c_str(), what);
}

SDK::ACyberneticController* ControllerOf(const Agent& agent) {
    if (!agent.ai) return nullptr;
    SDK::AController* controller = agent.actor->Controller;
    if (!game::IsAlive(controller) || !game::IsA(controller, SDK::ACyberneticController::StaticClass())) return nullptr;
    return static_cast<SDK::ACyberneticController*>(controller);
}

bool Suspect(const Agent& agent) { return agent.ai && agent.role == neoai::Role::Suspect; }

// Still theirs to direct: standing, not giving up, not reeling.
bool Free(const Agent& agent) { return tactics::Eligible(agent) && agent.Impairment() <= 0.5f; }

// The nearest enemy in view just now, or nullptr.
const Agent* Nearest(const Roster& roster, const Agent& agent, double now) {
    const Agent* nearest = nullptr;
    for (const auto& [id, sight] : agent.sights) {
        if (sight.visible <= 0 || now - sight.last > 0.6) continue;
        const Agent* other = roster.ById(id);
        if (!other || other->down || !IsThreat(agent, *other)) continue;
        if (!nearest || game::Distance(agent.location, other->location) <
                            game::Distance(agent.location, nearest->location)) {
            nearest = other;
        }
    }
    return nearest;
}

neoai::Noise NoiseOf(neoai::Commotion what) {
    switch (what) {
        case neoai::Commotion::Explosion: return neoai::Noise::Explosion;
        case neoai::Commotion::Breach: return neoai::Noise::Door;
        case neoai::Commotion::Shout: return neoai::Noise::Shout;
        case neoai::Commotion::Scream: return neoai::Noise::Voice;
        default: return neoai::Noise::Gunshot;
    }
}

// The game's own scripted look, which what it makes of each noise does not override.
void Look(SDK::ACyberneticController* controller, const Vec3& at) {
    SDK::UBaseCombatActivity* combat = controller->CombatActivity;
    if (!game::IsAlive(combat)) return;
    const auto& look = combat->CurrentScriptedLookAt;
    if (look.TimeRemaining > kLookFor / 2 && game::Distance(game::ToCore(look.LookAtLocation), at) < 1) return;
    combat->ScriptedLookAtLocation(game::ToGame(at), kLookFor);
}

// Takes it back, if it is still ours.
void Unlook(const Agent& agent) {
    auto* controller = ControllerOf(agent);
    if (!controller) return;
    SDK::UBaseCombatActivity* combat = controller->CombatActivity;
    if (!game::IsAlive(combat)) return;
    const auto& look = combat->CurrentScriptedLookAt;
    if (look.TimeRemaining > 0 && game::Distance(game::ToCore(look.LookAtLocation), agent.ambush.watch) < 1) {
        combat->StopScriptedLook();
    }
}

void Unfocus(Agent& agent) {
    State& s = agent.ambush;
    if (!s.focused) return;
    s.focused = false;
    Unlook(agent);
    auto* controller = ControllerOf(agent);
    if (!controller) return;
    const Vec3 looking = game::ToCore(controller->GetFocalPoint());
    if (game::Distance(looking, s.watch) <= kSameAim || (s.pressed && game::Distance(looking, s.pressAt) <= kSameAim)) {
        controller->K2_ClearFocus();
    }
}

void StopWalk(Agent& agent) {
    State& s = agent.ambush;
    activities::Finish(agent, s.walk);
    auto* controller = ControllerOf(agent);
    if (!controller) return;
    auto* path = controller->GetPathFollowingComponent();
    if (game::IsAlive(path) && Flat(game::ToCore(path->GetPathDestination()), s.spot) < 75.0f) controller->StopMovement();
}

// Brings their body round toward `at` as fast as a quick turn. One who was standing about, not
// yet in any fight of the game's, has only their eyes turned by a focal point.
void Face(Agent& agent, const Vec3& at, double now) {
    State& s = agent.ambush;
    const float passed = static_cast<float>(std::clamp(now - s.facedAt, 0.0, 0.1));
    s.facedAt = now;
    SDK::FRotator facing = agent.actor->K2_GetActorRotation();
    const float want = std::atan2(at.y - agent.location.y, at.x - agent.location.x) * 57.29578f;
    const float off = std::remainder(want - static_cast<float>(facing.Yaw), 360.0f);
    if (std::fabs(off) <= kTurnSlack) return;
    facing.Yaw += std::clamp(off, -kTurnRate * passed, kTurnRate * passed);
    agent.actor->K2_SetActorRotation(facing, false);
}

// Back to their own devices. What they heard stays, and this episode is done with.
void End(Agent& agent) {
    State& s = agent.ambush;
    if (s.phase == Phase::Going) StopWalk(agent);
    // Sprung, the fight is the game's: its stance is left as it has it.
    if (s.strafed && s.phase != Phase::Sprung) {
        auto* character = static_cast<SDK::ACyberneticCharacter*>(agent.actor);
        character->bIsStrafing = false;
        SDK::URoNMoveStyleComponent* style = character->MoveStyle;
        if (game::IsAlive(style)) {
            style->bIsStrafing = false;
            style->OnRep_IsStrafing();
        }
    }
    s.strafed = false;
    Unfocus(agent);
    s.phase = Phase::Idle;
    s.brace = false;
    s.pressed = false;
    s.limit = -1;
    agent.urge = {};
    s.unseen = false;
    s.walk = {};
    s.candidates.clear();
    s.tried.clear();
    s.way = -1;
}

void Leave(Agent& agent, const char* why) {
    if (agent.ambush.phase == Phase::Idle) return;
    Note(agent, "leaves it (%s): %s", PhaseName(agent.ambush.phase), why);
    ++g_tally.left;
    End(agent);
}

void Enter(Agent& agent, Phase phase, double now) {
    agent.ambush.phase = phase;
    agent.ambush.since = now;
}

// ---- Hearing ------------------------------------------------------------------

void Listen(SDK::UWorld* world, Agent& agent, neoai::Commotion what, const Vec3& at, const Agent* maker, double now) {
    State& s = agent.ambush;
    if (!neoai::HearsCommotion(what, senses::OpenPath(agent, at))) return;
    // Automatic fire is a dozen noises a second: one look a second is plenty.
    if (now - s.triedAt < kLookAgain && now >= s.triedAt) return;
    s.triedAt = now;
    walls::Line line;
    if (!maker) {
        line = senses::DoorLine(world, at, nullptr);  // a door broken in or blown open
    } else {
        line.at = at;
        line.from = Up(at, 60);
        line.maker = maker->actor;
    }
    const auto lost = [what](const neoai::SoundPath& path) { return !neoai::HearsCommotion(what, path); };
    const neoai::SoundPath path = senses::PathOf(world, agent, line, lost);
    if (lost(path)) return;
    const float distance = path.distance;
    s.noise = what;
    s.through = walls::Between(path);
    // Where it sounded to be: hearing is no better than that.
    const Vec3 where = senses::Placed(agent, maker ? *maker : agent, NoiseOf(what), at, distance, now);
    if (neoai::NoteTrouble(s.trouble, where, now)) ++g_tally.heard;
}

// ---- Making up their mind -----------------------------------------------------

void Decide(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.ambush;
    s.decided = s.trouble.episode;
    if (hunt::Seeking(agent)) return;  // they have come to look, not to wait
    const float fight = neoai::GetTuning().ambush.fightSeconds;
    neoai::AmbushInput input;
    input.skill = agent.skill;
    input.seed = agent.id;
    input.episode = s.trouble.episode;
    input.distance = game::Distance(agent.location, s.trouble.where);
    const int mine = rooms::RoomOf(world, agent.location);
    input.sameRoom = mine >= 0 && mine == rooms::RoomOf(world, s.trouble.where);
    input.armed = ReadGun(agent, now).weapon != nullptr;
    input.fighting = now - agent.seenAt < fight || now - agent.shotAtAt < fight || now - agent.woundedAt < fight;
    const neoai::AmbushPlan plan = neoai::DecideAmbush(input);
    Note(agent, "hears %s about %.0f cm off, %s: %s", neoai::CommotionName(s.noise), input.distance,
         s.through.c_str(), plan.why);
    if (!plan.join) {
        ++g_tally.declined;
        return;
    }
    ++g_tally.joined;
    Enter(agent, Phase::Waiting, now);
    s.joinedAt = now;
    s.goAt = now + plan.delay;
    agent.memory.Alarm(now, true);  // braced: whoever comes round that door is no surprise
}

// ---- What to watch ------------------------------------------------------------

struct Way {
    int index;
    int room;  // the side it would be watched from
};

// The openings they might watch: those the trouble has to come through to reach them, then
// those of the rooms round them.
std::vector<Way> Openings(SDK::UWorld* world, const Agent& agent, std::size_t& onWay) {
    const rooms::Building& building = rooms::Get(world);
    std::vector<Way> out;
    onWay = 0;
    const State& s = agent.ambush;
    const int mine = rooms::RoomOf(world, agent.location);
    const int theirs = rooms::RoomOf(world, s.trouble.where);
    if (mine < 0) return out;
    auto other = [&](int way, int room) {
        const neoai::Portal& portal = building.portals[static_cast<std::size_t>(way)];
        return portal.a == room ? portal.b : portal.a;
    };
    auto add = [&](int way, int room) {
        for (const Way& w : out) {
            if (w.index == way) return;
        }
        out.push_back({way, room});
    };
    if (theirs >= 0 && theirs != mine) {
        const neoai::Route route =
            neoai::FindRoute(building.portals, theirs, s.trouble.where, mine, agent.location);
        if (route.found) {
            int room = theirs;
            for (const int way : route.portals) {
                room = other(way, room);
                add(way, room);
            }
        }
    }
    onWay = out.size();
    std::vector<int> around{mine};
    for (std::size_t i = 0; i < building.portals.size(); ++i) {
        const int way = static_cast<int>(i);
        const neoai::Portal& portal = building.portals[i];
        if (portal.a != mine && portal.b != mine) continue;
        add(way, mine);
        around.push_back(other(way, mine));
    }
    for (std::size_t n = 1; n < around.size(); ++n) {
        for (std::size_t i = 0; i < building.portals.size(); ++i) {
            const neoai::Portal& portal = building.portals[i];
            if (portal.a == around[n] || portal.b == around[n]) add(static_cast<int>(i), around[n]);
        }
    }
    return out;
}

bool OnFloor(SDK::UWorld* world, const Vec3& point, Vec3& out) {
    SDK::FVector projected{};
    SDK::FVector extent{};
    extent.X = 40, extent.Y = 40, extent.Z = 150;
    if (!SDK::UNavigationSystemV1::K2_ProjectPointToNavigation(world, game::ToGame(point), &projected, nullptr, {},
                                                               extent)) {
        return false;
    }
    out = game::ToCore(projected);
    return true;
}

// Picks an opening and lays out the places it might be watched from. False: none left.
bool Choose(SDK::UWorld* world, Roster& roster, Agent& agent) {
    State& s = agent.ambush;
    const rooms::Building& building = rooms::Get(world);
    const auto& a = neoai::GetTuning().ambush;
    std::size_t onWay = 0;
    const std::vector<Way> openings = Openings(world, agent, onWay);
    const int mine = rooms::RoomOf(world, agent.location);
    // Their own way to the places; whoever they wait for does not know of a trap.
    const std::vector<float> tolls = traps::Tolls(agent, building, false, 0);
    std::vector<neoai::Choke> chokes;
    std::vector<Way> offered;
    for (std::size_t i = 0; i < openings.size(); ++i) {
        const Way& w = openings[i];
        if (std::find(s.tried.begin(), s.tried.end(), w.index) != s.tried.end()) continue;
        const Vec3 before = rooms::SideOf(building, w.index, w.room, 100);  // on the side watched from
        neoai::Choke choke;
        choke.walk = Flat(agent.location, before);
        if (choke.walk > a.walkMaxCm) continue;  // farther even as the crow flies
        if (w.room != mine) {
            const neoai::Route route =
                neoai::FindRoute(building.portals, mine, agent.location, w.room, before, -1, tolls);
            if (!route.found) continue;
            choke.walk = route.length;
        }
        choke.fromTrouble = game::Distance(building.ways[static_cast<std::size_t>(w.index)].middle, s.trouble.where);
        choke.onWay = i < onWay;
        for (const Agent* friendly : roster.All()) {
            if (friendly != &agent && friendly->ambush.phase != Phase::Idle && friendly->ambush.way == w.index) {
                ++choke.claimed;
            }
        }
        chokes.push_back(choke);
        offered.push_back(w);
    }
    const int chosen = neoai::ChooseChoke(chokes, neoai::MixSeed(agent.id, static_cast<std::uint64_t>(s.decided)));
    if (chosen < 0) return false;

    const Way& w = offered[static_cast<std::size_t>(chosen)];
    const rooms::Way& way = building.ways[static_cast<std::size_t>(w.index)];
    s.way = w.index;
    s.tried.push_back(w.index);
    const Vec3 middle = way.middle;
    const Vec3 into = Unit({rooms::SideOf(building, w.index, w.room, 100).x - middle.x,
                            rooms::SideOf(building, w.index, w.room, 100).y - middle.y, 0});
    Vec3 step;
    const float floor = OnFloor(world, rooms::SideOf(building, w.index, w.room, 60), step) ? step.z : Feet(agent).z;
    s.watch = {middle.x + into.x * 20, middle.y + into.y * 20, floor + kChest};

    s.candidates.clear();
    s.next = 0;
    s.best = -1;
    auto consider = [&](const Vec3& point) {
        const float out = Flat(point, middle);
        if (out < a.spotMinCm || out > a.spotMaxCm || std::fabs(point.z - floor) > 100) return;
        if ((point.x - middle.x) * into.x + (point.y - middle.y) * into.y <= 0) return;  // the far side
        s.candidates.push_back(point);
    };
    consider(Feet(agent));
    for (const float degrees : kAngles) {
        const float turn = degrees / 57.29578f;
        const Vec3 dir{into.x * std::cos(turn) - into.y * std::sin(turn),
                       into.x * std::sin(turn) + into.y * std::cos(turn), 0};
        for (const float reach : kReach) {
            Vec3 point;
            if (OnFloor(world, {middle.x + dir.x * reach, middle.y + dir.y * reach, floor}, point)) consider(point);
        }
    }
    std::size_t cover = 0;
    for (const Vec3& point : placement::CoverPoints(world)) {
        if (cover >= kCoverPoints) break;
        const std::size_t before = s.candidates.size();
        consider(point);
        cover += s.candidates.size() - before;
    }
    const bool door = way.door && game::IsAlive(way.door, way.doorIndex);
    Note(agent, "weighs %zu places to watch %s %d from (room %s, %.0f cm on foot, %s the way in)", s.candidates.size(),
         door ? "door" : "opening", door ? way.doorIndex : w.index,
         building.names[static_cast<std::size_t>(w.room)].c_str(), chokes[static_cast<std::size_t>(chosen)].walk,
         chokes[static_cast<std::size_t>(chosen)].onWay ? "on" : "off");
    return true;
}

// ---- Where from ---------------------------------------------------------------

// What someone stepping in through the opening would see of one standing on `point`.
float Shown(SDK::UWorld* world, const Agent& agent, const Vec3& view, const Vec3& point) {
    struct Spot {
        float side, up, weight;
    };
    static constexpr Spot kBody[] = {{0, 168, 0.15f}, {0, 130, 0.15f}, {-18, 130, 0.15f}, {18, 130, 0.15f},
                                      {0, 95, 0.15f},  {-12, 50, 0.125f}, {12, 50, 0.125f}};
    const Vec3 line = Unit({point.x - view.x, point.y - view.y, 0});
    float shown = 0;
    for (const Spot& part : kBody) {
        const Vec3 at{point.x - line.y * part.side, point.y + line.x * part.side, point.z + part.up};
        if (game::ClearLine(world, view, at, agent.actor, nullptr)) shown += part.weight;
    }
    return shown;
}

// Where their eyes would be, standing on `point`.
Vec3 EyesAt(const Agent& agent, const Vec3& point) {
    return Up(point, std::clamp(game::Eyes(agent.actor).z - Feet(agent).z, 90.0f, 180.0f));
}

// Free space before their eyes toward `watch`, cm, asked exactly as the trigger asks it
// (body::Clearance, what fire.cpp holds a shot on); 0 when nothing is in the way.
float Room(SDK::UWorld* world, const Agent& agent, const Vec3& eyes, const Vec3& watch, float blockedCm) {
    const Vec3 line{watch.x - eyes.x, watch.y - eyes.y, watch.z - eyes.z};
    const float length = std::max(game::Distance(eyes, watch), 1.0f);
    const float wall = body::Clearance(world, agent.actor, eyes,
                                       {line.x / length, line.y / length, line.z / length}, blockedCm);
    return wall < length - 50.0f ? wall : 0.0f;
}

// With a wall right before them the game lowers the gun or turns it aside, and NeoAI's trigger
// will not fire. Asked of the gun where it would be held, and the way the trigger asks it, so
// that no place is picked that the trigger then refuses.
bool Cramped(SDK::UWorld* world, const Agent& agent, const Vec3& point, const Vec3& watch) {
    const Vec3 ahead = Unit({watch.x - point.x, watch.y - point.y, 0});
    for (const float height : {kGun, kGunHunched}) {
        const Vec3 grip{point.x - ahead.y * kGunSide, point.y + ahead.x * kGunSide, point.z + height};
        const Vec3 muzzle{grip.x + ahead.x * kGunRoom, grip.y + ahead.y * kGunRoom, grip.z};
        if (!game::ClearLine(world, grip, muzzle, agent.actor, nullptr)) return true;
    }
    const float blocked = agent.ambush.blockedCm;
    if (!(blocked > 0)) return false;  // a gun the trigger never holds for a wall
    const float room = Room(world, agent, EyesAt(agent, point), watch, blocked);
    return room > 0 && room < blocked;
}

void Weigh(SDK::UWorld* world, const Roster& roster, Agent& agent, const Vec3& point) {
    State& s = agent.ambush;
    const rooms::Building& building = rooms::Get(world);
    if (s.way < 0 || static_cast<std::size_t>(s.way) >= building.ways.size()) return;
    const rooms::Way& way = building.ways[static_cast<std::size_t>(s.way)];
    const Vec3 into = Unit({s.watch.x - way.middle.x, s.watch.y - way.middle.y, 0});
    const Vec3 across{-into.y, into.x, 0};

    neoai::AmbushSpot spot;
    spot.distance = Flat(point, way.middle);
    const Vec3 out = Unit({point.x - way.middle.x, point.y - way.middle.y, 0});
    spot.offAxis = std::acos(std::clamp(out.x * into.x + out.y * into.y, -1.0f, 1.0f)) * 57.29578f;
    float width = kOpening;
    for (const placement::Doorway& door : placement::Doorways(world)) {
        if (Flat(door.middle, way.middle) < 80 && std::fabs(door.middle.z - way.middle.z) < 200) width = door.width;
    }
    spot.inDoorway = neoai::InDoorway(Up(point, kBodyHeight), {way.middle.x, way.middle.y, point.z}, across, width);
    const float spacing = neoai::GetTuning().movement.spacing;
    for (const Agent* other : roster.All()) {
        if (other == &agent || other->down) continue;
        spot.taken = spot.taken || game::Distance(Feet(*other), point) < spacing ||
                     (other->ambush.phase == Phase::Going && Flat(other->ambush.spot, point) < spacing);
    }
    if (spot.inDoorway || spot.taken) return;
    spot.sees = game::ClearLine(world, Up(point, kEye), s.watch, agent.actor, nullptr);
    if (!spot.sees) return;
    spot.cramped = Cramped(world, agent, point, s.watch);
    if (spot.cramped) return;
    const Vec3 view{way.middle.x + into.x * kStepIn, way.middle.y + into.y * kStepIn, s.watch.z - kChest + kEye};
    spot.shown = Shown(world, agent, view, point);
    spot.walk = Flat(agent.location, point);
    if (neoai::AmbushSpotScore(spot) <= s.best) return;
    // The way there is the dear part, so only for one that would beat what is in hand.
    if (spot.walk > kArrived) {
        SDK::UNavigationPath* path = SDK::UNavigationSystemV1::FindPathToLocationSynchronously(
            world, game::ToGame(Feet(agent)), game::ToGame(point), agent.actor, {});
        if (!game::IsAlive(path) || path->IsPartial() || path->PathPoints.Num() < 2 || path->PathPoints.Num() > 64) return;
        float walk = 0;
        for (int i = 1; i < path->PathPoints.Num(); ++i) {
            walk += game::Distance(game::ToCore(path->PathPoints[i - 1]), game::ToCore(path->PathPoints[i]));
        }
        spot.walk = walk;
    }
    const float score = neoai::AmbushSpotScore(spot);
    if (score <= s.best) return;
    s.best = score;
    s.bestSpot = point;
    s.bestShown = spot.shown;
    s.bestWalk = spot.walk;
}

// ---- Getting there and waiting ------------------------------------------------

void Order(SDK::UWorld* world, Agent& agent, bool plain) {
    State& s = agent.ambush;
    if (Cfg().useActivities && !plain) {
        s.walk = activities::MoveTo(world, agent, s.spot);
        if (s.walk.Any()) return;
    }
    if (auto* controller = ControllerOf(agent)) {
        controller->MoveToLocation(game::ToGame(s.spot), 30.0f, false, true, false, true, traps::Rules(agent, s.spot),
                                   false);
    }
}

void Arrive(Agent& agent, double now) {
    State& s = agent.ambush;
    if (s.phase == Phase::Going) activities::Finish(agent, s.walk);
    Enter(agent, Phase::Holding, now);
    s.strayed = false;
    ++g_tally.set;
    Note(agent, "in place %.0f cm from it, %.0f%% of them seen from there", Flat(s.spot, s.watch), s.shown * 100);
}

// Says how much room the gun has where they ended up, for the log.
void NoteRoom(SDK::UWorld* world, const Agent& agent) {
    const State& s = agent.ambush;
    if (!Cfg().trace && !Cfg().stage) return;
    const float eyes = game::Eyes(agent.actor).z - Feet(agent).z;
    Note(agent, "eyes %.0f cm up, %.0f cm free before them toward it (0: all clear; under %.0f holds the shot)", eyes,
         Room(world, agent, game::Eyes(agent.actor), s.watch, s.blockedCm), s.blockedCm);
}

void SetOff(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.ambush;
    // A combat move of the game's under way would pull the other way.
    if (auto* controller = ControllerOf(agent)) {
        SDK::UBaseCombatActivity* combat = controller->CombatActivity;
        if (game::IsAlive(combat) && game::IsAlive(combat->CombatMoveActivity)) combat->FinishCombatMove(false);
    }
    Enter(agent, Phase::Going, now);
    s.unseen = false;
    s.deadline = now + 8.0 + s.bestWalk / 120.0;
    s.movedAt = now;
    s.reissues = 0;
    s.squared = false;
    Note(agent, "going to set up, %.0f cm on foot", s.bestWalk);
    Order(world, agent, false);
}

void StartWalk(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.ambush;
    parts::At("walking to an ambush");
    s.spot = s.bestSpot;
    s.shown = s.bestShown;
    s.candidates.clear();
    if (Flat(agent.location, s.spot) < kArrived) return Arrive(agent, now);
    activities::Mend(agent);
    placement::Cancel(agent, now);
    search::Cancel(agent);
    if (game::Awake(world, agent.actor)) return SetOff(world, agent, now);
    // The game walks nobody this far from the player: count the walk off and put them there at
    // the end of it.
    Enter(agent, Phase::Going, now);
    s.unseen = true;
    s.deadline = now + s.bestWalk / kUnseenPace;
    Note(agent, "far off: will be in place in %.0f s, %.0f cm on foot", s.bestWalk / kUnseenPace, s.bestWalk);
}

// Whether neither the player nor an officer could see them leave where they are or turn up
// at their place.
bool Unwatched(SDK::UWorld* world, const Roster& roster, const Agent& agent) {
    const State& s = agent.ambush;
    for (const Agent* other : roster.All()) {
        if (other->down || (other->role != neoai::Role::Player && other->role != neoai::Role::Swat)) continue;
        const Vec3 eyes = game::Eyes(other->actor);
        for (const Vec3& at : {agent.location, Up(s.spot, kBodyHeight)}) {
            if (game::Distance(eyes, at) < kUnseenNearest) return false;
            if (game::ClearLine(world, eyes, Up(at, 40), other->actor, agent.actor)) return false;
        }
    }
    return true;
}

// Puts them where the walk they could not make ends, facing what they will watch.
void Place(SDK::UWorld* world, Agent& agent) {
    State& s = agent.ambush;
    parts::At("putting an ambusher in place");
    if (auto* controller = ControllerOf(agent)) controller->StopMovement();
    // Whatever of the game's they were at would take them off again once they wake.
    if (Cfg().useActivities) s.walk = activities::MoveTo(world, agent, s.spot);
    auto* capsule = agent.actor->CapsuleComponent;
    const float half = game::IsAlive(capsule) ? static_cast<float>(capsule->GetScaledCapsuleHalfHeight()) : kBodyHeight;
    const SDK::FVector to = game::ToGame(Up(s.spot, half + 2));
    agent.actor->K2_SetActorLocation(to, false, nullptr, true);
    const SDK::FRotator facing = SDK::UKismetMathLibrary::FindLookAtRotation(
        to, game::ToGame({s.watch.x, s.watch.y, s.spot.z + half + 2}));
    agent.actor->K2_SetActorRotation(facing, true);
}

bool SeesWatch(SDK::UWorld* world, const Agent& agent) {
    return game::ClearLine(world, game::Eyes(agent.actor), agent.ambush.watch, agent.actor, nullptr);
}

void Walking(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.ambush;
    parts::At("watching them walk to an ambush");
    if (s.unseen) {
        if (game::Awake(world, agent.actor)) return SetOff(world, agent, now);  // someone has come near: walk it
        if (now < s.deadline) return;
        if (Unwatched(world, roster, agent)) {
            Place(world, agent);
            Arrive(agent, now);
            return NoteRoom(world, agent);
        }
        if (now > s.deadline + kWatchedFor) Leave(agent, "watched all along");
        return;
    }
    if (std::hypot(agent.velocity.x, agent.velocity.y) > 20) s.movedAt = now;
    const bool stopped = now - s.movedAt > 2.0;
    const float off = Flat(agent.location, s.spot);
    if (off < kArrived && std::fabs(Feet(agent).z - s.spot.z) < 150) {
        // A step short of the spot a wall can be right before the gun, where on it there is room.
        if (off < kOnSpot || (s.squared && stopped) || !Cramped(world, agent, Feet(agent), s.watch)) {
            Arrive(agent, now);
            return NoteRoom(world, agent);
        }
        if (!s.squared) {
            s.squared = true;
            s.movedAt = now;
            activities::Finish(agent, s.walk);
            if (auto* controller = ControllerOf(agent)) {
                controller->MoveToLocation(game::ToGame(s.spot), 5.0f, false, true, false, true,
                                           traps::Rules(agent, s.spot), false);
            }
        }
        return;
    }
    const bool taken = s.walk.Any() && now - s.since > 1.0 && !activities::Ours(agent, s.walk);
    if (now <= s.deadline && !stopped && !taken) return;
    if (now <= s.deadline && s.reissues++ < 1) {
        s.movedAt = now;
        activities::Finish(agent, s.walk);
        Order(world, agent, true);  // the game's activity did not get them there
        return;
    }
    // Stopped short: here will do if the opening is in view from it, with room for the gun.
    if (SeesWatch(world, agent) && !Cramped(world, agent, Feet(agent), s.watch)) {
        StopWalk(agent);
        s.spot = Feet(agent);
        Arrive(agent, now);
        return NoteRoom(world, agent);
    }
    Leave(agent, "cannot get there");
}

void Hold(Agent& agent, double now) {
    State& s = agent.ambush;
    parts::At("waiting in ambush");
    if (s.brace) {
        if (now - s.ranAt > neoai::GetTuning().brace.holdSeconds || now < s.ranAt) return Leave(agent, "no more steps");
    } else if (neoai::AmbushStale(s.trouble, s.since, now)) {
        return Leave(agent, "nothing heard for a long while");
    }
    // Placement may work them a little way round their cover; anything else has taken them.
    if (agent.place.phase == placement::Phase::Idle && Flat(agent.location, s.spot) > kAdrift) {
        return Leave(agent, "taken elsewhere");
    }
    agent.aimUntil = std::max(agent.aimUntil, now + 0.6);  // the gun stays up
    if (s.brace) Face(agent, s.watch, now);
    // Aiming alone leaves many holding it at the floor: the game raises it for those it has
    // taken to be in a fight, and some it has let put the gun away.
    auto* character = static_cast<SDK::ACyberneticCharacter*>(agent.actor);
    if (!character->bIsStrafing) character->bIsStrafing = s.strafed = true;
    // The animation goes by the movement style's own flag, not the character's. Said again now
    // and then: one the game stops posing and then wakes starts over with the gun lowered.
    SDK::URoNMoveStyleComponent* style = character->MoveStyle;
    if (game::IsAlive(style) && (!style->bIsStrafing || now - s.stanceAt > kRestance)) {
        if (!style->bIsStrafing) s.strafed = true;
        style->bIsStrafing = true;
        style->OnRep_IsStrafing();
        s.stanceAt = now;
    }
    if (now - s.armedAt > kRearm && !game::IsAlive(agent.actor->GetEquippedItem())) {
        s.armedAt = now;
        SDK::UInventoryComponent* inventory = agent.actor->InventoryComp;
        if (game::IsAlive(inventory)) inventory->EquipLastEquippedWeapon(false, true);
    }
    // Held on the way every frame: the game turns them to whatever it makes of each noise. The
    // slack leaves placement's own point, a little above this one, alone.
    if (auto* controller = ControllerOf(agent)) {
        Look(controller, s.watch);
        const Vec3 looking = game::ToCore(controller->GetFocalPoint());
        if (s.focused && game::Distance(looking, s.watch) <= kSameAim) return;
        if (s.focused && !s.strayed) {  // once a wait: what took them off it, for the log
            s.strayed = true;
            const SDK::UObject* activity = controller->CurrentActivity;
            const SDK::UObject* combat = controller->CombatActivity;
            Note(agent, "eyes taken off the way, to %.0f,%.0f,%.0f (activity %s, combat %s)", looking.x, looking.y,
                 looking.z, game::IsAlive(activity) ? game::ClassName(activity).c_str() : "-",
                 game::IsAlive(combat) ? game::ClassName(combat).c_str() : "-");
        }
        s.focused = true;
        controller->K2_SetFocalPoint(game::ToGame(s.watch));
    }
}

// ---- Room for the gun ---------------------------------------------------------

// The trigger holds a shot while something is within the gun's length before their eyes, and a
// place that was weighed as clear need not be: they end a walk beside it, or the enemy is off to
// one side of what was watched. One who stands so steps to where it is not, back from what they
// face or to a side, with that still in view.
void MakeRoom(SDK::UWorld* world, Agent& agent, const Vec3& toward, double now) {
    State& s = agent.ambush;
    if (!(s.blockedCm > 0) || s.steps >= kSteps) return;
    if (now - s.roomAt < kRoomAgain && now >= s.roomAt) return;
    if (std::hypot(agent.velocity.x, agent.velocity.y) > 20 || !perf::HasTraces(8, Cfg().traceBudget)) return;
    s.roomAt = now;
    const float room = Room(world, agent, game::Eyes(agent.actor), toward, s.blockedCm);
    if (!(room > 0 && room < s.blockedCm)) return;
    auto* controller = ControllerOf(agent);
    if (!controller) return;
    ++s.steps;
    const Vec3 feet = Feet(agent);
    const Vec3 ahead = Unit({toward.x - feet.x, toward.y - feet.y, 0});
    const Vec3 side{-ahead.y, ahead.x, 0};
    const float back = s.blockedCm - room + kStepSpare;
    const Vec3 moves[] = {{-ahead.x * back, -ahead.y * back, 0},
                          {side.x * kStepAside, side.y * kStepAside, 0},
                          {-side.x * kStepAside, -side.y * kStepAside, 0},
                          {side.x * kStepAside - ahead.x * back, side.y * kStepAside - ahead.y * back, 0},
                          {-side.x * kStepAside - ahead.x * back, -side.y * kStepAside - ahead.y * back, 0}};
    for (const Vec3& move : moves) {
        const Vec3 asked{feet.x + move.x, feet.y + move.y, feet.z};
        Vec3 point;
        if (!OnFloor(world, asked, point) || Flat(point, asked) > 20) continue;
        const Vec3 eyes = EyesAt(agent, point);
        if (!game::ClearLine(world, eyes, toward, agent.actor, nullptr)) continue;
        const float left = Room(world, agent, eyes, toward, s.blockedCm);
        if (left > 0 && left < s.blockedCm) continue;
        controller->MoveToLocation(game::ToGame(point), 5.0f, false, true, false, true, traps::Rules(agent, point),
                                   false);
        s.spot = point;
        Note(agent, "something %.0f cm before the gun: stepping %.0f cm to make room", room, Flat(feet, point));
        return;
    }
    Note(agent, "something %.0f cm before the gun and nowhere to step to", room);
}

// ---- Running close by ---------------------------------------------------------

// What they turn to for steps heard at `where`: the opening those would come in by, when it can
// be seen from where they stand, else the sound itself.
void TurnTo(SDK::UWorld* world, Agent& agent, const Vec3& where) {
    State& s = agent.ambush;
    s.way = -1;
    s.waysOff = 0;
    s.watch = {where.x, where.y, Feet(agent).z + kChest};
    const rooms::Building& building = rooms::Get(world);
    const int mine = rooms::RoomOf(world, agent.location);
    const int theirs = rooms::RoomOf(world, where);
    if (mine < 0 || theirs < 0 || theirs == mine) return;
    const neoai::Route route = neoai::FindRoute(building.portals, theirs, where, mine, agent.location);
    if (!route.found || route.portals.empty()) return;
    const int index = route.portals.back();
    const Vec3 middle = building.ways[static_cast<std::size_t>(index)].middle;
    const Vec3 side = rooms::SideOf(building, index, mine, 100);
    const Vec3 into = Unit({side.x - middle.x, side.y - middle.y, 0});
    const Vec3 opening{middle.x + into.x * 20, middle.y + into.y * 20, Feet(agent).z + kChest};
    if (!game::ClearLine(world, game::Eyes(agent.actor), opening, agent.actor, nullptr)) return;
    s.way = index;
    s.waysOff = static_cast<int>(route.portals.size());
    s.watch = opening;
}

// Stops where they are and makes ready for whoever is coming: the waiting of an ambush, without
// the walk to a place.
void Brace(SDK::UWorld* world, Agent& agent, const Vec3& where, double now) {
    State& s = agent.ambush;
    parts::At("bracing for someone running");
    if (s.phase == Phase::Going) StopWalk(agent);
    activities::Mend(agent);
    placement::Cancel(agent, now);
    search::Cancel(agent);
    if (auto* controller = ControllerOf(agent)) {
        SDK::UBaseCombatActivity* combat = controller->CombatActivity;
        if (game::IsAlive(combat) && game::IsAlive(combat->CombatMoveActivity)) combat->FinishCombatMove(false);
        controller->StopMovement();
        // Footsteps alone leave the game calling them only suspicious, and the gun carried so:
        // some way off where they are looking.
        if (controller->GetAwarenessState() != SDK::EAIAwarenessState::Alerted) {
            controller->SetAwarenessState(SDK::EAIAwarenessState::Alerted);
        }
    }
    Unfocus(agent);
    s.brace = true;
    s.turnedAt = now;
    s.spot = Feet(agent);
    {
        const Gun gun = ReadGun(agent, now);
        s.blockedCm = gun.weapon ? gun.profile.handling.blockedCm : kUnknownBlockedCm;
    }
    s.steps = 0;
    s.roomAt = now;  // they are still stopping
    s.unseen = false;
    s.walk = {};
    s.strayed = false;
    s.candidates.clear();
    TurnTo(world, agent, where);
    Enter(agent, Phase::Holding, now);
    agent.memory.Alarm(now, true);  // whoever comes is no surprise
    ++g_tally.braced;
}

// Drugged, they may not wait to see who it is: they open fire at the way in, braced for whoever
// is behind it, through a shut door and whoever else may stand there. Only when the noise, which
// they could place, is right behind that way in, and it is `only` if that is one. False when they
// do not, or there is no way in to be seen to shoot at.
bool ShootAtWayIn(SDK::UWorld* world, Agent& agent, const Vec3& where, const neoai::Heard& heard, int only,
                  const char* why, double now) {
    State& s = agent.ambush;
    if (!Cfg().drugged || !Cfg().coverFire || now - s.paranoidAt < kParanoidAgain) return false;
    if (!heard.placed || !neoai::ShootsBlind(agent.traits, agent.Seed())) return false;
    const Gun gun = ReadGun(agent, now);
    if (!gun.weapon || gun.rounds <= 0) return false;
    Brace(world, agent, where, now);
    if (s.way < 0 || s.waysOff != 1 || (only >= 0 && s.way != only) ||
        !game::ClearLine(world, game::Eyes(agent.actor), s.watch, agent.actor, nullptr)) {
        return true;
    }
    const int rounds = static_cast<int>(neoai::GetTuning().drugged.blindRounds);
    std::string about;
    if (Cfg().log) {
        char text[200];
        snprintf(text, sizeof text, "drugged, at the way in: %s just now, %.0f cm off, sounding %.0f, %s", why,
                 heard.path.distance, heard.distance, walls::Between(heard.path).c_str());
        about = text;
    }
    if (fire::StartBlind(agent, s.watch, rounds, neoai::CoverFire::Spray, ShooterOf(agent, gun, now), false, now,
                         about)) {
        s.paranoidAt = now;
        ++g_tally.paranoid;
        Note(agent, "%s: drugged, fires %d rounds at the way in", why, rounds);
    }
    return true;
}

// A gun in hand, or one put away that Hold will draw.
bool Armed(const Agent& agent, double now) {
    if (ReadGun(agent, now).weapon) return true;
    SDK::UInventoryComponent* inventory = agent.actor->InventoryComp;
    return game::IsAlive(inventory) && game::IsAlive(inventory->GetLastEquippedWeapon());
}

// Someone of the other side at the fastest jog where they can hear it: once for each time it starts, they
// make up their mind whether to brace, by the difficulty (neoai::BracesForRunner).
void ListenForRunners(SDK::UWorld* world, const Roster& roster, Agent& agent, double now) {
    State& s = agent.ambush;
    if (now - s.listenedAt < kListen && now >= s.listenedAt) return;
    s.listenedAt = now;
    if (s.phase == Phase::Sprung) return;
    const bool busy =
        now - agent.seenAt < kInItFor || now - agent.shotAtAt < kInItFor || now - agent.woundedAt < kInItFor;
    const neoai::Tuning::Brace& tuning = neoai::GetTuning().brace;
    // For the log: what is heard of anyone on the move nearby, and why it is let be.
    if (Cfg().trace) {
        for (const Agent* other : roster.All()) {
            if (other == &agent || other->down || !IsThreat(agent, *other)) continue;
            const float speed = std::hypot(other->velocity.x, other->velocity.y);
            const float distance = game::Distance(agent.location, other->location);
            if (speed <= 40 || distance > neoai::GetTuning().hearing.stepsCm.back() || now - s.saidAt < 0.5) continue;
            s.saidAt = now;
            Note(agent, "steps %.0f cm off at %.0f cm/s, %s%s", distance, speed, neoai::SoundName(senses::StepOf(*other)),
                 busy ? ", but already in it" : "");
        }
    }
    if (busy) return;
    const Agent* runner = nullptr;
    neoai::Heard heard;
    float off = 0;
    for (const Agent* other : roster.All()) {
        if (other == &agent || other->down || !IsThreat(agent, *other)) continue;
        if (std::hypot(other->velocity.x, other->velocity.y) <= kOnTheMove ||
            senses::StepOf(*other) != neoai::SoundKind::StandJogLow) {
            continue;
        }
        // Heard plainly is what it takes: a rumour of somebody out in the yard is not.
        const float open = neoai::HowHeard(neoai::SoundKind::StandJogLow, senses::OpenPath(agent, other->location)).known
                               ? game::Distance(agent.location, other->location)
                               : -1.0f;
        if (open < 0 || (runner && open >= heard.distance) || !perf::HasTraces(1, Cfg().traceBudget)) continue;
        const neoai::Heard here = senses::Hears(world, agent, neoai::SoundKind::StandJogLow, other->location,
                                                game::Eyes(other->actor), other->actor);
        if (!here.known || (runner && here.distance >= heard.distance)) continue;
        runner = other;
        heard = here;
        off = open;
    }
    if (!runner) return;
    s.ranAt = now;
    const bool fresh = neoai::NoteTrouble(s.runner, runner->location, now, tuning.quietSeconds);
    const Vec3 where = senses::Placed(agent, *runner, neoai::Noise::Footstep, runner->location, heard.distance, now);
    if (s.phase == Phase::Holding) {
        if (s.brace && now - s.turnedAt > kTurnTo) {  // the steps move on
            s.turnedAt = now;
            Unfocus(agent);
            TurnTo(world, agent, where);
        }
        return;
    }
    if (!fresh || s.phase == Phase::Choosing) return;
    ++g_tally.runners;
    const neoai::Difficulty level = resolve::Level(world);
    const bool cares = neoai::BracesForRunner(level, agent.id, s.runner.episode);
    if (!cares || !Armed(agent, now)) {
        Note(agent, "hears %s running %.0f cm off, sounding %.0f, %s (%s): %s", game::Name(runner->actor).c_str(), off,
             heard.distance, walls::Between(heard.path).c_str(), neoai::DifficultyName(level),
             cares ? "nothing to meet it with" : "thinks nothing of it");
        return;
    }
    // Not even the drugged shoot at steps beyond a floor, two walls or out of doors.
    if (ShootAtWayIn(world, agent, where, heard, -1, "hears running", now)) return;
    Brace(world, agent, where, now);
    Note(agent, "hears %s running %.0f cm off, sounding %.0f, %s%s (%s): braces for it",
         game::Name(runner->actor).c_str(), off, heard.distance, walls::Between(heard.path).c_str(),
         heard.placed ? "" : ", too shut away to shoot at", neoai::DifficultyName(level));
}

// ---- A late shot ----------------------------------------------------------------

// Their allowance for dithering is spent and they have not fired: the trigger is pulled for them,
// through NeoAI's own checks (fire::HoldTrigger), so a wall, a friend or an enemy not to be seen
// still holds it.
void Press(const Roster& roster, Agent& agent, double now) {
    State& s = agent.ambush;
    if (!Cfg().fireDiscipline || agent.lastShot >= s.since) return;  // they are at it
    const Agent* enemy = Nearest(roster, agent, now);
    if (!enemy) return;
    if (!s.pressed) {
        ++g_tally.pressed;
        Note(agent, "no shot %.1f s after seeing them: pulling the trigger", now - s.since);
    }
    s.pressed = true;
    s.pressAt = enemy->location;
    if (auto* controller = ControllerOf(agent)) controller->K2_SetFocalPoint(game::ToGame(s.pressAt));
    Face(agent, s.pressAt, now);
    agent.urge.target = enemy->id;
    agent.urge.until = now + kUrge;
}

void Run(SDK::UWorld* world, Roster& roster, Agent& agent, double now, int& weighed) {
    State& s = agent.ambush;
    if (s.phase == Phase::Idle) {
        if (s.trouble.episode != 0 && s.trouble.episode != s.decided) Decide(world, agent, now);
        return;
    }
    // Found by the trouble, or in it: what they do about it is no longer this.
    const Agent* enemy = Nearest(roster, agent, now);
    const float sighted = enemy ? game::Distance(agent.location, enemy->location) : -1;
    if (s.phase == Phase::Sprung) {
        const bool behind = sighted >= 0 && sighted < kClose &&
                            game::BearingDegrees(game::Forward(agent.actor), agent.location, s.watch) > 90;
        if (behind) return Leave(agent, "someone is upon them");
        if (now - s.since > neoai::GetTuning().ambush.sprungSeconds) return Leave(agent, "it has started");
        agent.aimUntil = std::max(agent.aimUntil, now + 0.6);
        if (enemy && agent.lastShot < s.since) MakeRoom(world, agent, enemy->location, now);
        if (s.limit >= 0 && now - s.since >= s.limit) Press(roster, agent, now);
        if (!s.told && agent.lastShot >= s.since) {
            s.told = true;
            Note(agent, "first round %.2f s after seeing them (their wait %.2f s)", agent.lastShot - s.since, s.limit);
        } else if (!s.told && !s.late && now - s.since > s.limit + 0.75f) {
            s.late = true;
            Note(agent, "no round %.1f s after seeing them: %s; trigger: %s %s", now - s.since, agent.decision.c_str(),
                 agent.engage.gate, agent.engage.held.c_str());
        }
        return;
    }
    if (s.phase == Phase::Holding) {
        if (sighted >= 0) {
            Note(agent, "sprung: enemy in view %.0f cm off after %.1f s waiting", sighted, now - s.since);
            ++g_tally.sprung;
            Unlook(agent);  // the gun is the game's to aim now
            // Their time to take it in, which is all the trigger waits for too (fire.cpp).
            const auto sight = agent.sights.find(enemy->id);
            s.limit = sight != agent.sights.end() ? static_cast<float>(std::max(sight->second.actsAt - now, 0.0)) : 0.0f;
            s.pressed = s.told = s.late = false;
            Enter(agent, Phase::Sprung, now);
            return;
        }
        if (agent.woundedAt > s.since) return Leave(agent, "hit");
        if (now - s.since > kRoomAgain) MakeRoom(world, agent, s.watch, now);
        return Hold(agent, now);
    }
    if (sighted >= 0) return Leave(agent, "found them first");
    if (agent.woundedAt > s.joinedAt || agent.shotAtAt > s.joinedAt) return Leave(agent, "under fire");

    switch (s.phase) {
        case Phase::Waiting: {
            if (neoai::AmbushStale(s.trouble, s.since, now)) return Leave(agent, "all quiet again");
            if (now < s.goAt) return;
            // The game would not walk them: theirs to count off (move_unseen) or wait out.
            if (neoai::GetTuning().ambush.moveUnseen <= 0 && !game::Awake(world, agent.actor)) return;
            s.tried.clear();
            {
                const Gun gun = ReadGun(agent, now);
                s.blockedCm = gun.weapon ? gun.profile.handling.blockedCm : kUnknownBlockedCm;
            }
            s.steps = 0;
            Enter(agent, Phase::Choosing, now);
            if (!Choose(world, roster, agent)) {
                ++g_tally.nowhere;
                Leave(agent, "nowhere to watch from here");
            }
            return;
        }
        case Phase::Choosing: {
            parts::At("weighing places for an ambush");
            while (weighed < kPerFrame && s.next < s.candidates.size() && perf::HasTraces(12, Cfg().traceBudget)) {
                const Vec3 point = s.candidates[s.next++];
                Weigh(world, roster, agent, point);
                ++weighed;
            }
            if (s.next < s.candidates.size()) return;
            if (s.best >= 0) return StartWalk(world, agent, now);
            if (s.tried.size() < 3 && Choose(world, roster, agent)) return;  // the next best opening
            ++g_tally.nowhere;
            Leave(agent, "nowhere to watch from");
            return;
        }
        case Phase::Going: return Walking(world, roster, agent, now);
        default: return;
    }
}

}  // namespace

const char* PhaseName(Phase phase) {
    switch (phase) {
        case Phase::Waiting: return "waiting to move";
        case Phase::Choosing: return "choosing";
        case Phase::Going: return "going";
        case Phase::Holding: return "holding";
        case Phase::Sprung: return "sprung";
        default: return "idle";
    }
}

void Heard(SDK::UWorld* world, Roster& roster, neoai::Commotion what, const Vec3& at, const Agent* maker, double now) {
    if (!Cfg().ambush || !Cfg().senses) return;
    parts::Run(Part::Ambush, "hearing a commotion", [&] {
        for (Agent* agent : roster.All()) {
            if (agent != maker && Suspect(*agent) && agent->Active()) Listen(world, *agent, what, at, maker, now);
        }
    });
}

void Banged(SDK::UWorld* world, Roster& roster, const Vec3& at, const Agent* maker, double now) {
    if (!Cfg().brace || !Cfg().drugged || !Cfg().senses) return;
    parts::Run(Part::Ambush, "shooting at a door being broken in", [&] {
        const rooms::Building& building = rooms::Get(world);
        int door = -1;
        for (int i = 0; i < static_cast<int>(building.ways.size()); ++i) {
            const Vec3& middle = building.ways[static_cast<std::size_t>(i)].middle;
            if (std::fabs(middle.z - at.z) < 150 && Flat(middle, at) < kOfThatDoor &&
                (door < 0 || Flat(middle, at) < Flat(building.ways[static_cast<std::size_t>(door)].middle, at))) {
                door = i;
            }
        }
        if (door < 0) return;
        const Vec3 middle = building.ways[static_cast<std::size_t>(door)].middle;
        const Vec3 normal = building.ways[static_cast<std::size_t>(door)].normal;
        const neoai::Portal& portal = building.portals[static_cast<std::size_t>(door)];
        const walls::Line line = senses::DoorLine(world, at, maker ? maker->actor : nullptr);
        for (Agent* agent : roster.All()) {
            if (!Suspect(*agent) || !agent->traits.drugged || !agent->Active() || !Free(*agent) || agent == maker ||
                (maker && !IsThreat(*agent, *maker)) || agent->ambush.phase == Phase::Sprung ||
                now - agent->seenAt < kInItFor || Flat(agent->location, middle) > kOwnDoor) {
                continue;
            }
            // The door of the very room they are in, heard as such: not one next door, or upstairs.
            const int mine = rooms::RoomOf(world, agent->location);
            if (mine < 0 || (portal.a != mine && portal.b != mine) || rooms::OtherFloor(agent->location, middle)) continue;
            const neoai::Heard heard = senses::Hears(world, *agent, neoai::SoundKind::Break, line);
            if (!heard.placed) continue;
            // From beyond the door, as they would hear somebody come: the way in is then this one.
            const Vec3 to{agent->location.x - middle.x, agent->location.y - middle.y, 0};
            const float side = to.x * normal.x + to.y * normal.y < 0 ? 1.0f : -1.0f;
            const Vec3 beyond{middle.x + normal.x * side * 100, middle.y + normal.y * side * 100, agent->location.z};
            ShootAtWayIn(world, *agent, beyond, heard, door, "hears a door being broken in", now);
        }
    });
}

bool LieInWait(Agent& agent, const Vec3& where, double now) {
    State& s = agent.ambush;
    if (!Cfg().ambush || !Cfg().senses || !SensesHooked() || !parts::On(Part::Ambush) || s.phase != Phase::Idle ||
        !Suspect(agent) || !Free(agent) || !ReadGun(agent, now).weapon) {
        return false;
    }
    neoai::NoteTrouble(s.trouble, where, now);
    s.trouble.where = where;
    s.noise = neoai::Commotion::Shout;
    s.decided = s.trouble.episode;
    ++g_tally.joined;
    Enter(agent, Phase::Waiting, now);
    s.joinedAt = s.goAt = now;
    agent.memory.Alarm(now, true);
    Note(agent, "got away, and means to lie in wait for whoever follows");
    return true;
}

void Update(SDK::UWorld* world, Roster& roster, double now, bool change) {
    const bool on =
        change && (Cfg().ambush || Cfg().brace) && Cfg().senses && SensesHooked() && parts::On(Part::Ambush);
    const std::vector<Agent*>& all = roster.All();
    int weighed = 0;
    ++g_turn;
    for (std::size_t i = 0; i < all.size(); ++i) {
        Agent& agent = *all[(i + g_turn) % all.size()];
        if (!Suspect(agent)) continue;
        State& s = agent.ambush;
        // The game freezes the body of one it is not drawing: an ambusher behind a shut door
        // would be seen raising the gun only once the door is open.
        if (game::IsAlive(agent.actor, agent.index)) {
            const auto* player = SDK::UGameplayStatics::GetPlayerPawn(agent.actor, 0);
            if (on && (s.phase == Phase::Holding || s.phase == Phase::Sprung) && player &&
                game::Distance(game::Location(player), agent.location) < kPosedNear) {
                pose::Keep(agent.actor, agent.pose, pose::Ambushing);
            } else {
                pose::Release(agent.actor, agent.pose, pose::Ambushing);
            }
        }
        if (!on) {
            if (s.phase != Phase::Idle) {
                parts::Cleanup(Part::Ambush, "standing down", [&] { End(agent); });
                s.phase = Phase::Idle;
            }
            s.decided = s.trouble.episode;  // nothing saved up for when it is on again
            continue;
        }
        // Either of the two switched off on its own: what is under way by it is dropped.
        if (s.phase != Phase::Idle && !(s.brace ? Cfg().brace : Cfg().ambush)) {
            parts::Cleanup(Part::Ambush, "standing down", [&] { End(agent); });
            s.phase = Phase::Idle;
        }
        if (!Cfg().ambush) s.decided = s.trouble.episode;
        if (Cfg().brace) {
            parts::Run(Part::Ambush, "listening for someone running", [&] {
                if (Free(agent)) ListenForRunners(world, roster, agent, now);
            });
        }
        if (s.phase == Phase::Idle && (s.trouble.episode == 0 || s.trouble.episode == s.decided)) continue;
        parts::Run(Part::Ambush, "setting an ambush", [&] {
            if (!Free(agent)) {
                s.decided = s.trouble.episode;
                Leave(agent, "out of the fight");
                return;
            }
            Run(world, roster, agent, now, weighed);
        });
    }
}

bool Going(const Agent& agent) { return agent.ambush.phase == Phase::Going; }

bool Owns(const Agent& agent) { return agent.ambush.phase != Phase::Idle; }

bool Watching(const Agent& agent, Vec3& at) {
    if (agent.ambush.phase != Phase::Holding) return false;
    at = agent.ambush.watch;
    return true;
}

bool ActionWanted(const Agent& agent, tactics::Move move) {
    return move == tactics::Move::Other || !Owns(agent);
}

bool MayHesitate(const Agent& agent, double now) {
    const State& s = agent.ambush;
    return s.phase != Phase::Sprung || s.limit < 0 || now - s.since < s.limit;
}

void Release(Agent& agent, const char* why) {
    if (agent.ambush.phase == Phase::Idle) return;
    parts::Cleanup(Part::Ambush, "letting them be", [&] { Leave(agent, why); });
    agent.ambush.phase = Phase::Idle;
}

void Reset() {
    g_tally = {};
    g_logged = 0;
}

std::string Describe(const Agent& agent) {
    const State& s = agent.ambush;
    if (s.phase == Phase::Idle) return {};
    char line[120];
    snprintf(line, sizeof line, "%s: %s%s", s.brace ? "braced" : "ambush", PhaseName(s.phase),
             s.brace                                                ? " for someone running"
             : s.phase == Phase::Holding || s.phase == Phase::Sprung ? " on a way in"
                                                                     : "");
    return line;
}

std::string Status(const Agent& agent) {
    const State& s = agent.ambush;
    char line[360];
    // No spaces inside a value: the stage's replies are read word by word.
    snprintf(line, sizeof line,
             "phase=%d episode=%d decided=%d noise=%d heard=%.0f,%.0f,%.0f way=%d watch=%.0f,%.0f,%.0f "
             "spot=%.0f,%.0f,%.0f shown=%.2f unseen=%d brace=%d limit=%.2f pressed=%d",
             static_cast<int>(s.phase), s.trouble.episode, s.decided, static_cast<int>(s.noise), s.trouble.where.x,
             s.trouble.where.y, s.trouble.where.z, s.way, s.watch.x, s.watch.y, s.watch.z, s.spot.x, s.spot.y,
             s.spot.z, s.shown, static_cast<int>(s.unseen), static_cast<int>(s.brace), s.limit,
             static_cast<int>(s.pressed));
    return line;
}

std::string Report() {
    const Tally& t = g_tally;
    if (!t.heard && !t.joined && !t.declined && !t.set && !t.sprung && !t.left && !t.nowhere && !t.runners &&
        !t.paranoid) {
        return {};
    }
    char text[320];
    snprintf(text, sizeof text,
             "ambush: %d heard trouble, %d set out, %d did not, %d found nowhere, %d in place, %d sprung, %d left off; "
             "%d heard running, %d braced, %d shot at the way in; %d shots pulled for them",
             t.heard, t.joined, t.declined, t.nowhere, t.set, t.sprung, t.left, t.runners, t.braced, t.paranoid,
             t.pressed);
    g_tally = {};
    return text;
}

}  // namespace mod::ambush
