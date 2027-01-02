// How well a sound carries to somebody: by how far off it is, how many walls and floors it has to
// come through and how much other noise there is. Every question about it is answered here:
// whether they hear it at all, how far off it sounds, whether they know who made it, and whether
// it is worth a bullet. The mod measures the way (senses::PathOf, counting with walls.h) and finds
// the music (music.h). Numbers: Tuning::hearing, under [hearing] (docs/design.md, "Hearing").
#pragma once

#include <optional>

#include "neoai/core.h"

namespace neoai {

// Steps by how somebody goes, the slowest first: each is heard from further off than the one before.
// A walk is the game's slow one, a jog how you go without it; "Low" has the gun at low ready (up or
// down), which is faster. Then somebody landing from a fall; a door or its handle moved; shouts and
// screams; doors kicked or rammed in; shots and blasts.
enum class SoundKind {
    CrouchWalk, CrouchWalkLow, StandWalk, StandWalkLow, CrouchJog, CrouchJogLow, StandJog, StandJogLow,
    Landing, Door, Voice, Break, Bang
};
const char* SoundName(SoundKind kind);
// Steps of a walk, which no wall, floor or shut door lets through.
bool IsWalk(SoundKind kind);

// What the steps are of somebody going at `speed`, cm/s. `walking`: whether they hold themselves to a
// walk, where that is known (a player's key); of the AI the speed tells. Faster than a jog with the
// gun on aim can be is as good as at low ready.
SoundKind StepKind(bool crouched, bool lowReady, float speed, std::optional<bool> walking = std::nullopt);

// What a sound has to come through.
struct SoundPath {
    float distance = 0;       // cm, in a straight line
    bool clear = true;        // nothing at all on that line; the rest, but for the last, matters only without it
    // What is on it (neoai::WallCount). None of any: only furniture, glass or people.
    int walls = 0;
    int doors = 0;            // shut ones
    int floors = 0;           // slabs between two storeys
    bool guessed = false;     // there was no time to count: an estimate
    bool more = false;        // counting stopped there: there may be more, and it was lost already
    bool otherFloor = false;  // it comes from another storey
    bool outside = false;     // one of the two is indoors and the other is not
    float background = 1;     // noise round the listener: everything sounds this many times as far off
};

// All that is in between, in walls: a shut door may count for less than one, a floor counts as one.
float WallsBetween(const SoundPath& path);

enum class Hearing { Nothing, Faint, Plain };

struct Heard {
    SoundKind kind = SoundKind::StandJog;
    Hearing how = Hearing::Nothing;
    float distance = 0;       // cm: how far off it would sound like that in the open, in the quiet
    bool known = false;       // they know somebody is there, and about where
    // ...well enough to shoot at: near, with no more than one wall or shut door in between, and
    // no floor and no outer wall. Shots, blasts and doors broken in carry through walls from too
    // far off for that: only with none in between (a door makes no wall of itself).
    bool placed = false;
    SoundPath path;           // what it came through
};

// How far off it sounds: with every wall, floor and ceiling in between further than with the one
// before. Of background noise what is loud, and a voice with no wall in the way, only suffer
// beyond Tuning::hearing.overMusicCm: nearer they are louder than any music.
float SoundDistance(SoundKind kind, const SoundPath& path);
Heard HowHeard(SoundKind kind, const SoundPath& path);

// How far off a sound of that kind is heard, cm, coming through what is on `path`: plainly, and at
// all. 0: through that much it is not heard however near. (In the open, in the quiet, a shot and a
// door broken in are heard at any distance.)
struct SoundReach {
    float plain = 0, faint = 0;
};
SoundReach ReachThrough(SoundKind kind, const SoundPath& path);

// How far off a shout or a scream counts as for how much it frightens, cm: what it sounds like, and as
// behind a wall with anything at all in between. That is how yells were tuned in play. It is not
// how well they are heard, to which furniture makes no difference.
float ScareDistance(const Heard& heard);

// What is left of a blast, as for how far off it is felt: anything in the way counts double, and so
// does every wall beyond the first.
float BlastDistance(const SoundPath& path);

// A shot further off than this is no matter to anyone, cm. Through walls or over background noise
// it is not heard either once it sounds this far off.
constexpr float kShotCarriesCm = 6000.0f;
// What walls leave so little of that it would carry less than this is not heard at all, cm.
constexpr float kLeastReachCm = 200.0f;

// Loud music as it is where somebody stands, `way` being what it comes through to them: 1 near
// the speakers, 0 out of its reach.
float MusicLoudness(const SoundPath& way);
// ...and what it makes of every other sound there: SoundPath::background.
float MusicBackground(const SoundPath& way);

}  // namespace neoai
