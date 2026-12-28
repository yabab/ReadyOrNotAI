// Test staging ([Debug] Stage=1, off by default, never for play). scripts/tests writes
// commands to stage.cmd beside the ini; this carries them out and answers in the log with
// "stage <seq> ok|fail|item ...". Verbs: open, world, status, list, navsample, park, place,
// scan, motion, hold, set, arm, refill, god, release; for the senses: beliefs, react,
// hide, face, teleport, noise, voice, doors, door, surrender, order, state, config, quarry,
// senses; for melee: mark, master, arena, swing, probe, holster, disarm; and for behaviour:
// mind, aim, stun, bang, walk; and for the suspect tactics: squads, rooms, cover, give,
// doing, throwat, firethrough, activity, exitpath; and for
// movement and civilians: pace, civ, refuge, yell (walk takes to=, set takes crouch= and aim=,
// motion takes mode=walk; order also gives the player's own to one AI); for wounds: bodyparts,
// aimat, ammo, gun, sheet, cuff, restrain, zipcuffs, use, totals (set takes max=); and for the door pull:
// doorinfo, lookat, path, promptsin, usekey (door takes action=oneway, lock and unlock).
// See scripts/tests/lib/GameTest.psm1. Game thread only.
#pragma once

#include "agents.h"

namespace mod::stage {

// Once a frame in any world, the menu included. `roster` is null outside a live game.
void Frame(SDK::UWorld* world, Roster* roster, double now);
// Once a game frame: the movement and holds in force.
void Tick(SDK::UWorld* world, Roster& roster, double now);
void Reset();  // a new level

}  // namespace mod::stage
