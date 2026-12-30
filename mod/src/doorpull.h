// The AI pulling a door towards themselves, ajar or open, as the player's hold of the use key does
// (docs/design-doors.md, "AI"). An officer does it when ordered to, a suspect when they choose
// to (tactics.cpp). Those of theirs in the leaf's way step out of it first.
// Game thread only, from inside a guarded handler, but for InstallHooks and Ordered.
#pragma once

#include <cstdint>
#include <string>

namespace SDK {
class ADoor;
class UObject;
class UWorld;
}

namespace mod {
class Roster;
struct Agent;
}

namespace mod::doorpull {

enum class Kind : std::uint8_t { None, Ajar, Open };

void InstallHooks();

// Once a frame: the pulls under way.
void Frame(SDK::UWorld* world, const Roster& roster, double now, bool changing);
void Reset();  // another level

// ---- Orders ---------------------------------------------------------------------------------
// An order to pull is the game's own Open Door with other words: those tell it apart, also when
// it comes off the queue later.

const char* Words(Kind kind);
Kind KindOf(const std::string& words);

// Whether the menu of `door` (what is looked at; may be nothing known) is to offer the pull.
bool Orderable(const SDK::UObject* door);

// While the game carries out an Open Door order: what it is to be. None for a plain one.
class Ordered {
public:
    explicit Ordered(Kind kind);
    ~Ordered();
    Ordered(const Ordered&) = delete;
    Ordered& operator=(const Ordered&) = delete;

private:
    Kind last_;
};

// ---- By their own choice --------------------------------------------------------------------

// Whether `agent`, at a door they mean to look or go through, would pull it.
bool Wanted(const Roster& roster, const Agent& agent, SDK::ADoor* door, bool ajar, double now);
// Whether the door can be pulled open as it stands.
bool Possible(SDK::ADoor* door);
// They pull it. False when it cannot be: it is then to be opened as ever.
bool Begin(const Agent& agent, SDK::ADoor* door, Kind kind);
// Someone is pulling it, or it is still on its way.
bool Busy(const SDK::ADoor* door);

}  // namespace mod::doorpull
