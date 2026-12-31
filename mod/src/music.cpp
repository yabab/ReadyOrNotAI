#include "music.h"

#include <algorithm>
#include <cstdio>
#include <optional>
#include <vector>

#include <neoai/names.h>
#include <neoai/tuning.h>

#include "config.h"
#include "game.h"
#include "log.h"
#include "perf.h"
#include "rooms.h"

namespace mod::music {
namespace {

using neoai::Vec3;

// The music that drowns other sounds, by the sound itself and not by the level, so that a level
// that plays it again is covered. Neither the name of a sound nor the reach it is given says how
// loud it is: these two are what measuring them all found (docs/stock-ai/music.md). Both have
// lesser speakers about the building, which play the same and stop with it.
struct Tune {
    const char* event;
    const wchar_t* dial;  // the game's sound parameter that turns it down; none: the sound is paused
    const char* what;
};
constexpr Tune kTunes[] = {
    {"Throttle_Hard_Rock", nullptr, "the switch on the stereo"},
    {"Club_Music_Speakers_Big", L"MasterZackVolume", "the DJ's mixer"},
};

constexpr double kLookEvery = 10.0;   // s: part of a level may come in after its characters
constexpr int kLooks = 4;
constexpr double kCheckEvery = 0.25;  // s: whether it is on
constexpr double kStandEvery = 1.0;   // s: how loud it is where each of them stands
constexpr int kPerFrame = 4;          // of them in one frame, a trace each
constexpr float kDialOn = 0.75f;      // half way down it is 40 dB quieter already
constexpr float kSpeaker = 150.0f;    // cm: the box the sound comes from is not in its way
constexpr float kToFloor = 2000.0f;
constexpr float kStanding = 90.0f;    // cm from the floor to the middle of somebody
constexpr float kFloorApart = 200.0f;

struct Source {
    SDK::UFMODAudioComponent* sound = nullptr;
    int index = -1;
    const Tune* tune = nullptr;
    SDK::FName dial;
    Vec3 at;
    float floor = 0;  // height of the floor under it
    std::optional<bool> outside;
    bool on = false;
};

std::vector<Source> g_sources;
int g_looks = 0;
double g_nextLook = 0, g_nextCheck = 0;
bool g_damping = false;
int g_drowned = 0;

bool IsOn(const Source& source) {
    if (!game::IsAlive(source.sound, source.index)) return false;
    if (source.tune->dial) return SDK::UFMODBlueprintStatics::GetGlobalParameterByName(source.dial) > kDialOn;
    return !source.sound->GetPaused();
}

void Add(SDK::UWorld* world, SDK::UFMODAudioComponent* sound, SDK::AActor* owner) {
    if (!game::IsAlive(sound) || !game::IsAlive(sound->Event)) return;
    const std::string event = game::Name(sound->Event);
    const auto tune = std::find_if(std::begin(kTunes), std::end(kTunes),
                                   [&](const Tune& one) { return neoai::names::Is(event, one.event); });
    if (tune == std::end(kTunes)) return;
    if (std::any_of(g_sources.begin(), g_sources.end(), [&](const Source& one) { return one.sound == sound; })) return;

    Source source;
    source.sound = sound;
    source.index = sound->Index;
    source.tune = &*tune;
    if (tune->dial) source.dial = game::MakeName(tune->dial);
    source.at = game::ToCore(sound->K2_GetComponentLocation());
    // Speakers hang high: whoever is on the floor below them, or on a gallery round it, is on
    // their storey.
    Vec3 below = source.at;
    below.z -= kToFloor;
    SDK::FHitResult hit{};
    source.floor = game::LineHit(world, source.at, below, owner, nullptr, hit)
                       ? static_cast<float>(hit.ImpactPoint.Z)
                       : source.at.z - kStanding;
    source.outside = rooms::Outside(world, {source.at.x, source.at.y, source.floor + kStanding});
    source.on = IsOn(source);
    Log("Music: %s at %.0f %.0f %.0f, %.0f cm above the floor, turned off by %s; it is %s", event.c_str(), source.at.x,
        source.at.y, source.at.z, source.at.z - source.floor, tune->what, source.on ? "on" : "off");
    g_sources.push_back(source);
}

void Find(SDK::UWorld* world) {
    SDK::TArray<SDK::AActor*> found;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::AFMODAmbientSound::StaticClass(), &found);
    const int ambient = found.Num();
    for (int i = 0; i < ambient; ++i) {
        if (game::IsAlive(found[i])) {
            Add(world, static_cast<SDK::AFMODAmbientSound*>(found[i])->AudioComponent, found[i]);
        }
    }
    // Things that can be used: a stereo with a switch is one.
    SDK::TArray<SDK::AActor*> things;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::ABaseTriggerable::StaticClass(), &things);
    for (int i = 0; i < things.Num(); ++i) {
        if (!game::IsAlive(things[i])) continue;
        const auto sounds = things[i]->K2_GetComponentsByClass(SDK::UFMODAudioComponent::StaticClass());
        for (int s = 0; s < sounds.Num(); ++s) {
            Add(world, static_cast<SDK::UFMODAudioComponent*>(sounds[s]), things[i]);
        }
    }
    if (g_looks == kLooks && g_sources.empty()) {
        Log("Music: none in this level is loud enough to cover other sounds (looked at %d sounds and %d things to use)",
            ambient, things.Num());
    }
}

// Whether any of them has been turned on or off.
bool Check() {
    bool changed = false;
    for (Source& source : g_sources) {
        const bool on = IsOn(source);
        if (on == source.on) continue;
        source.on = on;
        changed = true;
        Log("Music: %s has been turned %s: %s", source.tune->event, on ? "on" : "off",
            on ? "those near it hear less" : "everybody hears as usual");
    }
    return changed;
}

// What lies between them and the speakers. A trace, unless it is out of reach anyhow.
neoai::SoundPath Way(SDK::UWorld* world, const Agent& agent, const Source& source, int& traces) {
    neoai::SoundPath way;
    way.distance = game::Distance(agent.location, source.at);
    if (neoai::MusicLoudness(way) <= 0 || way.distance <= kSpeaker) return way;
    const Vec3 eyes = game::Eyes(agent.actor);
    const float off = game::Distance(eyes, source.at), part = off > kSpeaker ? (off - kSpeaker) / off : 0.0f;
    const Vec3 end{eyes.x + (source.at.x - eyes.x) * part, eyes.y + (source.at.y - eyes.y) * part,
                   eyes.z + (source.at.z - eyes.z) * part};
    ++traces;
    way.clear = game::ClearLine(world, eyes, end, agent.actor, nullptr);
    if (way.clear) return way;
    way.otherFloor = agent.location.z < source.floor || agent.location.z > source.at.z + kFloorApart;
    const auto outside = rooms::Outside(world, agent.location);
    way.outside = outside && source.outside && *outside != *source.outside;
    return way;
}

}  // namespace

void Quiet(Roster& roster) {
    for (Agent* agent : roster.All()) {
        agent->noise = 1;
        agent->noiseAt = -100;
    }
    g_damping = false;
}

void Frame(SDK::UWorld* world, Roster& roster, double now, bool damp) {
    if (g_looks < kLooks && now >= g_nextLook) {
        ++g_looks;
        g_nextLook = now + kLookEvery;
        Find(world);
    }
    if (g_sources.empty()) return;
    if (now >= g_nextCheck) {
        g_nextCheck = now + kCheckEvery;
        if (Check()) Quiet(roster);  // worked out anew at once, for whatever still plays
    }
    if (!damp || std::none_of(g_sources.begin(), g_sources.end(), [](const Source& one) { return one.on; })) {
        if (g_damping) Quiet(roster);
        return;
    }
    g_damping = true;
    int traces = 0;
    for (Agent* agent : roster.All()) {
        if (!agent->ai || !agent->Active() || now - agent->noiseAt < kStandEvery) continue;
        if (traces >= kPerFrame || !perf::HasTraces(1, Cfg().traceBudget)) break;  // the rest next frame
        agent->noiseAt = now;
        float noise = 1;
        for (const Source& source : g_sources) {
            if (source.on) noise = std::max(noise, neoai::MusicBackground(Way(world, *agent, source, traces)));
        }
        agent->noise = noise;
    }
}

void Drowned(const Agent& self, const Agent& maker, neoai::SoundKind kind, float distance) {
    ++g_drowned;
    if (Cfg().sensesLog) {
        Log("music: %s does not hear %s of %s %.0f cm off for it (x%.1f)", game::Name(self.actor).c_str(),
            neoai::SoundName(kind), game::Name(maker.actor).c_str(), distance, self.noise);
    }
}

std::string Report(const Roster& roster) {
    if (g_sources.empty()) return {};
    int all = 0, less = 0;
    float most = 1;
    for (const Agent* agent : roster.All()) {
        if (!agent->ai || !agent->Active()) continue;
        ++all;
        if (agent->noise > 1) ++less;
        most = std::max(most, agent->noise);
    }
    const bool on = std::any_of(g_sources.begin(), g_sources.end(), [](const Source& one) { return one.on; });
    char text[200];
    snprintf(text, sizeof text,
             "music: %s; %d of %d hear less for it, sounds up to %.1f times as far off; %d shouts and shots lost in it so far",
             on ? "on" : "off", less, all, most, g_drowned);
    return text;
}

void Reset() {
    g_sources.clear();
    g_looks = 0;
    g_nextLook = g_nextCheck = 0;
    g_damping = false;
    g_drowned = 0;
}

}  // namespace mod::music
