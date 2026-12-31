// Shots at something out of view: what may set one off, and one line in the log for each that
// says why. NeoAI's own are the strings of tactics.cpp and ambush.cpp (fire::StartBlind); the game's
// are the scripted fire of its actions (docs/stock-ai/tactics.md, 5). Game thread only.
#pragma once

#include <string>

#include <neoai/hearing.h>

#include "agents.h"

namespace mod::unseen {

// A door kicked, as `self` has just heard it: the one the game now has as LastHeardDoorKick.
void HeardKick(Agent& self, SDK::AActor* door, const neoai::Heard& heard, double now);

// Whether `action` is one of the two that Allows judges. Cheap: asked of everything the game weighs.
bool AtPlace(const SDK::FAIActionData& action);
// The game is weighing an action for `self` that fires at a place: false when it is not to. At a
// kicked door only one just kicked that they could tell the place of (neoai::MayFireAtDoor); at
// where an enemy was last in the open only while that place is in view. Any other action: true.
bool Allows(SDK::UWorld* world, Agent& self, SDK::ACyberneticController* brain, const SDK::FAIActionData& action,
            double now);

// "saw them 1.2 s ago" or "heard running 0.8 s ago, 340 cm off, 1 wall": what a string of
// NeoAI's at `contact` goes by, for BlindString::about.
std::string Cause(const Agent& self, const neoai::Contact& contact, bool bySound, double now);

// A round of `shooter`'s has left the gun along `out` (length 1): a line for the log when it is not
// at somebody in view, one for each string.
void Fired(SDK::UWorld* world, Roster& roster, Agent& shooter, const neoai::Vec3& out, double now);

}  // namespace mod::unseen
