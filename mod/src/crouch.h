// A suspect's crouch, in the game's own animations. Suspects, civilians and officers share one
// skeleton, and the game ships a crouched move style for the suspects' blueprint that its own AI
// never picks ("rifle_crouch_strafe" of male01_mlo: a kneel, and a crouched walk in eight
// directions). It is put on as a move style override, with three things changed on the copy the
// character wears, the game's table left alone:
//   - its turns on the spot, which stand up, are the officers' crouched ones;
//   - with a pistol the officers' crouched pistol pose is held, over the same legs;
//   - the aim offset with a pistol stays the one they had.
// Without it (no gun in hand, or the style is not there) the body is bent instead (lean.h).
#pragma once

#include "sdk.h"

namespace mod {
struct Agent;
}

namespace mod::crouch {

enum class Hold { None, Long, Pistol };

// Puts it on, or keeps it on; what is in their hands may have changed. False when it cannot be.
bool On(Agent& agent);
// Theirs again, if it is ours that is on.
void Off(Agent& agent);
// The game has them in a style of its own that is not to be broken: holding a hostage, say.
bool Taken(const Agent& agent);
// What the pose they are in was made for: with a pistol the torso needs turning (lean.cpp).
Hold Holding(const Agent& agent);

// The game is about to put an override of its own on this component: ours comes off first.
void StepAside(SDK::UObject* style);
void Reset();  // a new level

}  // namespace mod::crouch
