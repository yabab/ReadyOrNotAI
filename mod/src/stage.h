// Test staging ([Debug] Stage=1, off by default, never for play). scripts/tests writes
// commands to stage.cmd beside the ini; this carries them out and answers in the log with
// "stage <seq> ok|fail|item ...". Verbs: open, world, status, list, navsample, park, place,
// scan, motion, hold, set, arm, refill, god, release. See scripts/tests/lib/GameTest.psm1. Game thread only.
#pragma once

#include "agents.h"

namespace mod::stage {

// Once a frame in any world, the menu included. `roster` is null outside a live game.
void Frame(SDK::UWorld* world, Roster* roster, double now);
// Once a game frame: the movement and holds in force.
void Tick(SDK::UWorld* world, Roster& roster, double now);
void Reset();  // a new level

}  // namespace mod::stage
