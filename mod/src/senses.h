// What each character sees and hears, fed into its core Memory. Game thread only.
#pragma once

#include <string>

#include <neoai/core.h>
#include <neoai/hearing.h>

#include "agents.h"
#include "walls.h"

namespace mod::senses {

// `self` has just become aware of `threat`, by eye if `sighted`. `fresh` means it has not been
// watching them; only then is it measured for surprise. Also raises the alarm that the muster
// time runs from (core Memory::Alarm).
void Notice(Agent& self, const Agent& threat, bool fresh, bool sighted, double now);

// `self` has `other` in view just now, `visible` (0..1) of them. Coming into view, how long
// they take to act on it is drawn (core ReactionDelay), afresh each time: Sight::actsAt. To be
// called before the look is remembered (Memory::Observe, Notice), which ends the surprise.
void Sighted(Agent& self, const Agent& other, float visible, double now);
// Whether they have had time to act on seeing them.
bool Reacted(const Agent& self, neoai::ActorId other, double now);

// Whether `self` is looking toward `at`, within sight of it, and not flashed. No trace.
bool Faces(const Agent& self, const neoai::Vec3& at);

// Sight, and the footsteps of anyone moving nearby, for one character.
void Look(SDK::UWorld* world, Roster& roster, Agent& self, double now);

// The friends and civilians `self` can see, kept in Agent::others. A trace each.
void LookAround(SDK::UWorld* world, Roster& roster, Agent& self, double now);

// Whether `self` has not seen `other` in the last few seconds, or not since being flashed.
// Hearing them coming does not count: that is what the muster time is for.
bool IsFresh(const Agent& self, const Agent& other, double now);

// What a sound made at `at` has to come through to `self`: the one place where that is worked
// out, for the core to judge (neoai::HowHeard). OpenPath goes by the distance and the loud music
// round them (music.h; the player hears that for themselves). PathOf also counts the walls and
// floors in between (walls.h), until there are so many that `lost` says it makes no difference.
neoai::SoundPath OpenPath(const Agent& self, const neoai::Vec3& at);
neoai::SoundPath PathOf(SDK::UWorld* world, const Agent& self, const walls::Line& line,
                        const std::function<bool(const neoai::SoundPath&)>& lost);
// ...and how it is heard. No trace when it would not be heard in the open either.
neoai::Heard Hears(SDK::UWorld* world, const Agent& self, neoai::SoundKind kind, const walls::Line& line);
// The same for a noise somebody makes: `from` is where on `maker` it comes from.
neoai::Heard Hears(SDK::UWorld* world, const Agent& self, neoai::SoundKind kind, const neoai::Vec3& at,
                   const neoai::Vec3& from, SDK::AActor* maker);
// A door kicked, rammed or blown in at `at`: that door is not in its own way.
walls::Line DoorLine(SDK::UWorld* world, const neoai::Vec3& at, SDK::AActor* maker);

// What `walker`'s steps sound like, by how they go: walking or jogging, crouched, at low ready.
neoai::SoundKind StepOf(const Agent& walker);

// Where `self` places `source` from a noise made at `at` that sounds `distance` cm off.
neoai::Vec3 Placed(const Agent& self, const Agent& source, neoai::Noise noise, const neoai::Vec3& at, float distance,
                   double now);

// `self` hears `source` make a noise at `at`, as `heard` says. One that does not tell them who
// is there (Heard::known) is not remembered. With Senses on it is placed somewhere within what
// that noise can tell (core HeardLocation), the same place for the noises of the next few
// seconds, so that a burst or a walk is one impression.
void Hear(Agent& self, const Agent& source, neoai::Noise noise, const neoai::Vec3& at, const neoai::Heard& heard,
          double now, bool hostile = false);

// For the log: a noise the stock AI was about to act on, and whether it was handed on.
void Note(const Agent& self, const Agent* source, neoai::SoundKind kind, float distance, const neoai::Heard& heard,
          double now);
std::string Report();  // "" when nothing was heard
void Reset();

}  // namespace mod::senses
