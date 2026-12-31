// Who each character is in the terms of the core (neoai/character.h): a suspect's faction from
// the roster entry they were spawned from, an officer's skill level from their mood in Commander
// Mode, and what is drawn once for each. docs/design-factions.md. Game thread only.
#pragma once

#include <string>

#include <neoai/character.h>

#include "sdk.h"

namespace mod {
struct Agent;
}

namespace mod::identity {

struct State {
    double since = -1;           // when they were first looked at
    bool settled = false;        // the entry they came from has been read, or never will be
    std::string table, row;      // that entry
    neoai::Faction faction = neoai::Faction::Unlisted;
    bool commander = false;      // an officer in Commander Mode...
    float mood = -1;             // ...and the stress the roster has them at, -1: not known
    int reads = -1;              // of the settings, when they were last worked out
    bool said = false;
    bool staged = false;         // made somebody else by a test: left alone
};

// The roster entry a character was spawned from; null when it cannot be read.
const SDK::FDataTableRowHandle* Origin(const Agent& agent);
// Every refresh: works out what is not yet known, and the rest again when the settings change.
void Update(SDK::UWorld* world, Agent& agent, double now);
// For the test stage: makes them one of this faction and level, whatever they came as.
void Stage(Agent& agent, neoai::Faction faction, neoai::Skill skill);
// "meth addicts, drugged, will low"; for an officer their mood, if any.
std::string Describe(const Agent& agent);

}  // namespace mod::identity
