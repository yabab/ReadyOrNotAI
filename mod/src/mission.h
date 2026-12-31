// What NeoAI adds to a mission's objectives, and when the game may end it by itself. For now:
// with a VIP lost the mission waits for the player to leave, and an objective says so.
// docs/design-vip.md. Game thread only.
#pragma once

#include <string>

#include "sdk.h"

namespace mod::mission {

// Puts `text` up on the player's screen, as the game does for an objective.
void Tell(SDK::UWorld* world, const std::wstring& text);
// Adds an objective of our own to the list. Null when the game would not have it.
SDK::AObjective* AddObjective(SDK::UWorld* world, const std::wstring& name, const std::wstring& description);

// "BP_Objective_X_C:0 ...", each objective and how it stands (0 in progress, 1 done, 2 failed),
// for the test stage.
std::string Status(SDK::UWorld* world);

void InstallHooks();
// Once a frame.
void Frame(SDK::UWorld* world, bool change);
void Reset();  // a new level

}  // namespace mod::mission
