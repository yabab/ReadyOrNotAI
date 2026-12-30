// The SWAT order menus and the keys that open them (docs/design.md, "SWAT orders"). The
// menus are the game's own (USwatCommandWidget): NeoAI changes the page it is about to
// show and what a command reaches, and nothing while the master switch is off.
// Game thread only.
#pragma once

#include <string>
#include <vector>

namespace SDK {
class ASWATCharacter;
class UObject;
class USWATManager;
class UWorld;
}

namespace mod::orders {

// Once, after MinHook is initialised.
void InstallHooks();
// False when the game's menu functions were not all found: its menus are then untouched.
bool Hooked();
// True once a fault in the menu code has left the game its own menus. The rest of NeoAI
// runs on.
bool Failed();
// Runs `body` with only `officer` on the squad list, as for an order that reaches them alone.
void AsOne(SDK::USWATManager* manager, SDK::ASWATCharacter* officer, void (*body)(void*), void* context);
// Runs `body`, an order of the game's own that follows from one of `owner`'s. `told`, the
// `count` of them it goes to, or null when the game picks: it works from the owner's data, and
// what it writes is theirs who are told. The squad list must be whole on entry.
void FollowUp(SDK::USWATManager* manager, SDK::ASWATCharacter* owner, SDK::ASWATCharacter* const* told, int count,
              void (*body)(void*), void* context);
// Once a frame. `live`: in a level NeoAI may change.
void Frame(SDK::UWorld* world, bool live);
// The game is about to build its controls screen (W_Options_Controls_UE5): the four member
// keys go on it.
void BeforeControlsScreen(SDK::UObject* screen);

// Whether a line `character` is about to say is to go unsaid: a team's name, while the
// player is addressing one officer.
bool Swallows(const SDK::UObject* character, const std::string& line);

// For the test stage (scripts/tests/orders.ps1). The presses go through the game's own
// handlers, as the keys do; false when they could not be made.
std::vector<std::string> Squad(SDK::UWorld* world);
std::vector<std::string> Menu(SDK::UWorld* world);
// The colours of the flash of the last order given, and what the menu says about its team.
std::vector<std::string> Flash(SDK::UWorld* world);
bool PressMember(SDK::UWorld* world, int position);  // 0..3
bool PressTeam(SDK::UWorld* world, int team);        // 1 red, 2 blue, 5 gold
bool PressBack(SDK::UWorld* world);
bool PressLine(SDK::UWorld* world, int line, bool queue = false);  // 1..9 of the page shown; with the queue key held
bool CloseMenu(SDK::UWorld* world);
// The OpenSwatCommand button: the game's own way in, also while the menus are not ours, so a
// test can ask the same of the game's menu.
bool PressOpen(SDK::UWorld* world);
// The settings screen and the squad list. `act`: "keys" (what each member's menu is bound
// to), "controls" (open the game's controls screen and list its rows), "bind" (give
// `member`'s first row the key named `key`), "shut" (close it and save the bindings),
// "hud" (the names in the squad list), "said" (every text on screen that holds `key`, such
// as a subtitle).
std::vector<std::string> Screens(SDK::UWorld* world, const std::string& act, int member, const std::string& key);
// The next member page faults half-way, to check what that leaves behind.
void FaultNext();

}  // namespace mod::orders
