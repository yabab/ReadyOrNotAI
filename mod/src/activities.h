// The game's own activities, made and handed to an AI as its own logic does it, and watched
// so that NeoAI only ever touches one that is still the one it gave. Game thread only.
#pragma once

#include <neoai/core.h>

#include "sdk.h"

namespace mod {
struct Agent;
}

namespace mod::activities {

struct Given {
    const SDK::UObject* activity = nullptr;
    int index = -1;
    bool Any() const { return activity != nullptr; }
};

// The game crashes when it takes up a squad "regroup" job that has nobody left to regroup
// on (seen after another suspect was removed), and anything done to an agent's jobs can make
// it take the next one up. Such a job is pointed back at its owner, which completes it.
void Mend(const Agent& agent);

// Each returns nothing when the game would not make or take it. The squad list shows an
// officer's job by its name, so that says what they are doing (`doing`, a literal).
Given MoveTo(SDK::UWorld* world, const Agent& agent, const neoai::Vec3& point, const wchar_t* doing = L"Moving");
Given Kick(SDK::UWorld* world, const Agent& agent, SDK::ADoor* door, const neoai::Vec3& from);
// The kick a protester has: the game's own, and empty-handed. For whom its kick activity plays
// nothing (civilians) or would take the place of what they are doing. May be null.
SDK::UAnimMontage* KickMontage();
Given ThrowThrough(SDK::UWorld* world, const Agent& agent, SDK::ADoor* door, const neoai::Vec3& from,
                   SDK::UClass* itemClass);
// Another of the game's ways through a door (`type`: shotgun, charge), with what it takes.
Given Breach(SDK::UWorld* world, const Agent& agent, SDK::UClass* type, SDK::ADoor* door, const neoai::Vec3& from,
             SDK::ABaseItem* item);

// Into one of the game's hiding spots, and out again: it stays with it until they are out.
Given Hide(SDK::UWorld* world, const Agent& agent, SDK::ACoverLandmark* spot);

// Goes for this civilian and holds them hostage, the game's own scene from the walk to them on:
// for `seconds` at most before they let go. A pistol or a blade has to be theirs to hold to them.
Given TakeHostage(SDK::UWorld* world, const Agent& agent, const Agent& civilian, float seconds);
// At that, by whoever's doing. The game itself says so only once they have hold of somebody; on
// the way there anything that walks them elsewhere would end it.
bool TakingHostage(const Agent& agent);
// Still on the way: calls it off.
void DropHostage(const Agent& agent);

// The game's hands-half-up hesitation, if it has hold of them, is told to let go. For as long as
// it lasts it keeps their speed at nothing (or a walk), whatever else they are told to do.
bool EndHesitation(const Agent& agent);

// Still the agent's current activity or waiting in its queue.
bool Ours(const Agent& agent, const Given& given);
// Gone, or finished.
bool Done(const Given& given);
// Ends it if it is still ours.
void Finish(const Agent& agent, Given& given);

}  // namespace mod::activities
