#pragma once

// The officers' rules of engagement: whether an officer may put a round into someone now,
// judged on what the officer can see and knows of them.

#include "neoai/core.h"

namespace neoai {

struct Subject {
    bool suspect = false;         // else a civilian
    bool givenUp = false;         // surrendered, or being arrested
    bool down = false;            // dead, unconscious or incapacitated
    bool floored = false;         // playing dead, getting up from it, or found out and not yet asked
    bool stunned = false;         // still in a flashbang, gas, sting or taser
    bool armed = false;           // a gun or blade in hand
    bool gunOnSomeone = false;    // their gun is trained on an officer or a civilian
    bool advancing = false;       // coming at an officer with their gun up
    bool reaching = false;        // drawing or picking up a weapon
    bool hasFired = false;        // at anyone, at any time
    bool hurtUs = false;          // has wounded an officer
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

// For one who got up from playing dead `sinceUp` s ago and last fired `sinceShot` s ago: what they did
// before is over with. It takes something new, or they would be shot for standing up.
void StartAfresh(Subject& subject, float sinceUp, float sinceShot);

// Deadly force: at a suspect who is a threat now, and never where the score forbids it, nor at one on the
// floor or getting up, who has not had the chance to give up.
Ruling LethalForce(const Subject& subject);

// Taser, beanbag, pepperball: at one who is a threat, at a suspect who has had time to comply
// and has not, or at whom the player ordered, on the floor or not.
Ruling LessLethalForce(const Subject& subject, bool ordered);

}  // namespace neoai
