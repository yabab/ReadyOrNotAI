// What a civilian does about what they have sensed, and where they go.
#include "neoai/civilian.h"

#include <algorithm>
#include <cmath>

#include "math.h"

namespace neoai {
namespace {

using State = CivilianState;

// How pressing each rule is; a higher one takes over at once.
int Rank(const CivilianDecision& decision) {
    switch (decision.rule) {
        case 1: return 10;
        case kOutOfGas: return 9;
        case 9: return 8;
        case 2: return 7;
        case 3:
        case 4: return 6;
        case 5: return 5;
        case 6: return 4;
        case 7: return 3;
        case 8: return 2;
        default: return 1;
    }
}

CivilianDecision Make(State state, int rule, const char* reason) {
    CivilianDecision out;
    out.state = state;
    out.rule = rule;
    out.reason = reason;
    return out;
}

bool Within(float age, float seconds) { return age >= 0 && age < seconds; }

// Seconds since anything that would upset anyone, or -1 if there never was.
float Quiet(const CivilianInputs& in) {
    float quiet = -1;
    for (const float age : {in.shoutAge, in.policeAge, in.gunmanAge, in.gunfireAge}) {
        if (age >= 0 && (quiet < 0 || age < quiet)) quiet = age;
    }
    return quiet;
}

CivilianDecision Wanted(const CivilianInputs& in, const CivilianDecision& current) {
    const auto& c = GetTuning().civilians;
    if (in.untouchable) return Make(State::Stock, 1, "not theirs to choose");

    // Only a gunman with a gun on them stops one who cannot breathe, or is running from the police.
    const bool atGunpoint = in.gunmanAiming && Within(in.gunmanAge, 1.0f);
    if (in.gassed >= 0 && in.gassed >= in.gasPatience && !atGunpoint) {
        return Make(State::Flee, kOutOfGas, "gas: getting out of it");
    }
    if (in.bolting && !atGunpoint) return Make(State::Flee, 9, "will not give up: running for it");

    const bool shouted = Within(in.shoutAge, c.shoutSeconds);
    const bool covered = in.policeAiming && Within(in.policeAge, 1.0f) && in.policeDistance < c.policeAimCm;
    if (shouted || covered) {
        CivilianDecision out = Make(State::Addressed, 2, shouted ? "shouted at by police" : "police aim at them");
        out.mayRun = in.temperament == Temperament::Runner && !in.policeAiming && in.policeDistance > c.runFromPoliceCm;
        return out;
    }

    if (Within(in.gunmanAge, c.watchSeconds) && (in.gunmanAiming || in.gunmanDistance < c.gunmanCloseCm)) {
        return Make(State::Freeze, 3, in.gunmanAiming ? "a gun on them" : "a gunman within reach");
    }

    const bool shots = Within(in.gunfireAge, c.freshSeconds);
    const bool armed = Within(in.gunmanAge, c.freshSeconds);
    const bool near = (shots && in.gunfireDistance < c.nearCm) || (armed && in.gunmanDistance < c.nearCm);
    if (near && in.stress > c.freezeStress) return Make(State::Freeze, 4, "too frightened to move");

    if (near) {
        switch (in.temperament) {
            case Temperament::Hider: {
                CivilianDecision out = Make(State::Hide, 5, "danger close: somewhere near to hide");
                out.nearRefuge = true;
                return out;
            }
            case Temperament::Runner: return Make(State::Flee, 5, "danger close: running");
            case Temperament::Defiant: return Make(State::Stock, 5, "danger close: defiant");
            default: return Make(State::Cower, 5, "danger close");
        }
    }
    if (shots || armed) {
        switch (in.temperament) {
            case Temperament::Runner: return Make(State::Flee, 6, "danger: leaving");
            case Temperament::Hider: return Make(State::Hide, 6, "danger: hiding");
            case Temperament::Freezer: return Make(State::Alert, 6, "danger: listening");
            case Temperament::Complier: {
                CivilianDecision out = Make(State::Cower, 6, "danger: down behind something");
                out.behind = true;
                return out;
            }
            default: return Make(State::Stock, 6, "danger: defiant");
        }
    }

    if (Within(in.policeAge, c.watchSeconds)) return Make(State::Watch, 7, "police in sight");

    if (current.state == State::Stock) return Make(State::Stock, 0, "calm");
    const float quiet = Quiet(in);
    if (quiet >= 0 && quiet < c.quietSeconds) {
        return current;
    }
    if (quiet >= 0 && quiet < c.quietSeconds + c.shakenSeconds) return Make(State::Shaken, 8, "still shaken");
    return Make(State::Stock, 0, "over it");
}

float Distance(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

// Somewhere between the two of a range.
float Between(const std::array<float, 2>& range, std::uint64_t seed, std::uint64_t stream) {
    return range[0] + (range[1] - range[0]) * detail::Uniform(seed, stream);
}

float ToSegment(const Vec3& point, const Vec3& from, const Vec3& to) {
    const float x = to.x - from.x, y = to.y - from.y, z = to.z - from.z;
    const float squared = x * x + y * y + z * z;
    const float share = squared > 1e-3f ? detail::Clamp01(((point.x - from.x) * x + (point.y - from.y) * y +
                                                           (point.z - from.z) * z) / squared)
                                        : 0.0f;
    return Distance(point, {from.x + x * share, from.y + y * share, from.z + z * share});
}

}  // namespace

const char* TemperamentName(Temperament temperament) {
    static constexpr const char* kNames[] = {"complier", "freezer", "hider", "runner", "defiant"};
    const int index = static_cast<int>(temperament);
    return index >= 0 && index < kTemperaments ? kNames[index] : "?";
}

const char* CivilianStateName(CivilianState state) {
    static constexpr const char* kNames[] = {"stock", "addressed", "freeze", "cower", "hide",
                                             "flee",  "alert",     "watch",  "shaken"};
    const int index = static_cast<int>(state);
    return index >= 0 && index <= static_cast<int>(CivilianState::Shaken) ? kNames[index] : "?";
}

Temperament PickTemperament(bool hostile, std::uint64_t seed) {
    const auto& c = GetTuning().civilians;
    const auto& weights = hostile ? c.hostileWeights : c.commonWeights;
    float total = 0;
    for (const float weight : weights) total += std::max(weight, 0.0f);
    if (!(total > 0)) return Temperament::Freezer;
    float at = detail::Uniform(seed, 21) * total;
    for (int i = 0; i < kTemperaments; ++i) {
        at -= std::max(weights[i], 0.0f);
        if (at < 0) return static_cast<Temperament>(i);
    }
    return Temperament::Defiant;
}

bool BreaksOut(Temperament temperament) {
    return temperament == Temperament::Runner || temperament == Temperament::Defiant;
}

int ChooseExit(const Vec3& from, const Vec3& danger, const std::vector<Vec3>& doors) {
    // Nearer the danger than they stand now by more than this is no way out.
    constexpr float kTowards = 100.0f;
    int best = -1;
    float nearest = 0;
    for (std::size_t i = 0; i < doors.size(); ++i) {
        if (Distance(doors[i], danger) < Distance(from, danger) - kTowards) continue;
        const float walk = Distance(from, doors[i]);
        if (best < 0 || walk < nearest) {
            best = static_cast<int>(i);
            nearest = walk;
        }
    }
    return best;
}

bool WalkOn(int& toldHere, float headway) {
    if (headway > 100.0f) toldHere = 0;
    return toldHere++ < 1;
}

bool GivenUp(bool before, bool surrendered, bool arrested, bool told) {
    return before || surrendered || arrested || told;
}

CivilianDecision DecideCivilian(const CivilianInputs& inputs, const CivilianDecision& current,
                                float secondsInState) {
    const CivilianDecision wanted = Wanted(inputs, current);
    if (current.state != State::Stock && wanted.state != current.state && Rank(wanted) < Rank(current) &&
        secondsInState < GetTuning().civilians.holdSeconds) {
        return current;
    }
    return wanted;
}

bool NewCourse(const CivilianDecision& before, const CivilianDecision& now) {
    return before.state != now.state || (before.rule == kOutOfGas) != (now.rule == kOutOfGas);
}

float GasPatience(std::uint64_t seed) { return Between(GetTuning().civilians.gasSeconds, seed, 33); }

GiveUpPace DrawGiveUpPace(std::uint64_t seed) {
    const auto& g = GetTuning().surrender;
    return {Between(g.toldSeconds, seed, 22), Between(g.gunSeconds, seed, 23)};
}

float DeafSeconds(std::uint64_t seed) { return Between(GetTuning().surrender.againSeconds, seed, 24); }

float TurnSpeed(std::uint64_t seed) { return Between(GetTuning().surrender.turnSpeed, seed, 26); }

Prompt Answers(const Confronted& c) {
    if (c.looking < 0) return Prompt::None;
    if (c.yelled >= 0) return std::min(c.yelled, c.looking) >= c.pace.told ? Prompt::Yell : Prompt::None;
    return !c.thought && c.gun >= 0 && std::min(c.gun, c.looking) >= c.pace.gun ? Prompt::Gun : Prompt::None;
}

float GiveUpChance(const CivilianDraw& draw) {
    const auto& g = GetTuning().surrender;
    const int temper = std::clamp(static_cast<int>(draw.temperament), 0, kTemperaments - 1);
    const float base = std::clamp(g.firstYell[static_cast<std::size_t>(temper)], 0.001f, 0.999f);
    float odds = std::log(base / (1.0f - base));
    odds += g.stress * detail::Clamp01(draw.stress);
    odds += g.injury * (1.0f - detail::Clamp01(draw.health));
    odds += g.lostMorale * (1.0f - detail::Clamp01(draw.morale));
    odds += g.eachOfficer * static_cast<float>(std::clamp(draw.officers - 1, 0, 3));
    odds += g.toldAgain * static_cast<float>(std::clamp(draw.refused, 0, 16));
    if (draw.gunOnThem) odds += g.gun;
    odds += std::max({draw.lessLethal ? g.lessLethal : 0.0f, g.stunned * detail::Clamp01(draw.stunned),
                      g.blast * detail::Clamp01(draw.blast)});
    if (draw.behind) odds += g.behind;
    if (!draw.told) odds -= g.notTold;
    return std::clamp(detail::Logistic(odds), g.leastChance, std::max(g.leastChance, g.mostChance));
}

bool GivesUp(const CivilianDraw& draw, std::uint64_t seed) { return detail::Uniform(seed, 25) < GiveUpChance(draw); }

const char* RefusalName(Refusal refusal) {
    static constexpr const char* kNames[] = {"hesitate", "argue", "back away", "bolt"};
    const int index = static_cast<int>(refusal);
    return index >= 0 && index < kRefusals ? kNames[index] : "?";
}

std::array<float, kRefusals> RefusalShares(const CivilianDraw& draw) {
    const auto& g = GetTuning().surrender;
    const int temper = std::clamp(static_cast<int>(draw.temperament), 0, kTemperaments - 1);
    std::array<float, kRefusals> share = g.refusing[static_cast<std::size_t>(temper)];
    float total = 0;
    for (float& one : share) total += one = std::max(one, 0.0f);
    if (!(total > 0)) return {100, 0, 0, 0};
    for (float& one : share) one *= 100.0f / total;

    // How much of a mind they still have to argue or run.
    float loose = 1;
    if (draw.gunOnThem) loose *= g.holdGun;
    if (draw.lessLethal || draw.stunned > 0 || draw.blast > 0.5f) loose *= g.holdLessLethal;
    if (draw.distance < g.closeCm) loose *= g.holdClose;
    loose *= std::pow(g.holdOfficer, static_cast<float>(std::clamp(draw.officers - 1, 0, 3)));
    loose = std::clamp(loose, detail::Clamp01(g.holdLeast), 1.0f);

    auto& hesitate = share[static_cast<std::size_t>(Refusal::Hesitate)];
    const auto keep = [&](Refusal refusal, float part) {
        float& one = share[static_cast<std::size_t>(refusal)];
        hesitate += one * (1.0f - part);
        one *= part;
    };
    keep(Refusal::Argue, loose);
    keep(Refusal::Bolt, draw.canLeave ? loose : 0.0f);
    if (!draw.canLeave) keep(Refusal::BackAway, 0.0f);
    return share;
}

Refusal Refuse(const CivilianDraw& draw, std::uint64_t seed) {
    const std::array<float, kRefusals> share = RefusalShares(draw);
    float at = detail::Uniform(seed, 27) * 100.0f;
    for (int i = kRefusals - 1; i > 0; --i) {
        at -= share[static_cast<std::size_t>(i)];
        if (at < 0) return static_cast<Refusal>(i);
    }
    return Refusal::Hesitate;
}

float RefusalSeconds(Refusal refusal, std::uint64_t seed) {
    const auto& g = GetTuning().surrender;
    if (refusal == Refusal::Bolt) return Between(g.boltSeconds, seed, 28);
    if (refusal == Refusal::BackAway) return Between(g.backSeconds, seed, 28);
    return DeafSeconds(seed);
}

bool HandsHalfUp(std::uint64_t seed) { return detail::Uniform(seed, 29) < GetTuning().surrender.halfUp; }

RefugeLimits RefugeFor(const CivilianDecision& decision) {
    RefugeLimits limits;
    limits.keepOff = GetTuning().civilians.refugeKeepOffCm;
    if (decision.state == CivilianState::Hide) {
        limits.mustHide = true;
        limits.minWalk = decision.nearRefuge ? 150.0f : 300.0f;
        if (decision.nearRefuge) limits.maxWalk = 600.0f;
    } else if (decision.state == CivilianState::Cower) {
        limits.mustHide = true;
        limits.minWalk = 80.0f;
        limits.maxWalk = 600.0f;
    } else if (decision.rule == kOutOfGas) {
        limits.minWalk = 0;  // a step out of it is out of it
    }
    return limits;
}

const char* RefugeRefusalName(RefugeRefusal refusal) {
    static constexpr const char* kNames[] = {"allowed",   "no way there", "taken",      "in sight",
                                             "too near",  "too far",      "no farther", "past the danger",
                                             "in the gas"};
    const int index = static_cast<int>(refusal);
    return index >= 0 && index < kRefugeRefusals ? kNames[index] : "?";
}

float RefugeScore(const std::vector<Vec3>& path, bool hidden, bool taken, const Vec3& danger,
                  const RefugeLimits& limits, RefugeRefusal* why) {
    RefugeRefusal unused;
    RefugeRefusal& refused = why ? *why : unused;
    const auto refuse = [&refused](RefugeRefusal reason) {
        refused = reason;
        return -1.0f;
    };
    refused = RefugeRefusal::None;
    if (path.size() < 2) return refuse(RefugeRefusal::NoWay);
    if (taken) return refuse(RefugeRefusal::Taken);
    if (limits.mustHide && !hidden) return refuse(RefugeRefusal::InSight);
    float walk = 0;
    for (std::size_t i = 1; i < path.size(); ++i) walk += Distance(path[i - 1], path[i]);
    if (walk < limits.minWalk) return refuse(RefugeRefusal::TooNear);
    if (walk > limits.maxWalk) return refuse(RefugeRefusal::TooFar);

    const float before = Distance(path.front(), danger);
    const float after = Distance(path.back(), danger);
    // Out of sight a step or two away will do; running has to end farther off.
    const float gain = after - before;
    if (gain <= (limits.mustHide ? -50.0f : 0.0f)) return refuse(RefugeRefusal::NoFarther);
    // Never past the danger: the way keeps keep-off from it, or, starting nearer than
    // that, comes no more than 1 m nearer; and in neither case within 3 m.
    float least = std::min(before - 100.0f, limits.keepOff);
    if (before >= 300.0f) least = std::max(least, 300.0f);
    float closest = before;
    for (std::size_t i = 1; i < path.size(); ++i) closest = std::min(closest, ToSegment(danger, path[i - 1], path[i]));
    if (closest < least - 0.5f) return refuse(RefugeRefusal::PastDanger);
    // A way that does not go towards it wins over one that does.
    return std::max(0.0f, 2.0f + std::clamp(gain, -100.0f, 2500.0f) / 1000.0f + (hidden ? 1.5f : 0.0f) -
                              walk / 4000.0f - (before - closest) / 1000.0f);
}

bool InGas(const GasCloud& cloud, const Vec3& at, float margin) {
    return std::any_of(cloud.patches.begin(), cloud.patches.end(), [&](const Vec3& patch) {
        return std::fabs(patch.z - at.z) <= cloud.height &&
               std::hypot(patch.x - at.x, patch.y - at.y) <= cloud.reach + margin;
    });
}

float ThroughGas(const std::vector<Vec3>& path, const GasCloud& cloud) {
    constexpr float kStep = 50.0f;
    float through = 0;
    for (std::size_t i = 1; i < path.size(); ++i) {
        const Vec3 &a = path[i - 1], &b = path[i];
        const float length = Distance(a, b);
        const int steps = std::max(1, static_cast<int>(std::ceil(length / kStep)));
        for (int k = 0; k < steps; ++k) {
            const float share = (static_cast<float>(k) + 0.5f) / static_cast<float>(steps);
            const Vec3 at{a.x + (b.x - a.x) * share, a.y + (b.y - a.y) * share, a.z + (b.z - a.z) * share};
            if (InGas(cloud, at)) through += length / static_cast<float>(steps);
        }
    }
    return through;
}

float WayOutScore(const std::vector<Vec3>& path, bool taken, const GasCloud& cloud, const RefugeLimits& limits,
                  RefugeRefusal* why) {
    // A metre of gas is as bad as this many metres more to walk, on top of its own.
    constexpr float kGasCounts = 3.0f;
    RefugeRefusal unused;
    RefugeRefusal& refused = why ? *why : unused;
    const auto refuse = [&refused](RefugeRefusal reason) {
        refused = reason;
        return -1.0f;
    };
    refused = RefugeRefusal::None;
    if (path.size() < 2) return refuse(RefugeRefusal::NoWay);
    if (taken) return refuse(RefugeRefusal::Taken);
    if (InGas(cloud, path.back(), GetTuning().civilians.gasClearCm)) return refuse(RefugeRefusal::InGas);
    float walk = 0;
    for (std::size_t i = 1; i < path.size(); ++i) walk += Distance(path[i - 1], path[i]);
    if (walk < limits.minWalk) return refuse(RefugeRefusal::TooNear);
    if (walk > limits.maxWalk) return refuse(RefugeRefusal::TooFar);
    return 1000.0f / (1000.0f + walk + kGasCounts * ThroughGas(path, cloud));
}

bool RefugeSearchDone(int tried, int tries, bool found) {
    return tried >= tries * (found ? 1 : 3);
}

}  // namespace neoai
