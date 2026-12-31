#pragma once

// The officers' rules of engagement: whether an officer may put a round into someone now,
// judged on what the officer can see and knows of them. Nobody is shot for what is over with,
// nor before they have had the chance to give up, unless they leave no time for it.

#include "neoai/core.h"

namespace neoai {

// ---- What a suspect is at ----------------------------------------------------------------

// What the police can see of a suspect at one moment.
struct Glimpse {
    bool inSight = false;     // one of the police has them in view
    bool acted = false;       // has fired or attacked since the last glimpse
    bool aiming = false;      // their gun is on one of the police or a civilian, nothing in between
    bool advancing = false;   // coming at one of the police with a weapon up
    bool reloading = false;
    bool stopped = false;     // stunned, by anything
    bool floored = false;     // playing dead, getting up from it, or found out and not yet asked
    float sinceYell = 1e9f;   // s since one of the police last yelled at them
    float underGun = -1;      // s that one of the police has had a gun on them; negative: nobody has
};

// What it has come to with a suspect. One for all of the police: they tell each other.
struct Conduct {
    bool fighting = false;    // has fired or attacked, and not broken it off since
    bool warned = false;      // has had the chance to give up, and has not
    double foughtAt = -1000;  // the last they did of a fight
    double wildAt = -1000;    // last fired or attacked while stunned
    float calm = 0;           // s in plain view doing nothing of the kind
    double since = -1000;     // nothing from before then counts any more
    double toldAt = -2000;    // the first yell since
    double pressedAt = -1000;  // last yelled at, under a gun or in view
};

enum class Turn { None, Fights, BreaksOff, Stopped, Warned, Over };
const char* TurnName(Turn turn);

// Takes a glimpse in, `seconds` after the last, and says what has changed. A fight is over once they
// are seen to have broken it off, or have not been seen at it for a while; and when they are stopped,
// unless they go on firing all the same. Then it starts afresh, with another chance to give up.
Turn Follow(Conduct& conduct, const Glimpse& glimpse, float seconds, double now);
// Has done something that is a fight whatever else can be seen: killed their hostage.
void Attacked(Conduct& conduct, double now);

// ---- Whether to shoot -----------------------------------------------------------------------

struct Subject {
    bool suspect = false;         // else a civilian
    bool givenUp = false;         // surrendered, or being arrested
    bool down = false;            // dead, unconscious or incapacitated
    bool floored = false;         // playing dead, getting up from it, or found out and not yet asked
    bool stunned = false;         // still in a flashbang, gas, sting or taser
    bool stopped = false;         // ...or in anything else that stuns
    bool fighting = false;        // Conduct's
    bool warned = false;          // Conduct's
    bool armed = false;           // a gun or blade in hand
    bool gunOnSomeone = false;    // their gun is on an officer or a civilian, nothing in between
    bool advancing = false;       // coming at an officer with a gun up, or close by with a blade
    bool reaching = false;        // drawing or picking up a weapon
    bool holdsHostage = false;
    float sinceForce = 1e9f;      // s since their last act of force
    float inView = 0;             // s the officer has had them in view
    bool unjustified = false;     // the mission's score would penalise a lethal round now
};

struct Ruling {
    bool shoot = false;
    const char* why = "";
};

// Whether somebody at `from`, moving at `velocity`, is coming at whoever is at `to`: towards them,
// and at more than a shuffle. On the level: stairs between them do not matter.
bool ComingAt(const Vec3& from, const Vec3& velocity, const Vec3& to);

// Deadly force, never where the score forbids it. At once at a suspect who is fighting, comes at us or
// holds a hostage; at one who aims at somebody or goes for a weapon once they have had their chance. Not
// at one who is stopped, on the floor or getting up.
Ruling LethalForce(const Subject& subject);
// Whether one who was a threat a moment ago still is: a gun swinging past is not a gun put down.
bool StillThreat(const Subject& subject);

// Taser, beanbag, pepperball: at one who is a threat, chance or no chance, at a suspect who has had
// time to comply and has not, or at whom the player ordered, on the floor or not.
Ruling LessLethalForce(const Subject& subject, bool ordered);

}  // namespace neoai
