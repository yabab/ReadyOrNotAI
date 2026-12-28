// The SWAT order menus and NeoAI's key names: the parts that need no engine
// (docs/design.md, "SWAT orders").
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace neoai::orders {

// --- Keys -----------------------------------------------------------------------------
// The key names NeoAI.ini takes: F1..F24, Insert, Delete, Home, End, PageUp, PageDown,
// Pause, ScrollLock, NumPad0..NumPad9 (any case), or a Windows virtual-key code as a
// number. Returns 0 for anything else.
int KeyCode(const std::string& name);
// The name of a key code; "key N" when it has none here.
std::string KeyName(int code);
// The same for the game's names of keys (FKey: "F8", "One", "A", "ThumbMouseButton"...), as
// its controls screen saves them. 0, or "", for one the mod cannot watch: a gamepad button,
// the mouse wheel, "None".
int GameKeyCode(const std::string& name);
std::string GameKeyName(int code);

// --- Team members ---------------------------------------------------------------------
// Codenames go by team: red is Alpha and Bravo, blue Charlie and Delta, the first of each
// team before the second. `squadPosition` is the game's ESquadPosition (0..3), whose own
// names put blue first and so are not the codenames. The codename's number, 0..3, or -1.
int CodenameIndex(int squadPosition, bool red);
// "Alpha" to "Delta" for 0..3, or nullptr.
const char* MemberName(int member);
// Who goes by which codename. The game drops the fallen from the squad and numbers the rest
// from the head of the line again, so a codename worked out from the place each time would
// pass to another officer: each keeps the one they had while the squad was whole.
class Codenames {
public:
    struct Living {
        const void* officer;
        int position;  // ESquadPosition as the game has it now
        bool red;
    };
    void Look(const std::vector<Living>& squad);  // everyone in the squad now
    int Of(const void* officer) const;            // 0..3, or -1 for one never seen
    void Forget(const void* officer);             // gone with its level

private:
    std::vector<std::pair<const void*, int>> known_;
};
// `text` with the codename of member `member` before it, as the squad list shows a name and
// the menus head one: "ALPHA: Djz", in capitals as the list has it. A codename already there is replaced; -1 only takes it
// off. No name, no codename.
std::string WithCodename(const std::string& text, int member);

// The commands whose text names a place in a queue.
struct Place {
    int position = 0;       // 0..3: the place in line
    bool mirrored = false;  // on the other side of the door from the officer told to go
};
// False when `type` (an ESwatCommand) is not one of them.
bool PlaceOfCommand(int type, Place& place);
// The game writes "Alpha" for whoever is first in line, "Bravo" for the second, and so
// on; in places as "1. (Alpha)", and "2. (Open)" for a place it finds nobody in. That part
// of `text` becomes "N. Codename" of `occupant` (a codename's number), or "N. Open" when
// nobody holds the place (occupant -1): no parentheses.
std::string NameThePlace(const std::string& text, int position, int occupant);
// The heading over a menu about one officer: "Alpha: Tan".
std::string MemberTitle(int member, const std::string& name);
// A colour as NeoAI.ini writes it, "FFF455" or "#FFF455" (as a colour picker shows it), as
// the linear red, green and blue the game's widgets take. False for anything else.
bool ParseColour(const std::string& hex, std::array<float, 3>& linear);

// --- The codenames out loud -----------------------------------------------------------
// The player has no line that is only a codename: each is the last word of the "Swap with
// Alpha" recordings (VO_PC/SWATJudge).
// The key of those lines, "[CALL]SwapPositionAlpha"; empty when there is no such member.
std::string CodenameLine(int member);
// A line that names a team instead ("[CALL]PrefixRedTeam" and the like).
bool NamesTeam(const std::string& key);
// Where the codename starts, in ms, in the recording at `path`; -1 when `path` is not one
// of member's.
int CodenameStart(const std::string& path, int member);
// 16 bit PCM from `startMs` on as a WAV file, faded in over `fadeMs`. Empty when there is
// nothing left, or the format makes no sense.
std::vector<std::uint8_t> WavFrom(const std::uint8_t* pcm, std::size_t size, int rate, int channels, int startMs,
                                  int fadeMs);

// --- A member's menu ------------------------------------------------------------------
// The ESwatCommand values the merge looks at.
namespace command {
constexpr int kNone = 0;
constexpr int kMoveTo = 1;
constexpr int kSearchAndSecure = 0x22;
constexpr int kSearchRoom = 0x23;
constexpr int kSearchIndividual = 0x24;
constexpr int kMoveHereIndividual = 0x5B;
}  // namespace command

constexpr int kPageSize = 9;  // the keys One..Nine

// One line of a menu: a command, or with `subs` a page of its own.
struct Entry {
    int type = command::kNone;
    std::string label;
    int source = -1;  // the caller's handle for the command it stands for
    std::vector<Entry> subs;

    bool Menu() const { return !subs.empty(); }
};

// The team's commands first, in the team menu's order, then what only one officer can be
// told, then `equip` (may be null). A command the team menu already has is left out,
// pages of the same name are joined, and the officer's "Move..." page takes the place of
// the team's plain "Move To".
std::vector<Entry> MemberMenu(const std::vector<Entry>& team, const std::vector<Entry>& own, const Entry* equip);
// No page, at any depth, holds more than `limit` lines: what does not fit goes behind a
// last line `more`.
std::vector<Entry> Paginate(std::vector<Entry> page, const Entry& more, int limit = kPageSize);

// --- Generic and contextual -----------------------------------------------------------
// Which first page a menu shows while the game offers a contextual one, and what BACK
// does there.
class PageSwitch {
public:
    void Reset() { generic_ = contextual_ = false; }  // the menu was opened
    // A first page is due; `contextual` says the game built one for what is looked at.
    // Returns true when the generic page is to be shown instead of it.
    bool Show(bool contextual) {
        contextual_ = contextual;
        return contextual && generic_;
    }
    // BACK on the first page. True when the pages changed over.
    bool Back() {
        if (!contextual_) return false;
        generic_ = !generic_;
        return true;
    }
    // The text of the bottom line; nullptr: there is nothing to switch to.
    const char* Label() const {
        if (!contextual_) return nullptr;
        return generic_ ? "TO CONTEXTUAL" : "TO GENERIC";
    }

private:
    bool generic_ = false, contextual_ = false;
};

}  // namespace neoai::orders
