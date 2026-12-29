// Suspects who hear a fight break out elsewhere and set up for it: somewhere with cover,
// sights on the door or passageway whoever is coming has to get through. Everything here
// goes by what was heard. The mod finds the doorways and the places to stand
// (docs/design-tactics.md, "Ambushes"). Numbers: neoai::Tuning::ambush, under [ambush].
#pragma once

#include <cstdint>
#include <vector>

#include "neoai/core.h"
#include "neoai/resolve.h"

namespace neoai {

// The noises of a fight.
enum class Commotion { Gunshot, Suppressed, Explosion, Breach, Shout, Scream };
constexpr int kCommotions = 6;
const char* CommotionName(Commotion what);

// How far it carries, cm, with nothing in between...
float CommotionRange(Commotion what);
// ...and whether someone `distance` off hears it. With a wall between it carries less far.
bool HearsCommotion(Commotion what, float distance, bool clear);

// What one suspect has heard of the trouble. A commotion after a long quiet starts a new
// episode, and each suspect makes up their mind once an episode.
struct Trouble {
    double since = -1000;  // the first noise of this episode
    double last = -1000;   // and the latest
    Vec3 where;            // where the latest sounded to be
    int episode = 0;       // 0: nothing heard yet
};
// Takes note of a noise. True when it starts an episode: the first after `quietSeconds` of
// nothing (without it, the ambush's own quiet_seconds).
bool NoteTrouble(Trouble& trouble, const Vec3& where, double now);
bool NoteTrouble(Trouble& trouble, const Vec3& where, double now, float quietSeconds);

struct AmbushInput {
    Skill skill = Skill::Amateur;
    std::uint64_t seed = 0;       // theirs
    int episode = 1;
    float distance = 0;           // to where the trouble sounds to be
    bool sameRoom = false;        // ...which is the room they are in
    bool armed = true;            // with a gun
    bool fighting = false;        // they have seen an enemy, or been shot at, lately
};
struct AmbushPlan {
    bool join = false;
    float delay = 0;              // s before they move off
    const char* why = "";
};
// Whether this suspect goes to set up, this episode, and how soon.
AmbushPlan DecideAmbush(const AmbushInput& input);

// A doorway or passageway that might be watched.
struct Choke {
    float walk = 0;               // cm on foot from them to it
    float fromTrouble = 0;        // cm from where the noise is
    bool onWay = false;           // whoever comes from the noise has to get through it
    int claimed = 0;              // others already watching it
};
// The one to watch: on the way in, near to hand and not yet taken, with some chance mixed
// in so that it is not always the same one. -1: none worth it.
int ChooseChoke(const std::vector<Choke>& chokes, std::uint64_t seed);

// A place to watch it from.
struct AmbushSpot {
    float distance = 0;           // cm to the opening
    float offAxis = 0;            // degrees from straight out of it: 0 faces it squarely
    float shown = 1;              // share of the body seen by someone stepping into it
    float walk = 0;               // cm on foot from where they are
    bool sees = false;            // the sights can be trained on the opening from there
    bool inDoorway = false;
    bool taken = false;           // someone else is at, or going to, that place
    bool cramped = false;         // a wall right before the gun: it would be lowered or turned
};
// The higher the better; negative: will not do.
float AmbushSpotScore(const AmbushSpot& spot);

// How long, s, someone who was waiting for this may dither once the enemy is in view before
// they are made to act. Negative: as long as the game lets them (CASUAL).

// s from seeing an enemy to opening on them, lying in wait or not: the game's own spread
// ([trigger]) cut short at the difficulty's longest. The same for one suspect and occasion.
float OpeningDelay(Difficulty difficulty, std::uint64_t seed, int sighting);

// Whether someone who hears running close by stops and braces for whoever it is, this
// episode. Numbers: Tuning::brace, under [brace].
bool BracesForRunner(Difficulty difficulty, std::uint64_t seed, int episode);

// Whether they stop waiting: nothing has been heard for long enough.
bool AmbushStale(const Trouble& trouble, double heldSince, double now);

}  // namespace neoai
