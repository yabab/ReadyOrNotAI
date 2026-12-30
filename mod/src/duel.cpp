#include "duel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include <neoai/tuning.h>

#include "agents.h"
#include "config.h"
#include "game.h"
#include "log.h"
#include "mind.h"
#include "movement.h"
#include "parts.h"
#include "perf.h"
#include "resolve.h"
#include "senses.h"

namespace mod::duel {
namespace {

using neoai::DodgeWay;
using neoai::Lean;
using neoai::Vec3;

constexpr double kInView = 0.35;         // s since the last look that found them
constexpr float kOnThem = 20.0f;         // degrees the gun may be off for the aim to come on
constexpr double kSampleEvery = 0.05;    // s between two measurements of the aimed part
constexpr float kSmoothing = 0.1f;       // s
constexpr float kIdle = 8.0f;            // cm/s that breathing and swaying come to
constexpr double kLostFor = 0.25;        // s a gun may swing off them and still count as on
constexpr float kPassing = 35.0f;        // cm from the chest a line of fire still counts as on it
constexpr double kChanceLasts = 0.3;     // s the odds last worked out are good for
constexpr double kLeanHeld = 1.0;        // s a dodge's lean lasts at least, once made
constexpr float kDazed = 0.3f;
constexpr int kTraces = 12;              // the most one dodge is likely to cost, and as much again at cover

int g_ducks = 0, g_leans = 0, g_steps = 0, g_stayed = 0;

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

const SDK::FName& BoneOf(int part) {
    static const SDK::FName head = game::MakeName(L"head"), spine = game::MakeName(L"spine_3"),
                            pelvis = game::MakeName(L"pelvis");
    using neoai::BodyPart;
    if (part == static_cast<int>(BodyPart::Head)) return head;
    if (part == static_cast<int>(BodyPart::Pelvis) || part == static_cast<int>(BodyPart::LeftLeg) ||
        part == static_cast<int>(BodyPart::RightLeg)) {
        return pelvis;
    }
    return spine;
}

bool Seen(const Agent& agent, neoai::ActorId id, double now) {
    const auto sight = agent.sights.find(id);
    return sight != agent.sights.end() && sight->second.visible > 0 && now >= sight->second.last &&
           now - sight->second.last <= kInView && !agent.Blinded();
}

// Whom they have their mind on shooting: the one the trigger is on, else the one they mean
// to take on, else whoever they last aimed at.
const Agent* Mark(const Roster& roster, const Agent& agent, double now) {
    const neoai::ActorId options[] = {agent.volley.active ? agent.volley.target : 0,
                                      now - agent.engage.seen < 1.0 ? agent.engage.target : 0, agent.chosenThreat,
                                      agent.aim.target};
    for (const neoai::ActorId id : options) {
        if (!id || !Seen(agent, id, now)) continue;
        const Agent* other = roster.ById(id);
        if (other && !other->down && game::IsAlive(other->actor, other->index)) return other;
    }
    return nullptr;
}

// Measures how fast the aimed part crosses their view.
void Follow(Agent& agent, const Agent& target, double now) {
    State& s = agent.duel;
    auto* mesh = target.actor->Mesh;
    if (!game::IsAlive(mesh)) return;
    const int part = agent.aim.target == target.id ? agent.aim.part : -1;
    const double seconds = now - s.sampledAt;
    if (s.followed == target.id && s.part == part && seconds >= 0 && seconds < kSampleEvery) return;
    const Vec3 at = game::ToCore(mesh->GetSocketLocation(BoneOf(part)));
    const Vec3 view = game::Eyes(agent.actor);
    const Vec3 eyes = view - game::Location(agent.actor);
    if (s.followed == target.id && s.part == part && seconds > 0 && seconds < 0.5) {
        const float step = static_cast<float>(seconds);
        // Their own walk is counted in their aim already; their own lean is not.
        const Vec3 moved = (at - s.at) - (eyes - s.eyes);
        const Vec3 line = at - view;
        const float length = std::sqrt(std::max(Dot(line, line), 1.0f));
        const float along = Dot(moved, line) / length;
        const float speed = std::sqrt(std::max(Dot(moved, moved) - along * along, 0.0f)) / step;
        const float felt = std::clamp(speed - kIdle, 0.0f, 1500.0f);
        s.across += (felt - s.across) * std::min(step / kSmoothing, 1.0f);
    } else if (s.followed != target.id || !(seconds >= 0 && seconds < 0.5)) {
        const Vec3 line = target.location - agent.location;
        const float length = std::sqrt(std::max(Dot(line, line), 1.0f));
        const float along = Dot(target.velocity, line) / length;
        s.across = std::sqrt(std::max(Dot(target.velocity, target.velocity) - along * along, 0.0f));
    }
    s.followed = target.id;
    s.part = part;
    s.at = at;
    s.eyes = eyes;
    s.sampledAt = now;
}

bool GunUp(const Agent& agent) {
    auto* weapon = agent.actor->GetEquippedWeapon();
    return game::IsAlive(weapon) && !weapon->bReloading && (agent.actor->bAiming || agent.actor->bIsStrafing);
}

void Aim(const Roster& roster, Agent& agent, double now) {
    State& s = agent.duel;
    const float seconds = static_cast<float>(std::clamp(now - s.updatedAt, 0.0, 0.1));
    s.updatedAt = now;
    const Agent* target = Mark(roster, agent, now);
    if (!target) {
        neoai::LoseAim(agent.aim, seconds);
        if (agent.aim.built <= 0) agent.aim = {};
        return;
    }
    Follow(agent, *target, now);
    if (!GunUp(agent) || !senses::Reacted(agent, target->id, now)) return;
    const Vec3 to = target->location - game::Eyes(agent.actor);
    if (game::AngleDegrees(game::WeaponDirection(agent.actor), to) > kOnThem) return;
    neoai::BuildAim(agent.aim, target->id, -1, s.across, seconds, agent.traits);
}

// The gun that has been on them longest, of those they can see; notes the others.
const GunOn* UnderGun(const Roster& roster, Agent& agent, double now) {
    State& s = agent.duel;
    s.under = 0;
    for (const auto& [id, sight] : agent.sights) {
        if (!Seen(agent, id, now)) continue;
        const Agent* other = roster.ById(id);
        if (!other || !other->Active() || !game::IsAlive(other->actor, other->index) || !IsThreat(agent, *other) ||
            !GunOnThem(*other, agent)) {
            continue;
        }
        GunOn& gun = s.guns[id];
        if (now - gun.last > kLostFor || now < gun.last) {
            gun.since = now;
            // Seen already, so no surprise: only how long this one takes to sink in.
            neoai::Sighting sighting;
            sighting.difficulty = resolve::Level();
            sighting.skill = agent.skill;
            sighting.stress = agent.stress;
            sighting.drugged = agent.traits.drugged;
            gun.reaction = neoai::ReactionDelay(sighting, agent.Seed());
        }
        gun.last = now;
    }
    const GunOn* longest = nullptr;
    for (auto it = s.guns.begin(); it != s.guns.end();) {
        if (now - it->second.last > kLostFor || now < it->second.last) {
            it = s.guns.erase(it);
            continue;
        }
        if (!longest || it->second.since - it->second.reaction < longest->since - longest->reaction) {
            longest = &it->second;
            s.under = it->first;
        }
        ++it;
    }
    return longest;
}

// The chance they give a shot they could take right now; 0 when they cannot take one.
float ReadyShot(const Agent& agent, double now) {
    auto* weapon = agent.actor->GetEquippedWeapon();
    if (!game::IsAlive(weapon) || weapon->bReloading || now - agent.chanceAt > kChanceLasts ||
        now - agent.lastShot < weapon->FireRate + std::max(weapon->RefireDelay, 0.0f)) {
        return 0;
    }
    return agent.perceivedChance;
}

// Another lean than the one they are in, going as far as it happens to, with room for it. At
// `cover`, whoever judges it takes none that shows more of them. False when there is none.
bool AnotherLean(SDK::UWorld* world, Agent& agent, const Agent& from, bool cover, lean::Amount& out) {
    if (!Cfg().lean) return false;
    const Lean now = lean::Current(agent);
    lean::Points upright;
    if (!lean::Leaned(agent, Lean::None, upright)) return false;
    const float yaw = std::atan2(from.location.y - agent.location.y, from.location.x - agent.location.x);
    // A lean is made to either side of where they face.
    if (game::BearingDegrees(game::Forward(agent.actor), agent.location, from.location) > 45) return false;
    const Vec3 eye = lean::ToWorld(upright.eye, agent.location, yaw), chest = lean::ToWorld(upright.chest, agent.location, yaw);
    const bool careful = cover && neoai::DrawLean(agent.traits, agent.Seed()).judges;
    const Vec3 theirs = game::Eyes(from.actor);
    const auto shows = [&](const lean::Points& p) {  // head and chest: 0 to 2
        int seen = 0;
        for (const Vec3& each : {p.head, p.chest}) {
            seen += game::ClearLine(world, theirs, lean::ToWorld(each, agent.location, yaw), agent.actor, from.actor);
        }
        return seen;
    };
    lean::Points present;
    const int shown = careful && lean::Leaned(agent, lean::Now(agent), present) ? shows(present) : 2;
    const float share = neoai::DodgeLean(agent.Seed());
    std::vector<lean::Amount> room;
    for (const Lean each : {Lean::Left, Lean::Right, Lean::Down, Lean::DownLeft, Lean::DownRight}) {
        if (each == now) continue;
        const lean::Amount amount = lean::Between({}, lean::Full(each), share);
        lean::Points leaned;
        if (!lean::Leaned(agent, amount, leaned)) continue;
        if (!game::ClearLine(world, eye, lean::ToWorld(leaned.eye, agent.location, yaw), agent.actor, from.actor) ||
            !game::ClearLine(world, chest, lean::ToWorld(leaned.chest, agent.location, yaw), agent.actor, from.actor)) {
            continue;
        }
        if (shown < 2 && shows(leaned) > shown) continue;
        room.push_back(amount);
    }
    // Back upright is a change too.
    if (now != Lean::None && (shown == 2 || shows(upright) <= shown)) room.push_back({});
    if (room.empty()) return false;
    out = room[neoai::MixSeed(agent.id, static_cast<std::uint64_t>(agent.duel.dodges) + agent.draws) % room.size()];
    return true;
}

// To either side of the line between them, in either order, then the same half as far.
std::vector<Vec3> Aside(const Agent& agent, const Agent& from, std::uint64_t seed) {
    const Vec3 line = from.location - agent.location;
    const float length = std::max(std::hypot(line.x, line.y), 1.0f);
    const float reach = neoai::GetTuning().dodge.stepCm, side = seed % 2 ? 1.0f : -1.0f;
    const Vec3 left{-line.y / length, line.x / length, 0};
    std::vector<Vec3> out;
    for (const float by : {side * reach, -side * reach, side * reach * 0.6f, -side * reach * 0.6f}) {
        out.push_back({agent.location.x + left.x * by, agent.location.y + left.y * by, agent.location.z});
    }
    return out;
}

bool AtCover(const Agent& agent) {
    return agent.place.phase == placement::Phase::Holding;
}

void Dodge(SDK::UWorld* world, Roster& roster, Agent& agent, const GunOn* on, double now) {
    State& s = agent.duel;
    const Agent* from = on ? roster.ById(s.under) : nullptr;
    if (!from) return;
    if (now < s.nextDodge && s.nextDodge - now < 60) return;
    auto* body = static_cast<SDK::ACyberneticCharacter*>(agent.actor);
    // Nothing to do with their hands or feet but what they are at.
    if (agent.volley.active || agent.blind.active || agent.surrenderLatched || agent.Impairment() > kDazed ||
        body->bIsFleeing || body->IsTakingHostage() || body->IsPlayingDead() ||
        !game::IsAlive(agent.actor->GetEquippedWeapon()) || tactics::Charging(agent, now) ||
        (resolve::Standing(agent, now) && agent.stand.what != neoai::Defiance::Fight)) {
        return;
    }
    neoai::GunOnMe gun;
    gun.seen = true;
    gun.seconds = static_cast<float>(now - on->since);
    gun.reaction = on->reaction;
    gun.shot = ReadyShot(agent, now);
    if (!neoai::ShouldDodge(gun)) return;
    const bool cover = AtCover(agent);
    if (!perf::HasTraces(cover ? 2 * kTraces : kTraces, Cfg().traceBudget)) return;  // next frame

    const float pause = neoai::DodgePause(resolve::Level(), agent.skill, agent.Seed());
    s.nextDodge = now + pause;
    if (!neoai::WillDodge(agent.skill, agent.Seed())) {
        ++g_stayed;
        return;
    }
    const bool duck = cover && agent.place.peeking && agent.place.hide != agent.place.peek;
    lean::Amount other;
    const bool lean = !duck && AnotherLean(world, agent, *from, cover, other);
    const std::uint64_t seed = agent.Seed();
    DodgeWay way = neoai::ChooseDodge(duck, !cover, lean, !cover && movement::MayStep(agent, now), seed);
    if (way == DodgeWay::Step && !movement::StepAside(world, roster, agent, Aside(agent, *from, seed), now)) {
        way = lean ? DodgeWay::Lean : DodgeWay::None;  // nowhere to step to
    }
    if (way == DodgeWay::Duck) {
        agent.place.peeking = false;
        agent.place.switchAt = now + std::max(static_cast<double>(pause), 0.6);
        ++g_ducks;
    } else if (way == DodgeWay::Lean) {
        lean::Dodge(agent, other, now + std::max(static_cast<double>(pause), kLeanHeld));
        ++g_leans;
    } else if (way == DodgeWay::Step) {
        ++g_steps;
    } else {
        return;
    }
    s.way = way;
    s.dodgedAt = now;
    ++s.dodges;
    if (Cfg().trace) {
        char leaning[32] = "";
        if (way == DodgeWay::Lean) {
            std::snprintf(leaning, sizeof leaning, " %s %.0f%%", lean::Name(lean::Direction(other)), lean::Share(other) * 100);
        }
        Log("dodge: %s %s%s, under %s's gun for %.2f s (took %.2f to see it), own shot %.2f, next in %.1f s",
            game::Name(agent.actor).c_str(), neoai::DodgeWayName(way), leaning, game::Name(from->actor).c_str(), gun.seconds,
            gun.reaction, gun.shot, pause);
    }
}

}  // namespace

bool GunOnThem(const Agent& holder, const Agent& target) {
    if (!game::IsAlive(holder.actor->GetEquippedWeapon()) || holder.actor->bLowReadyPointUp ||
        holder.actor->bLowReadyPointDown) {
        return false;
    }
    // The player's gun goes where they look; an AI's may lag behind its eyes.
    const Vec3 eyes = game::Eyes(holder.actor);
    const Vec3 along = holder.ai ? game::WeaponDirection(holder.actor) : game::ViewDirection(holder.actor);
    const Vec3 to = target.location + Vec3{0, 0, 30} - eyes;
    const float ahead = Dot(to, along);
    if (ahead <= 0) return false;
    const float off = std::sqrt(std::max(Dot(to, to) - ahead * ahead, 0.0f));
    return off <= kPassing || game::AngleDegrees(along, to) <= neoai::GetTuning().dodge.gunOnDegrees;
}

float Across(const Agent& agent, neoai::ActorId target, double now, float otherwise) {
    const State& s = agent.duel;
    return s.followed == target && target && now >= s.sampledAt && now - s.sampledAt < 0.3 ? s.across : otherwise;
}

void Update(SDK::UWorld* world, Roster& roster, double now, bool change) {
    for (Agent* agent : roster.All()) {
        agent->duel.under = 0;
        if (!agent->ai || !agent->Active() || !game::IsAlive(agent->actor, agent->index)) continue;
        parts::Run(parts::Part::Dodging, "their aim and the guns on them", [&] {
            const GunOn* on = UnderGun(roster, *agent, now);
            if (agent->role != neoai::Role::Suspect && agent->role != neoai::Role::Swat) return;
            Aim(roster, *agent, now);
            if (change && Cfg().dodge) Dodge(world, roster, *agent, on, now);
        });
    }
}

std::string Report() {
    if (!g_ducks && !g_leans && !g_steps && !g_stayed) return {};
    char text[160];
    std::snprintf(text, sizeof text, "dodging: %d ducked, %d changed lean, %d stepped aside, %d stayed under a gun", g_ducks,
                  g_leans, g_steps, g_stayed);
    g_ducks = g_leans = g_steps = g_stayed = 0;
    return text;
}

void Reset() {
    g_ducks = g_leans = g_steps = g_stayed = 0;
}

}  // namespace mod::duel
