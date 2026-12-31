// How well a sound carries to somebody: by how far off it is, what lies between and how much
// other noise there is. Every question about it is answered here: whether they hear it at all,
// how far off it sounds, whether they know who made it, and whether it is worth a bullet. The mod
// measures the way (senses::PathOf). Numbers: Tuning::hearing, under [hearing], and
// Tuning::brace.hearCm for running (docs/design.md, "Hearing").
#pragma once

#include "neoai/core.h"

namespace neoai {

// Steps crouched, walking and running (or landing); a door or its handle moved; shouts and
// screams; shots, blasts and doors broken in.
enum class SoundKind { Creep, Step, Run, Door, Voice, Bang };
const char* SoundName(SoundKind kind);

// What a sound has to come through.
struct SoundPath {
    float distance = 0;       // cm, in a straight line
    bool clear = true;        // nothing solid on that line; the next two matter only without it
    bool otherFloor = false;  // it comes from another storey
    bool outside = false;     // one of the two is indoors and the other is not
    float background = 1;     // noise round the listener: everything sounds this many times as far off
};

enum class Hearing { Nothing, Faint, Plain };

struct Heard {
    Hearing how = Hearing::Nothing;
    float distance = 0;       // cm: how far off it would sound like that in the open, in the quiet
    bool known = false;       // they know somebody is there, and about where
    bool placed = false;      // ...well enough to shoot at: near, and not beyond a floor or an outer wall
};

// How far off it sounds.
float SoundDistance(SoundKind kind, const SoundPath& path);
Heard HowHeard(SoundKind kind, const SoundPath& path);

}  // namespace neoai
