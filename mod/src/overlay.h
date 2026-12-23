// The on-screen readout: a status line, and a label over each nearby AI. Plain UMG text
// blocks, because the game never calls AHUD's draw events. Game thread only.
#pragma once

#include <string>

#include "agents.h"

namespace mod::overlay {

// Refreshes positions every call and text a few times a second.
void Update(SDK::UWorld* world, Roster& roster, double now, const std::string& status);
void Hide();

// The same text as a label, for the log.
std::string Describe(const Agent& agent, double now);

}  // namespace mod::overlay
