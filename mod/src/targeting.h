// What the stock AI is allowed to know of the other side, from what NeoAI's senses and
// Memory say (docs/stock-ai/targeting.md). Nothing is ever added to the game's data and no
// target is made up: someone the stock AI has down as in view, and NeoAI has not seen, has
// that entry hidden (its value less 1000, so the game's own timer keeps running), and
// positions it takes from the truth are replaced by the believed ones. Which of several in
// view an AI takes on is chosen the same way: the nearer ones passed over are hidden, and the
// game's nearest-first rule then lands on the chosen one. Game thread only.
#pragma once

#include <string>

#include "agents.h"
#include "sdk.h"

namespace mod::targeting {

// Round the stock targeting component's own tick. Before hides what NeoAI has not seen and
// an investigator's quarry; After puts believed positions where the game keeps true ones.
// `act` false is shadow mode: nothing is written, only counted.
void Before(Roster& roster, Agent& self, SDK::ACyberneticController* brain, SDK::UTargetingComponent* targeting,
            double now, bool act);
void After(Roster& roster, Agent& self, SDK::ACyberneticController* brain, SDK::UTargetingComponent* targeting,
           double now, bool act);
// The stock AI asks where `other` is: moved to the believed position when `self` has not
// seen them.
void Position(Agent& self, const Agent& other, const SDK::ACyberneticController* brain, SDK::FVector& where,
              double now);
// After the stock hearing handler has run for a noise `other` made at `made`: a suspect's
// keeps where they are by then as the target's last known position.
void AfterHearing(const Agent& self, const Agent& other, SDK::ACyberneticController* brain, const SDK::FVector& made,
                  double now);
// Whether head tracking may settle on `other`.
bool MayLookAt(const Agent& self, const Agent& other, const SDK::ACyberneticController* brain, double now);
// Whether a search that reads where `other` really is may run with them as its target.
bool MayReadTarget(const Agent& self, const Agent& other, const SDK::ACyberneticController* brain, double now);
// Whether `self` has had `other` in view lately (their own eyes, or being hurt by them).
bool Sees(const Agent& self, const Agent& other, const SDK::ACyberneticController* brain, double now);
// Gives back everything hidden: Senses switched off, or the master switch.
void Restore(Roster& roster);

// What has been done since the last call; empty if nothing was looked at.
std::string Report();
void Reset();  // a new level

}  // namespace mod::targeting
