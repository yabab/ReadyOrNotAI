// Suspects who come for a VIP once the police take them along: when they come, how many and of
// which factions, where they enter, how they look for the VIP, and whom they shoot. A VIP is
// whoever the mod says is one: nothing here knows of a level or of a character. What a hunter
// goes by is what they have seen and heard, never where the VIP is (docs/design-vip.md).
// Numbers: neoai::Tuning::hunt, under [hunt].
#pragma once

#include <cstdint>
#include <vector>

#include "neoai/character.h"
#include "neoai/core.h"

namespace neoai::hunt {

// The level at the moment somebody takes a VIP along.
struct Field {
    int tabled = 0;    // suspects its table lists for the difficulty
    int standing = 0;  // of those on it, the ones neither down nor in custody; VIPs left out
};

enum class Answer {
    Nothing,   // too many are still about: nobody comes, and nobody changes what they do
    Fresh,     // order has been brought: only those who come
    Everyone,  // few are left: they go looking too, from where they are
};
const char* AnswerName(Answer answer);

// The share of the tabled number below which they come. Drawn once a mission, so that taking
// the VIP along again and again does not draw another.
float DrawThreshold(std::uint64_t seed);
Answer Decide(const Field& field, float threshold);

// Suspects of one faction.
struct Side {
    Faction faction = Faction::Unlisted;
    int count = 0;
};
// How many come: a share of the tabled number, and at least one for each faction.
int DrawSize(int tabled, int factions, std::uint64_t seed);
// `size` of them in the proportions of `level`, everyone's faction with at least one while
// there are enough to go round. In the order of `level`; factions with nobody are left out.
std::vector<Side> Muster(const std::vector<Side>& level, int size);

// How far out each place lies: 0 the middle of them all, 1 the furthest from it.
std::vector<float> Outskirts(const std::vector<Vec3>& places);

// Somewhere a party could enter.
struct Entry {
    Vec3 at;
    float edge = 0;     // of Outskirts
    float walk = -1;    // cm on foot to the VIP; negative: no way there
    float police = 0;   // cm to the nearest of the police
    float exit = 1e9f;  // cm to the nearest place the VIP is to be taken to
    bool seen = false;  // the police could see somebody appear there
};
// Whether anybody may enter there at all. The rest is preference.
bool MayEnter(const Entry& entry, float share = 1);
// The share of those distances still asked for once a party has waited this long: a small level
// may have nowhere that is far enough. Out of sight they always come in.
float DistanceShare(double waited);
// The place for the next party, away from the ones `taken`; -1 when there is none for now.
int ChooseEntry(const std::vector<Entry>& entries, const std::vector<Vec3>& taken, std::uint64_t seed, float share = 1);

// A place on the level a party can look at, and when one of them last did (negative: never).
struct Stop {
    Vec3 at;
    double lookedAt = -1;
};
// Where a party at `from`, on its way along `heading`, looks next; -1 when there is nowhere.
int NextStop(const std::vector<Stop>& stops, const Vec3& from, const Vec3& heading, double now, std::uint64_t seed);
// How long one of them looks about there, s.
float LookSeconds(std::uint64_t seed);

// What one hunter has before them.
struct View {
    bool vip = false;          // they see the VIP
    bool police = false;       // ...and one of the police
    bool held = false;         // somebody has the VIP by the arm
    float knownPolice = 1e9f;  // cm from the VIP to the nearest of the police they know of
    float alone = 0;           // s they have had the VIP in view with nobody known to be there
};
enum class Prey {
    None,    // no VIP to shoot, or the police come first
    Wait,    // the VIP is not alone, or may not be: they look for whoever is with them
    Vip,
};
Prey Choose(const View& view, float doubt);
// How long this one makes sure nobody is with the VIP, s.
float DrawDoubt(std::uint64_t seed);
// Whether police known of at this distance and this long ago are with the VIP.
bool Attended(float distance, float age);

// Whether the mission has to wait for the player to leave: a VIP lost, and nobody having asked
// to be taken out yet.
bool StaysOpen(int lost, bool leaving);

}  // namespace neoai::hunt
