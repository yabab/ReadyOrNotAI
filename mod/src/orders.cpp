// The game builds its command menu in native code (USwatCommandWidget, the widget blueprint
// is only its layout): every 0.15 s while open it makes the list of commands for what the
// player looks at and hands it to one "show this page" function. The hooks are there and on
// the few functions that act on a choice. Offsets and addresses are those of this build
// (every address is checked against its bytes first).
#include "orders.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <neoai/orders.h>

#include "config.h"
#include "director.h"
#include "doorpull.h"
#include "doors.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "natives.h"
#include "officers.h"
#include "sdk.h"
#include "voice.h"
#include "SDK/UMG_classes.hpp"
#include "SDK/W_HumanCharacter_HUD_V2_classes.hpp"
#include "SDK/W_Options_Controls_UE5_classes.hpp"
#include "SDK/W_SWATTeamStatus_V2_classes.hpp"
#include <neoai/names.h>
#include <neoai/records.h>

namespace mod::orders {
namespace {

namespace core = neoai::orders;
using Command = SDK::FSwatCommand;
using Officer = SDK::ASWATCharacter;
using Widget = SDK::USwatCommandWidget;

// ---------------------------------------------------------------------------------------
// The game's data

struct Array {  // TArray
    std::uint8_t* data = nullptr;
    std::int32_t num = 0;
    std::int32_t max = 0;
};

static_assert(sizeof(Command) == 0x60);
constexpr std::size_t kSubCommands = 0x50;   // TArray<FSwatCommand>, unreflected
constexpr std::size_t kContextHit = 0x500;   // widget: weak pointer to what is looked at
constexpr std::size_t kGamepad = 0x8B1;      // widget
// widget: the page under the first stays up whatever is looked at (set from the entry chosen)
constexpr std::size_t kHoldPage = 0x300;
constexpr std::size_t kQueueHeld = 0x71C;    // widget, bit 0: a line chosen now is queued
constexpr std::size_t kInputBlocked = 0x30D9;  // player: no order keys while set
constexpr std::size_t kActivityCharacter = 0x208;
constexpr std::size_t kActivityTeamState = 0x248;  // UTeamBaseActivity: its order's data
// A team breach and clear keeps that pointer twice: its steps read it from a block of its own,
// filled as the activity starts (the game's 4D85DA0).
constexpr std::size_t kClearBlock = 0x2C8;  // UTeamBreachAndClearActivity: the block...
constexpr std::size_t kBlockActivity = 0x0;  // ...whose activity this is...
constexpr std::size_t kBlockData = 0x8;      // ...and the second pointer
// The SWAT controller's members that hold activities, first and last of each run. Other
// data lies between them, so nothing else may be read as one.
constexpr std::pair<std::size_t, std::size_t> kActivityRuns[] = {
    {0x0888, 0x0888},   // CurrentActivity
    {0x09A0, 0x09A0},   // CombatActivity
    {0x0A08, 0x0A40},   // MoveTo ... EscortedCharacter
    {0x0A90, 0x0B68}};  // FallIn ... EngageLessLethal

Command* At(const Array& list, int i) {
    return reinterpret_cast<Command*>(list.data + static_cast<std::size_t>(i) * sizeof(Command));
}

Array& Subs(Command* command) {
    return *reinterpret_cast<Array*>(reinterpret_cast<std::uint8_t*>(command) + kSubCommands);
}

template <class T>
Array& AsArray(T& array) {
    static_assert(sizeof(T) == sizeof(Array));
    return *reinterpret_cast<Array*>(&array);
}

std::uint8_t Byte(const void* object, std::size_t offset) {
    return static_cast<const std::uint8_t*>(object)[offset];
}

// An object kept across frames.
struct Ref {
    const SDK::UObject* object = nullptr;
    int index = -1;

    void Set(const SDK::UObject* o) {
        object = o;
        index = o ? o->Index : -1;
    }
    template <class T>
    T* Get() const {
        return object && game::IsAlive(object, index) ? static_cast<T*>(const_cast<SDK::UObject*>(object)) : nullptr;
    }
};

// ---------------------------------------------------------------------------------------
// The game's functions

struct Functions {
    void(__fastcall* buildPage)(void* widget);
    void(__fastcall* buildTeam)(void* widget, Array* out);
    void(__fastcall* buildMember)(void* widget, Officer* officer, Array* out, SDK::FString* name);
    void(__fastcall* assignKeys)(void* widget, Array* page);
    void(__fastcall* refresh)(void* widget);
    void(__fastcall* openCommand)(void* player);  // the OpenSwatCommand key's handler
    void(__fastcall* close)(void* widget);
    void(__fastcall* inputKey)(void* widget, void* outKey, std::uint64_t action);
    void*(__fastcall* makeCommand)(void* out, SDK::FText* text, std::uint8_t type, const SDK::UObject* target,
                                   std::uint8_t grabContext, std::uint8_t enabled, std::uint8_t hold,
                                   std::uint8_t textAsIssued);
    void*(__fastcall* makeMenu)(void* out, SDK::FText* text, std::uint8_t type, Array* subs, std::uint8_t enabled,
                                std::uint8_t hold, std::uint8_t textAsIssued);
    void*(__fastcall* copy)(void* out, const void* command);
    void(__fastcall* destroy)(void* command);
    void(__fastcall* grow)(Array* list, std::int32_t oldNum);
    void(__fastcall* free)(void* memory);
    void*(__fastcall* realloc)(void* original, std::size_t size, std::uint32_t alignment);
    void(__fastcall* destroyText)(SDK::FText* text);
    void(__fastcall* weakSet)(void* weak, const SDK::UObject* object);
    SDK::UObject*(__fastcall* weakGet)(const void* weak);  // FWeakObjectPtr::Get, reads 8 bytes
    void(__fastcall* equipSpecific)(void* activity, SDK::ABaseItem* item);
    SDK::FText*(__fastcall* characterName)(const Officer* officer, SDK::FText* out);  // the last name
    void(__fastcall* buildQueued)(void* widget, Array* out);  // the page of Execute and Cancel
} g_game{};

using SetPageFn = void(__fastcall*)(void* widget, Array* page, std::uint8_t context);
using TickFn = void(__fastcall*)(void* widget, void* geometry, float seconds);
using KeyFn = void(__fastcall*)(void* widget, void* key, std::uint8_t pressed);
using OpenFn = void(__fastcall*)(void* widget, std::uint8_t gamepad);
using IssueFn = std::uint64_t(__fastcall*)(void* widget, Command* command, std::uint8_t queued, std::uint8_t extra);
using DoCommandFn = std::uint64_t(__fastcall*)(void* widget, Command* command, std::uint8_t fromQueue,
                                               std::uint8_t team, void* context);
using SelectFn = void(__fastcall*)(void* player);
using EquipWeaponFn = std::uint64_t(__fastcall*)(void* activity);
using EquipItemFn = std::uint64_t(__fastcall*)(void* activity, std::uint8_t category);
using QueueFn = void(__fastcall*)(void* widget, Command* command);
using QueuedForFn = std::uint8_t(__fastcall*)(const void* manager, std::uint8_t position);
using WidgetFn = void(__fastcall*)(void* widget);
using SetTeamFn = void(__fastcall*)(void* widget, std::uint8_t team);
using HasQueuedFn = std::uint8_t(__fastcall*)(void* widget, std::uint8_t team);

SetPageFn g_setPage = nullptr;
TickFn g_tick = nullptr;
KeyFn g_key = nullptr;
OpenFn g_open = nullptr;
IssueFn g_issue = nullptr;
DoCommandFn g_doCommand = nullptr;
SelectFn g_select[3] = {};
void* g_selectAt[3] = {};  // red, blue, gold: called for the test stage, as the key binding does
void* g_keyAt = nullptr;
EquipWeaponFn g_equipWeapon = nullptr;
EquipItemFn g_equipItem = nullptr;
QueueFn g_queue = nullptr;
QueuedForFn g_queuedFor = nullptr;
WidgetFn g_execute = nullptr;  // the execute key's order
WidgetFn g_build = nullptr;    // the menu's builder, which also picks that order
SetTeamFn g_setTeam = nullptr;  // the menu's team, which drops it back to its first page
HasQueuedFn g_hasQueued = nullptr;  // whether a team has an order waiting
int g_building = 0;            // inside the menu's builder
bool g_spared = false;         // ...which was not told of the team's waiting order
bool g_ready = false;

// ---------------------------------------------------------------------------------------
// State

struct Menu {
    core::PageSwitch pages;
    Ref widget;
    Ref member;           // a member key's menu is about them
    SDK::ETeamType team{};  // the team picked when it was opened
    std::string title;      // over a menu about one officer
    bool individual = false;  // the page shown is about one officer: it gets their colour
    bool held = false;        // and/or ours: its submenus stay up whatever is looked at
};

struct Preference {
    Ref officer;
    Ref weapon;
};

Menu g_menu;
bool g_labelled = false;  // the bottom line carries our words: outlasts the menu it was put on
bool g_painted = false;   // the menu's lines carry our colour
Ref g_pending;                            // the member whose key is opening the menu
std::map<int, Preference> g_preferred;    // by the officer's object index
int g_restricting = 0;                    // inside an order that reaches one officer
std::map<std::string, SDK::FText> g_texts;

// An officer's own waiting order. The game holds one for each team, in a map on the squad
// manager. Each officer has such a map too, put in the manager's place while the game queues,
// carries out or drops an order of theirs: the game's own code then works on theirs alone.
constexpr std::size_t kQueueMap = 0x50;  // TMap<ETeamType, FQueuedSwatCommand>
static_assert(sizeof(SDK::USWATManager::QueuedSwatCommandMap) == kQueueMap);
constexpr std::size_t kQueueElement = 0x158, kQueuedType = 0x38;
constexpr int kExecute = 0x66, kCancel = 0x67;
constexpr int kOpenDoor = 29, kCloseDoor = 30;
struct alignas(8) Waiting {
    std::array<std::uint8_t, kQueueMap> map;
    Ref officer;
};
std::map<int, Waiting> g_waiting;       // by the officer's object index
const void* g_waitingOn = nullptr;      // the squad manager they are with: a new level, another
const Officer* g_queueOwner = nullptr;  // whose map is in the manager's place

// ---------------------------------------------------------------------------------------
// Faults
//
// A fault in this file's code, or in a game function it calls, switches off the order
// menus only: the hooks then pass straight through to the game and the rest of NeoAI keeps
// running. hook.h's Guard would switch off all of NeoAI, so whatever runs here has a
// Shield of its own.

constexpr DWORD kTestFault = 0xE0000001;  // the test stage's, raised inside a member page

bool g_off = false;               // the menus are the game's until it restarts
bool g_tidy = false;              // something of ours may still be on screen
bool g_faultNext = false;         // the test stage asked for one
char g_step[96] = "nothing yet";  // what is being done: a fault report says it
std::set<std::string> g_said;     // steps logged since the last press ([Debug] Trace)

void Step(const char* format, ...) {
    va_list args;
    va_start(args, format);
    std::vsnprintf(g_step, sizeof g_step, format, args);
    va_end(args);
    // Once a press: an open menu is rebuilt several times a second.
    if (Cfg().trace && g_said.insert(g_step).second) Log("Orders step: %s", g_step);
}

void NewPress(const char* what) {
    g_said.clear();
    Step("%s", what);
}

int ReportFault(const EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD& record = *info->ExceptionRecord;
    HMODULE module = nullptr;  // the game, or NeoAI itself
    wchar_t path[MAX_PATH] = L"?";
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<const wchar_t*>(record.ExceptionAddress), &module)) {
        GetModuleFileNameW(module, path, MAX_PATH);
    }
    const wchar_t* slash = std::wcsrchr(path, L'\\');
    const bool memory = record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2;
    LogAlways("FAULT in the order menus at step '%s': code %08lx at %ls+%llx, touching %llx", g_step, record.ExceptionCode,
              slash ? slash + 1 : path,
              static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(record.ExceptionAddress) -
                                              reinterpret_cast<std::uintptr_t>(module)),
              memory ? static_cast<unsigned long long>(record.ExceptionInformation[1]) : 0ULL);
    return EXCEPTION_EXECUTE_HANDLER;
}

void SwitchOff() {
    if (g_off) return;
    g_off = g_tidy = true;
    LogAlways("The order menus are the game's own until it restarts; the rest of NeoAI keeps running");
}

// False when `body` faulted. A fault skips destructors: what must be put back uses
// __finally (see Only).
bool Shield(void (*body)(void*), void* context) {
    __try {
        body(context);
        return true;
    } __except (ReportFault(GetExceptionInformation())) {
        SwitchOff();
        return false;
    }
}

template <class Body>
bool Shielded(Body&& body) {
    using Type = std::remove_reference_t<Body>;
    return Shield([](void* context) { (*static_cast<Type*>(context))(); }, &body);
}

// The same inside hook.h's Guard, for the detours: what this code asks of the engine is
// not fed back to NeoAI.
template <class Body>
void Guarded(Body&& body) {
    using Type = std::remove_reference_t<Body>;
    Guard(
        [](void* context) {
            Shielded(*static_cast<Type*>(context));
            return true;
        },
        &body);
}

bool Active() {
    return g_ready && !g_off && !Disabled() && director::Changing() && Cfg().orders;
}

// ---------------------------------------------------------------------------------------
// Text

std::wstring Wide(const std::string& text) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(size > 0 ? size : 1, L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
    out.resize(wcslen(out.c_str()));
    return out;
}

// A new FText, carrying one reference.
SDK::FText MakeText(const std::string& text) {
    const std::wstring wide = Wide(text);
    return SDK::UKismetTextLibrary::Conv_StringToText(SDK::FString(wide.c_str()));
}

// The same words kept for good, for widgets: they take their own reference.
const SDK::FText& Kept(const std::string& text) {
    auto it = g_texts.find(text);
    if (it == g_texts.end()) it = g_texts.emplace(text, MakeText(text)).first;
    return it->second;
}

std::string ReadText(const SDK::FText& text) {
    SDK::FString read = SDK::UKismetTextLibrary::Conv_TextToString(text);
    const std::string out = read.ToString();
    if (void* data = AsArray(read).data) g_game.free(data);  // the engine allocated it
    return out;
}

void SetCommandText(Command* command, const std::string& text) {
    SDK::FText fresh = MakeText(text);
    g_game.destroyText(&command->CommandText);
    std::memcpy(&command->CommandText, &fresh, sizeof fresh);
}

void Show(SDK::UTextWidget* widget, const SDK::FText& text) {
    if (!game::IsAlive(widget) || !game::IsAlive(widget->txt_Text)) return;
    reinterpret_cast<SDK::UTextBlock*>(widget->txt_Text)->SetText(text);
}

std::string Shown(SDK::UTextWidget* widget) {
    if (!game::IsAlive(widget) || !game::IsAlive(widget->txt_Text)) return {};
    return ReadText(reinterpret_cast<SDK::UTextBlock*>(widget->txt_Text)->GetText());
}

// ---------------------------------------------------------------------------------------
// The squad

SDK::USWATManager* Manager() {
    SDK::UWorld* world = game::World();
    if (!world) return nullptr;
    auto* manager = static_cast<SDK::USWATManager*>(
        SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(world, SDK::USWATManager::StaticClass()));
    return game::IsAlive(manager) ? manager : nullptr;
}

// Those who can be given an order.
std::vector<Officer*> Officers(SDK::USWATManager* manager) {
    std::vector<Officer*> out;
    if (!manager) return out;
    for (Officer* officer : manager->SwatAI) {
        if (game::IsAlive(officer) && game::IsA(officer, SDK::ASWATCharacter::StaticClass()) &&
            !officer->IsDeadOrUnconscious()) {
            out.push_back(officer);
        }
    }
    return out;
}

Officer* AsOfficer(const SDK::UObject* object, const std::vector<Officer*>& squad) {
    for (Officer* officer : squad) {
        if (officer == object) return officer;
    }
    return nullptr;
}

int Position(const Officer* officer) {
    const int position = static_cast<int>(officer->SquadPosition);
    return position >= 0 && position < 4 ? position : -1;
}

// Red or blue. An officer on neither team goes by their position: the game's first two
// are blue.
bool OnRed(const Officer* officer) {
    const SDK::ETeamType team = officer->GetTeam();
    if (team == SDK::ETeamType::TT_SERT_RED) return true;
    return team != SDK::ETeamType::TT_SERT_BLUE && Position(officer) >= 2;
}

// Everyone who has had a codename in this level, the fallen among them.
core::Codenames g_codenames;
std::vector<Ref> g_named;

void TakeCodenames(const std::vector<Officer*>& squad) {
    // Those of a level that has gone, first.
    for (std::size_t i = g_named.size(); i-- > 0;) {
        if (g_named[i].Get<Officer>()) continue;
        g_codenames.Forget(g_named[i].object);
        g_named.erase(g_named.begin() + static_cast<std::ptrdiff_t>(i));
    }
    std::vector<core::Codenames::Living> living;
    for (const Officer* officer : squad) living.push_back({officer, Position(officer), OnRed(officer)});
    g_codenames.Look(living);
    for (const Officer* officer : squad) {
        const bool listed = std::any_of(g_named.begin(), g_named.end(),
                                        [&](const Ref& one) { return one.object == officer; });
        if (listed || g_codenames.Of(officer) < 0) continue;
        g_named.emplace_back();
        g_named.back().Set(officer);
    }
}

// Which codename is theirs, 0 (Alpha) to 3, or -1.
int Member(const Officer* officer) {
    return g_codenames.Of(officer);
}

const char* Codename(const Officer* officer) {
    const char* name = core::MemberName(Member(officer));
    return name ? name : "?";
}

SDK::ASWATController* Controller(const Officer* officer) {
    auto* controller = officer->Controller;
    return game::IsAlive(controller) && game::IsA(controller, SDK::ASWATController::StaticClass())
               ? static_cast<SDK::ASWATController*>(controller)
               : nullptr;
}

// Where in a queue at a door an officer stands.
struct Stacked {
    SDK::ADoor* door = nullptr;
    SDK::AStackUpActor* spot = nullptr;
    int area = 0;  // EStackupGenArea: front left 1, front right 2, back left 3, back right 4
};

SDK::TArray<SDK::AStackUpActor*>* Spots(SDK::ADoor* door, int area) {
    switch (area) {
        case 1: return &door->FrontLeftStackUpPoints;
        case 2: return &door->FrontRightStackUpPoints;
        case 3: return &door->BackLeftStackUpPoints;
        case 4: return &door->BackRightStackUpPoints;
        default: return nullptr;
    }
}

int OtherSide(int area) {
    return area == 1 ? 2 : area == 2 ? 1 : area == 3 ? 4 : area == 4 ? 3 : 0;
}

bool StackOf(const Officer* officer, Stacked& out) {
    SDK::ASWATController* controller = Controller(officer);
    if (!controller) return false;
    auto* activity = controller->StackUpActivity;
    if (!game::IsAlive(activity)) return false;
    SDK::AStackUpActor* spot = activity->OccupiedStackUpActor;
    // AStackUpActor::OccupiedBy (private): the activity keeps its spot after leaving.
    if (!game::IsAlive(spot) ||
        *reinterpret_cast<SDK::AController* const*>(reinterpret_cast<const std::uint8_t*>(spot) + 0x2B8) !=
            controller) {
        return false;
    }
    SDK::ADoor* door = spot->LinkedDoor;
    if (!game::IsAlive(door)) return false;
    for (int area = 1; area <= 4; ++area) {
        for (SDK::AStackUpActor* other : *Spots(door, area)) {
            if (other != spot) continue;
            out = {door, spot, area};
            return true;
        }
    }
    return false;
}

// The codename's number of whoever holds place `place` in line at `area` of the door, or -1.
int Occupant(const std::vector<Officer*>& squad, const SDK::ADoor* door, int area, int place) {
    for (Officer* officer : squad) {
        Stacked stacked;
        if (StackOf(officer, stacked) && stacked.door == door && stacked.area == area &&
            static_cast<int>(stacked.spot->StackUpPosition) == place) {
            return Member(officer);
        }
    }
    return -1;
}

std::vector<SDK::ABaseWeapon*> Weapons(const Officer* officer) {
    std::vector<SDK::ABaseWeapon*> out;
    auto* inventory = officer->InventoryComp;
    if (!game::IsAlive(inventory)) return out;
    for (SDK::ABaseItem* item : inventory->InventoryItems) {
        if (game::IsAlive(item) && game::IsA(item, SDK::ABaseWeapon::StaticClass())) {
            out.push_back(static_cast<SDK::ABaseWeapon*>(item));
        }
    }
    return out;
}

// An officer's place in the line they have fallen in, and the order that put them there.
bool FallenIn(const Officer* officer, int& place, const std::uint8_t*& order) {
    SDK::ASWATController* controller = Controller(officer);
    SDK::UBaseActivity* activity = controller ? controller->CurrentActivity : nullptr;
    if (!game::IsAlive(activity) || !game::IsA(activity, SDK::UTeamFallinActivity::StaticClass())) return false;
    place = static_cast<int>(static_cast<SDK::UTeamBaseActivity*>(activity)->OverrideSquadPosition);
    order = *reinterpret_cast<const std::uint8_t* const*>(reinterpret_cast<const std::uint8_t*>(activity) +
                                                          kActivityTeamState);
    return place < static_cast<int>(SDK::ESquadPosition::SP_NONE) && order;
}

// Who holds place `wanted` in the queue `subject` is in: the line they have fallen in, or
// else the stack at a door. `member` gets their codename's number, -1 for nobody; false
// when `subject` is in neither.
bool Holder(const std::vector<Officer*>& squad, const Officer* subject, const core::Place& wanted, int& member) {
    int place = 0;
    const std::uint8_t* order = nullptr;
    Stacked stacked;
    if (FallenIn(subject, place, order)) {
        member = -1;
        for (Officer* officer : squad) {
            int theirs = 0;
            const std::uint8_t* their = nullptr;
            // As the game's own swap finds them: the same line has the same 16 bytes.
            if (FallenIn(officer, theirs, their) && theirs == wanted.position &&
                std::memcmp(their + 8, order + 8, 16) == 0) {
                member = Member(officer);
            }
        }
        return true;
    }
    if (!StackOf(subject, stacked)) return false;
    const int area = wanted.mirrored ? OtherSide(stacked.area) : stacked.area;
    member = Occupant(squad, stacked.door, area, wanted.position);
    return true;
}

// ---------------------------------------------------------------------------------------
// What an order is about (records.h)
//
// The game keeps it per team in the squad manager: the last record of each kind, and which of
// them the team is on. The activities of everyone told read it there, and write there how far
// they have got, for as long as they follow the order. A team's order is left to work that way,
// on those places and nothing of ours.
//
// An order to one officer, or to some of a team, would write over what the rest are working from.
// For its length the team's places are set aside as they are, and filled with what those it is
// for were last told. What it wrote is then moved into a record of NeoAI's, noted for them and
// read by their activities, and the team's places are put back.

namespace records = neoai::records;
constexpr std::size_t kKindCount = records::kKinds.size();
constexpr int kMostTold = 16;
using Told = std::array<Officer*, kMostTold>;

struct alignas(16) OrderData {
    records::Bytes bytes;
    std::size_t kind;
    std::uint8_t team;  // in whose place in the manager it was written
};
using Sources = std::array<const OrderData*, kKindCount>;

// What an officer has been told apart from their team, as the game notes it for a team.
struct Notes {
    Sources last{};    // of each kind; null: as the team was told
    int current = -1;  // the kind they are on; -1: none
};

std::vector<std::unique_ptr<OrderData>> g_orderData;  // for the level: anything may still read one
std::map<std::pair<int, std::uint8_t>, Notes> g_notes;  // by the officer's object index, and team
Ref g_orderDataOf;                                    // ...of this squad manager

struct Under {  // the outermost order under way that is not a team's
    std::uint8_t team;
    Told told;
    int count;
    bool everyone;  // its lists keep all they name, not only those told
    bool held;      // the team's places are set aside
    Sources from;   // what the places were filled from; null: from what was set aside
    std::uint8_t* current;  // and the current order put beside them
    records::Aside aside;
};
Under g_under;
int g_ordering = 0;  // such orders under way, one inside another

records::Aside g_seen;  // the places of the team, while a menu is shown one officer's
bool g_looking = false;

// Whether an activity is one that can have an order's data.
bool HoldsData(const SDK::UObject* activity) {
    return game::IsAlive(activity) && activity->Class &&
           activity->Class->Size >= static_cast<int>(kActivityTeamState + sizeof(void*));
}

// The record an officer's activity reads its order from.
const std::uint8_t* DataOf(const SDK::UObject* activity) {
    if (!HoldsData(activity)) return nullptr;
    return *reinterpret_cast<const std::uint8_t* const*>(reinterpret_cast<const std::uint8_t*>(activity) +
                                                         kActivityTeamState);
}

// Calls `each` with every place the activity keeps that pointer: whatever moves the one has to
// move the other, or its steps write one record and wait on another.
template <class Each>
void DataPointers(SDK::UObject* activity, Each&& each) {
    if (!HoldsData(activity)) return;
    auto* bytes = reinterpret_cast<std::uint8_t*>(activity);
    each(reinterpret_cast<std::uint8_t**>(bytes + kActivityTeamState));
    if (!activity->IsA(SDK::UTeamBreachAndClearActivity::StaticClass())) return;
    auto* block = *reinterpret_cast<std::uint8_t**>(bytes + kClearBlock);
    if (block && *reinterpret_cast<SDK::UObject**>(block + kBlockActivity) == activity) {
        each(reinterpret_cast<std::uint8_t**>(block + kBlockData));
    }
}

// Calls `each` with every activity there is and each place it keeps such a pointer.
template <class Each>
void EveryPointer(Each&& each) {
    const SDK::UClass* type = SDK::UBaseActivity::StaticClass();
    auto* objects = SDK::UObject::GObjects.GetTypedPtr();
    for (int i = 0; i < objects->Num(); ++i) {
        SDK::UObject* object = objects->GetByIndex(i);
        if (!game::IsAlive(object) || !object->IsA(type)) continue;
        DataPointers(object, [&](std::uint8_t** use) { each(object, use); });
    }
}

// Calls `each` with the activities the officer has, under way or not.
template <class Each>
void EachActivity(const Officer* officer, Each&& each) {
    SDK::ASWATController* controller = Controller(officer);
    if (!controller) return;
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(controller);
    for (const auto& [first, last] : kActivityRuns) {
        for (std::size_t at = first; at <= last; at += sizeof(void*)) {
            each(*reinterpret_cast<SDK::UObject* const*>(bytes + at));
        }
    }
    for (SDK::UBaseActivity* queued : controller->ActivityQueue) each(queued);
}

// Calls `each` with what the officer is working from: now, next, and in the stack at a door
// they hold a place in.
template <class Each>
void Working(const Officer* officer, Each&& each) {
    SDK::ASWATController* controller = Controller(officer);
    if (!controller) return;
    each(DataOf(controller->CurrentActivity));
    for (SDK::UBaseActivity* queued : controller->ActivityQueue) each(DataOf(queued));
    Stacked stacked;
    if (StackOf(officer, stacked)) each(DataOf(controller->StackUpActivity));
}

bool Reads(const Officer* officer, const std::uint8_t* record) {
    bool found = false;
    Working(officer, [&](const std::uint8_t* data) { found = found || data == record; });
    return found;
}

const OrderData* OurData(const std::uint8_t* data) {
    for (const auto& one : g_orderData) {
        if (one->bytes.data() == data) return one.get();
    }
    return nullptr;
}

std::uint8_t* BytesOf(SDK::USWATManager* manager) {
    return reinterpret_cast<std::uint8_t*>(manager);
}

// The team whose place in the manager `data` is, or -1.
int TeamAt(const std::uint8_t* manager, const std::uint8_t* data) {
    for (const records::Kind& kind : records::kKinds) {
        for (int entry = 0; entry < records::kTeams; ++entry) {
            if (data == manager + records::RecordAt(kind, entry)) return manager[kind.at + entry * kind.stride];
        }
    }
    return -1;
}

// Where the officer's order is.
struct Origin {
    bool own = false;     // in a record of NeoAI's: it was not their team's
    bool found = false;   // false: they have none, and `team` is theirs
    std::uint8_t team;    // in whose places it was written
};

Origin OriginOf(SDK::USWATManager* manager, const Officer* officer) {
    Origin origin;
    origin.team = static_cast<std::uint8_t>(officer->GetTeam());
    Working(officer, [&](const std::uint8_t* data) {
        if (origin.found || !data) return;
        if (const OrderData* own = OurData(data)) {
            origin = {true, true, own->team};
        } else if (const int team = TeamAt(BytesOf(manager), data); team >= 0) {
            origin = {false, true, static_cast<std::uint8_t>(team)};
        }
    });
    return origin;
}

// Those of `team` who can be told: everyone, for gold.
int TeamMembers(SDK::USWATManager* manager, std::uint8_t team, Told& out) {
    int count = 0;
    for (Officer* officer : Officers(manager)) {
        const bool of = team == static_cast<std::uint8_t>(SDK::ETeamType::TT_SQUAD) ||
                        team == static_cast<std::uint8_t>(officer->GetTeam());
        if (of && count < kMostTold) out[count++] = officer;
    }
    return count;
}

void* Allocate(std::size_t size) {
    return g_game.realloc(nullptr, size, 0);
}

void Release(const void* memory) {
    g_game.free(const_cast<void*>(memory));
}

bool Everyone(const void*) {
    return true;
}

bool Among(const Told& told, int count, const void* officer) {
    return std::find(told.begin(), told.begin() + count, officer) != told.begin() + count;
}

// Whom the order under way is for.
bool ToldNow(const void* officer) {
    return g_under.everyone || Among(g_under.told, g_under.count, officer);
}

// False when this squad's data cannot be kept: its orders then write it as in the game.
bool Keeping(SDK::USWATManager* manager) {
    if (!g_game.realloc || !manager) return false;
    if (g_orderDataOf.Get<SDK::USWATManager>() == manager) return true;
    const std::uint8_t* bytes = BytesOf(manager);
    constexpr auto kRed = static_cast<std::uint8_t>(SDK::ETeamType::TT_SERT_RED);
    if (records::EntryOf(records::kCurrent, bytes, kRed) < 0) return false;  // the level is still starting
    for (const records::Kind& kind : records::kKinds) {
        if (records::EntryOf(kind, bytes, kRed) < 0) return false;
    }
    for (const auto& data : g_orderData) {  // the last level's
        records::Drop(records::kKinds[data->kind], data->bytes.data(), Release);
    }
    g_orderData.clear();
    g_notes.clear();
    g_orderDataOf.Set(manager);
    return true;
}

// Fills the places set aside with what `told` were last told apart from their team: of each kind
// the record they have, if those who have one have the same, and otherwise the team's. `keep` says
// whom the lists name. For an order the records are copied; for a menu, which only reads, their
// lists are shared.
template <class Keep>
Sources Fill(const records::Aside& aside, std::uint8_t team, Officer* const* told, int count, Keep&& keep,
             bool forAnOrder) {
    Sources from{};
    std::array<bool, kKindCount> differ{};
    bool noted = false, agree = true;
    int now = -1;
    for (int i = 0; i < count; ++i) {
        const auto found = g_notes.find({told[i]->Index, team});
        if (found == g_notes.end()) continue;
        const Notes& notes = found->second;
        agree = agree && (!noted || notes.current == now);
        now = notes.current;
        noted = true;
        for (std::size_t k = 0; k < kKindCount; ++k) {
            if (!notes.last[k]) continue;
            differ[k] = differ[k] || (from[k] && from[k] != notes.last[k]);
            from[k] = notes.last[k];
        }
    }
    for (std::size_t k = 0; k < kKindCount; ++k) {
        const records::Kind& kind = records::kKinds[k];
        if (differ[k]) from[k] = nullptr;
        const std::uint8_t* source = from[k] ? from[k]->bytes.data() : aside.records[k].data();
        if (forAnOrder) {
            records::Copy(kind, source, aside.places[k], keep, Allocate);
        } else if (from[k]) {
            std::memcpy(aside.places[k], source, kind.size);
        }
    }
    if (noted && agree) {
        const std::uint8_t* current = now < 0 ? nullptr : aside.places[now];
        std::memcpy(aside.currentAt, &current, sizeof current);
    }
    return from;
}

// Moves a place's record into one of NeoAI's.
OrderData* Take(std::uint8_t* place, std::size_t k, std::uint8_t team) {
    auto data = std::make_unique<OrderData>();
    data->kind = k;
    data->team = team;
    records::Move(records::kKinds[k], place, data->bytes.data());
    g_orderData.push_back(std::move(data));
    return g_orderData.back().get();
}

// Points the officer's activities that read `from` at `to`.
void Repoint(const Officer* officer, const std::uint8_t* from, std::uint8_t* to) {
    EachActivity(officer, [&](SDK::UObject* activity) {
        DataPointers(activity, [&](std::uint8_t** use) {
            if (*use == from) *use = to;
        });
    });
}

// The start of an order that is not a team's, to `told`, written in `team`'s places. `open` is
// set when End must follow. One inside another is part of it.
void Begin(bool& open, SDK::USWATManager* manager, std::uint8_t team, Officer* const* told, int count, bool everyone) {
    if (g_off || g_looking) return;
    if (!g_ordering) {
        if (count <= 0 || !Keeping(manager)) return;
        g_under = {team, {}, std::min(count, kMostTold), everyone};
        std::copy(told, told + g_under.count, g_under.told.begin());
    }
    open = true;
    if (g_ordering++) return;
    Step("order: the data of those told");
    records::Aside& aside = g_under.aside;
    if (!records::SetAside(BytesOf(manager), team, aside)) return;
    g_under.held = true;
    if (!everyone) {
        // The rest of the team go on reading theirs, where it was set aside.
        std::set<const SDK::UObject*> theirs;
        for (int i = 0; i < g_under.count; ++i) {
            EachActivity(g_under.told[i], [&](const SDK::UObject* activity) { theirs.insert(activity); });
        }
        EveryPointer([&](const SDK::UObject* activity, std::uint8_t** use) {
            if (theirs.count(activity)) return;
            for (std::size_t k = 0; k < kKindCount; ++k) {
                if (*use == aside.places[k]) *use = aside.records[k].data();
            }
        });
    }
    g_under.from = Fill(aside, team, g_under.told.data(), g_under.count, ToldNow, true);
    std::memcpy(&g_under.current, aside.currentAt, sizeof g_under.current);
    Log("Orders: an order to %d of team %d, apart from the team's, from their own data:%s%s%s%s", g_under.count, team,
        g_under.from[0] ? " team" : "", g_under.from[1] ? " stack-up" : "", g_under.from[2] ? " breach" : "",
        g_under.from[3] ? " fall-in" : "");
}

// The end of it: what it wrote is those told's own, and the team's places are the team's again.
void End(SDK::USWATManager* manager) {
    if (--g_ordering || !g_under.held) return;
    g_under.held = false;
    const records::Aside& aside = g_under.aside;
    std::uint8_t* current = nullptr;
    std::memcpy(&current, aside.currentAt, sizeof current);
    std::array<OrderData*, kKindCount> wrote{};
    bool any = current != g_under.current;
    int now = -1;  // the kind they are on
    for (std::size_t k = 0; k < kKindCount; ++k) {
        const OrderData* from = g_under.from[k];
        const std::uint8_t* before = from ? from->bytes.data() : aside.records[k].data();
        if (records::Changed(records::kKinds[k], aside.places[k], before, ToldNow)) {
            wrote[k] = Take(aside.places[k], k, g_under.team);
            any = true;
        }
        if (current == aside.places[k]) now = static_cast<int>(k);
    }
    EveryPointer([&](const SDK::UObject*, std::uint8_t** use) {
        for (std::size_t k = 0; k < kKindCount; ++k) {
            if (*use == aside.places[k]) {
                const OrderData* theirs = wrote[k] ? wrote[k] : g_under.from[k];
                if (theirs) *use = const_cast<std::uint8_t*>(theirs->bytes.data());
            } else if (*use == aside.records[k].data()) {
                *use = aside.places[k];
            }
        }
    });
    for (const Officer* officer : any ? Officers(manager) : std::vector<Officer*>{}) {
        // Also whom the game picked itself, when nobody was named.
        const bool theirs = Among(g_under.told, g_under.count, officer) ||
                            std::any_of(wrote.begin(), wrote.end(), [&](const OrderData* data) {
                                return data && Reads(officer, data->bytes.data());
                            });
        if (!theirs) continue;
        Notes& notes = g_notes[{officer->Index, g_under.team}];
        notes.current = now;
        for (std::size_t k = 0; k < kKindCount; ++k) {
            if (!wrote[k]) continue;
            notes.last[k] = wrote[k];
            // As in the game, where what they were told before is the very record just written.
            if (const OrderData* from = g_under.from[k]) Repoint(officer, from->bytes.data(), wrote[k]->bytes.data());
        }
    }
    for (std::size_t k = 0; k < kKindCount; ++k) records::Drop(records::kKinds[k], aside.places[k], Release);
    records::PutBack(aside);
}

// After an order of `team`'s, which the game wrote in the team's places: whoever it took off an
// order of their own has none any more.
void Settle(SDK::USWATManager* manager, std::uint8_t team) {
    if (g_off || g_ordering || g_notes.empty() || !Keeping(manager)) return;
    Told members{};
    const int count = TeamMembers(manager, team, members);
    for (int i = 0; i < count; ++i) {
        const Officer* officer = members[i];
        bool taken = false;
        Working(officer, [&](const std::uint8_t* data) {
            taken = taken || (data && TeamAt(BytesOf(manager), data) >= 0);
        });
        if (!taken) continue;
        // A breach and clear already under way keeps its second pointer: the game's own places
        // never move, so it does not look at it again.
        EachActivity(officer, [&](SDK::UObject* activity) {
            std::uint8_t* order = nullptr;
            DataPointers(activity, [&](std::uint8_t** use) {
                if (!order) {
                    order = *use;
                } else if (*use != order && TeamAt(BytesOf(manager), order) >= 0 && OurData(*use)) {
                    *use = order;
                }
            });
        });
        const int erased = static_cast<int>(
            std::erase_if(g_notes, [&](const auto& one) { return one.first.first == officer->Index; }));
        if (erased) Log("Orders: %s is back on the team's orders", Codename(officer));
    }
}

// For a menu about `officer`: `team`'s places show what they were told, if that is not what the
// team was, until LookAway.
void Look(bool& looking, SDK::USWATManager* manager, std::uint8_t team, Officer* officer) {
    if (g_off || g_ordering || g_looking || !Keeping(manager) || !g_notes.count({officer->Index, team})) return;
    if (!records::SetAside(BytesOf(manager), team, g_seen)) return;
    looking = g_looking = true;
    Fill(g_seen, team, &officer, 1, Everyone, false);
}

void LookAway() {
    records::PutBack(g_seen);
    g_looking = false;
}

// Runs `body` as an order to `told`, apart from their team's. __finally also runs when a fault
// unwinds through here.
void WithOrder(SDK::USWATManager* manager, std::uint8_t team, Officer* const* told, int count, bool everyone,
               void (*body)(void*), void* context) {
    bool open = false;
    __try {
        Shielded([&] { Begin(open, manager, team, told, count, everyone); });
        body(context);
    } __finally {
        if (open) Shielded([&] { End(manager); });
    }
}

// Whether what follows from an order of `owner`'s has to be kept apart from the team's: the order
// was not the team's, or it goes to `told` alone while others still work from the team's places.
bool Separate(SDK::USWATManager* manager, const Officer* owner, Officer* const* told, int count, const Origin& origin) {
    if (origin.own || (!origin.found && g_notes.count({owner->Index, origin.team}))) return true;
    if (!told) return false;
    for (const Officer* officer : Officers(manager)) {
        if (std::find(told, told + count, officer) != told + count) continue;
        bool others = false;
        Working(officer, [&](const std::uint8_t* data) {
            others = others || (data && TeamAt(BytesOf(manager), data) == origin.team);
        });
        if (others) return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------
// An order that reaches one officer
//
// The game's orders go to a team: whoever of USWATManager::SwatAI is on it. For the length
// of the call that list holds only the officer meant.

// What has been changed, to be put back. All zero: nothing.
struct Restriction {
    SDK::USWATManager* manager;
    Officer* officer;
    Widget* widget;      // its team was changed
    std::uint8_t* data;  // SwatAI's, to see that it is still the same list
    int swapped, count;
    SDK::ETeamType team;
    bool counted, ordering, looking;
};

// `ordered`: for an order, not only to see what the officer could be told.
void Restrict(Restriction& held, SDK::USWATManager* manager, Officer* officer, Widget* widget, std::uint8_t team,
              bool ordered) {
    held.manager = manager;
    held.officer = officer;
    if (ordered) {
        Begin(held.ordering, manager, team, &held.officer, 1, false);
    } else {
        Look(held.looking, manager, team, officer);
    }
    Array& list = AsArray(manager->SwatAI);
    auto* members = reinterpret_cast<Officer**>(list.data);
    for (int i = 0; i < list.num; ++i) {
        if (members[i] != officer) continue;
        std::swap(members[0], members[i]);
        held.swapped = i;
        held.count = list.num;
        held.data = list.data;
        list.num = 1;
        break;
    }
    if (widget) {
        held.team = widget->ActiveTeamType;
        held.widget = widget;
        widget->ActiveTeamType = officer->GetTeam();
    }
    ++g_restricting;
    held.counted = true;
}

// The squad list first: the game cannot do without it whole.
void Restore(const Restriction& held) {
    if (held.counted) --g_restricting;
    if (held.data) {
        Array& list = AsArray(held.manager->SwatAI);
        if (list.data == held.data && list.num == 1) {
            auto* members = reinterpret_cast<Officer**>(list.data);
            list.num = held.count;
            std::swap(members[0], members[held.swapped]);
        } else {
            Log("Orders: the squad list changed during an order");
        }
    }
    if (held.widget) held.widget->ActiveTeamType = held.team;
    if (held.ordering) End(held.manager);
    if (held.looking) LookAway();
}

// Runs `body` with only `officer` on the squad list. __finally also runs when a fault
// unwinds through here to a Shield.
void WithOnly(SDK::USWATManager* manager, Officer* officer, Widget* widget, std::uint8_t team, void (*body)(void*),
              void* context, bool ordered = true) {
    Restriction held{};
    __try {
        Restrict(held, manager, officer, widget, team, ordered);
        body(context);
    } __finally {
        Restore(held);
    }
}

template <class Body>
void Only(SDK::USWATManager* manager, Officer* officer, Widget* widget, Body&& body, bool ordered = true) {
    using Type = std::remove_reference_t<Body>;
    WithOnly(manager, officer, widget, static_cast<std::uint8_t>(officer->GetTeam()),
             [](void* context) { (*static_cast<Type*>(context))(); }, &body, ordered);
}

// ---------------------------------------------------------------------------------------
// An officer's waiting order

// Whether a queue map has anything in it: slots used, less those freed.
bool Holds(const std::uint8_t* map) {
    std::int32_t slots, freed;
    std::memcpy(&slots, map + 0x08, sizeof slots);
    std::memcpy(&freed, map + 0x34, sizeof freed);
    return slots > freed;
}

// The command type of what it holds: of the first slot whose allocation bit is set.
std::uint8_t WaitingType(const std::uint8_t* map) {
    const std::uint8_t* data;
    const std::uint32_t* bits;
    std::int32_t slots;
    std::memcpy(&data, map, sizeof data);
    std::memcpy(&slots, map + 0x08, sizeof slots);
    std::memcpy(&bits, map + 0x20, sizeof bits);
    if (!bits) bits = reinterpret_cast<const std::uint32_t*>(map + 0x10);  // still in the map itself
    for (int i = 0; i < slots; ++i) {
        if (bits[i / 32] >> (i % 32) & 1) return data[i * kQueueElement + kQueuedType];
    }
    return 0;
}

// The officer's map, made empty if they have none yet.
Waiting& WaitingOf(SDK::USWATManager* manager, Officer* officer) {
    if (g_waitingOn != manager) {
        g_waiting.clear();
        g_waitingOn = manager;
    }
    Waiting& own = g_waiting[officer->Index];
    if (own.officer.Get<Officer>() != officer) {
        // As the game makes an empty one: room for 128 allocation bits, no freed slot.
        const std::int32_t bits = 128, none = -1;
        own.map = {};
        std::memcpy(own.map.data() + 0x2C, &bits, sizeof bits);
        std::memcpy(own.map.data() + 0x30, &none, sizeof none);
        own.officer.Set(officer);
    }
    return own;
}

bool HasWaiting(const SDK::USWATManager* manager, const Officer* officer) {
    if (!manager || !officer || g_waitingOn != manager) return false;
    const auto found = g_waiting.find(officer->Index);
    return found != g_waiting.end() && found->second.officer.Get<Officer>() == officer &&
           Holds(found->second.map.data());
}

// The living officers of `team` (everyone, for gold) with an order waiting.
std::vector<Officer*> Waiters(SDK::USWATManager* manager, SDK::ETeamType team) {
    std::vector<Officer*> out;
    if (!manager || g_waitingOn != manager) return out;
    for (Officer* officer : Officers(manager)) {
        const bool theirs = team == SDK::ETeamType::TT_SQUAD || (team == SDK::ETeamType::TT_SERT_RED) == OnRed(officer);
        if (theirs && HasWaiting(manager, officer)) out.push_back(officer);
    }
    return out;
}

// Runs `body` with the officer's map where the game looks for the teams', and their team as
// the one picked: the game keeps an order under the picked team.
void WithQueueOf(SDK::USWATManager* manager, Officer* officer, Widget* widget, void (*body)(void*), void* context) {
    Waiting& own = WaitingOf(manager, officer);
    auto* map = reinterpret_cast<std::uint8_t*>(&manager->QueuedSwatCommandMap);
    const SDK::ETeamType team = widget->ActiveTeamType;
    const SDK::ETeamType theirs = OnRed(officer) ? SDK::ETeamType::TT_SERT_RED : SDK::ETeamType::TT_SERT_BLUE;
    bool swapped = false;
    __try {
        std::swap_ranges(map, map + kQueueMap, own.map.data());
        swapped = true;
        g_queueOwner = officer;
        widget->ActiveTeamType = theirs;
        body(context);
    } __finally {
        if (swapped) std::swap_ranges(map, map + kQueueMap, own.map.data());
        g_queueOwner = nullptr;
        widget->ActiveTeamType = team;
    }
}

template <class Body>
void WithQueue(SDK::USWATManager* manager, Officer* officer, Widget* widget, Body&& body) {
    using Type = std::remove_reference_t<Body>;
    WithQueueOf(manager, officer, widget, [](void* context) { (*static_cast<Type*>(context))(); }, &body);
}

// ---------------------------------------------------------------------------------------
// Pages

Command* Append(Array& list) {
    const std::int32_t old = list.num;
    list.num = old + 1;
    if (list.num > list.max) g_game.grow(&list, old);
    return At(list, old);
}

void Empty(Array& list) {
    for (int i = 0; i < list.num; ++i) g_game.destroy(At(list, i));
    if (list.data) g_game.free(list.data);
    list = {};
}

Array Copy(const Array& list) {
    Array out;
    for (int i = 0; i < list.num; ++i) g_game.copy(Append(out), At(list, i));
    return out;
}

void Replace(Array& list, Array& fresh) {
    Empty(list);
    list = fresh;
    fresh = {};
}

// The 9-bang entry orders are never marked: DoCommand may have its own use for theirs.
bool IsNineBangEntry(const Command* command) {
    const int type = static_cast<int>(command->CommandType);
    return type >= 0x89 && type <= 0x8F;
}

// Marks commands as being for one officer: CommandTarget2, which the team's commands leave
// empty, travels with the command into the queue.
void Mark(Array& list, Officer* officer) {
    for (int i = 0; i < list.num; ++i) {
        Command* command = At(list, i);
        Step("mark: line %d, type %d", i + 1, static_cast<int>(command->CommandType));
        if (!IsNineBangEntry(command) && !g_game.weakGet(&command->CommandTarget2)) {
            g_game.weakSet(&command->CommandTarget2, officer);
        }
        Mark(Subs(command), officer);
    }
}

std::vector<core::Entry> Convert(const Array& list, std::vector<const Command*>& sources) {
    std::vector<core::Entry> out;
    for (int i = 0; i < list.num; ++i) {
        Command* command = At(list, i);
        core::Entry entry;
        entry.type = static_cast<int>(command->CommandType);
        entry.label = ReadText(command->CommandText);
        entry.source = static_cast<int>(sources.size());
        sources.push_back(command);
        entry.subs = Convert(Subs(command), sources);
        out.push_back(std::move(entry));
    }
    return out;
}

void MakeMenu(Command* slot, const std::string& label) {
    SDK::FText text = MakeText(label);
    Array none;
    g_game.makeMenu(slot, &text, 0, &none, 1, 0, 0);
}

void Emit(const std::vector<core::Entry>& page, const std::vector<const Command*>& sources, Array& out) {
    for (const core::Entry& entry : page) {
        Command* slot = Append(out);
        if (entry.source >= 0) g_game.copy(slot, sources[entry.source]);
        else MakeMenu(slot, entry.label);
        if (!entry.Menu()) continue;
        Empty(Subs(slot));
        Emit(entry.subs, sources, Subs(slot));
    }
}

// The one menu of a single officer: the team's commands told to reach only them, their own,
// and which weapon to use.
Array MemberPage(Widget* widget, Officer* officer, SDK::USWATManager* manager) {
    Array team, own, weapons, holder;
    Step("member page: the team's orders for %s", Codename(officer));
    Only(manager, officer, widget, [&] {
        if (g_faultNext) {
            g_faultNext = false;
            RaiseException(kTestFault, 0, 0, nullptr);
        }
        g_game.buildTeam(widget, &team);
    }, false);  // to read what they could be told
    Mark(team, officer);
    Step("member page: their own orders");
    SDK::FString name;  // consumed; the game puts the officer's last name in the title
    g_game.buildMember(widget, officer, &own, &name);
    Step("member page: their weapons");

    std::vector<std::string> labels;
    for (SDK::ABaseWeapon* weapon : Weapons(officer)) {
        const std::string label = ReadText(weapon->ItemName);
        if (std::find(labels.begin(), labels.end(), label) != labels.end()) continue;
        labels.push_back(label);
        Command* slot = Append(weapons);
        SDK::FText text = MakeText(label);
        g_game.makeCommand(slot, &text, 0, weapon, 0, 1, 0, 0);
        g_game.weakSet(&slot->CommandTarget2, officer);
    }
    MakeMenu(Append(holder), "Equip...");

    Step("member page: putting it together");
    std::vector<const Command*> sources;
    const std::vector<core::Entry> teamEntries = Convert(team, sources);
    const std::vector<core::Entry> ownEntries = Convert(own, sources);
    core::Entry equip;
    equip.label = "Equip...";
    equip.subs = Convert(weapons, sources);
    equip.source = static_cast<int>(sources.size());
    sources.push_back(At(holder, 0));

    core::Entry more;
    more.label = "More...";
    Array out;
    Emit(core::Paginate(core::MemberMenu(teamEntries, ownEntries, &equip), more), sources, out);
    Step("member page: clearing up");
    Empty(team);
    Empty(own);
    Empty(weapons);
    Empty(holder);
    return out;
}

// The game calls the first in any queue "Alpha", the second "Bravo": say who it is.
void NamePlaces(Array& list, Officer* about, const std::vector<Officer*>& squad) {
    for (int i = 0; i < list.num; ++i) {
        Command* command = At(list, i);
        NamePlaces(Subs(command), about, squad);
        core::Place place;
        if (!core::PlaceOfCommand(static_cast<int>(command->CommandType), place)) continue;
        Step("queue names: line %d, type %d", i + 1, static_cast<int>(command->CommandType));
        Officer* subject = AsOfficer(g_game.weakGet(&command->CommandTarget), squad);
        if (!subject) subject = about;
        int holder = -1;
        if (!subject || !Holder(squad, subject, place, holder)) continue;
        const std::string text = ReadText(command->CommandText);
        const std::string named = core::NameThePlace(text, place.position, holder);
        if (named != text) SetCommandText(command, named);
    }
}

// The menu of a door gets one more line at its end, so that the game's keep their keys: the pull,
// ajar or open. Both are the game's own Open Door in other words (doorpull.h), a team's too.
void OfferPull(Widget* widget, Array& list) {
    Step("menu page: the pull");
    const SDK::UObject* looked = g_game.weakGet(reinterpret_cast<const std::uint8_t*>(widget) + kContextHit);
    if (!doorpull::Orderable(looked)) return;
    const bool ajar = looked && game::IsA(looked, SDK::ADoor::StaticClass()) &&
                      doors::PulledAjar(static_cast<const SDK::ADoor*>(looked));
    int from = -1;
    for (int i = 0; i < list.num && from < 0; ++i) {
        const int type = static_cast<int>(At(list, i)->CommandType);
        // Pulled ajar the game may offer to close it, and it can still come the rest of the way.
        if (Subs(At(list, i)).num == 0 && (type == kOpenDoor || (type == kCloseDoor && ajar))) from = i;
    }
    if (from < 0) return;
    Command* menu = Append(list);
    MakeMenu(menu, "Pull Door...");
    for (const doorpull::Kind kind : {doorpull::Kind::Ajar, doorpull::Kind::Open}) {
        if (kind == doorpull::Kind::Ajar && ajar) continue;
        Command* line = Append(Subs(menu));
        g_game.copy(line, At(list, from));
        SetCommandText(line, doorpull::Words(kind));
        line->CommandType = static_cast<SDK::ESwatCommand>(kOpenDoor);
        line->bCommandTextAsIssuedText = true;
    }
    if (list.num <= core::kPageSize) return;
    std::vector<const Command*> sources;
    core::Entry more;
    more.label = "More...";
    const std::vector<core::Entry> entries = Convert(list, sources);
    Array fresh;
    Emit(core::Paginate(entries, more), sources, fresh);
    Replace(list, fresh);
}

struct Page {
    Widget* widget;
    Array* list;
    std::uint8_t context;  // 1 queued orders, 2 a character, 3 a door, 0 anything else
};

std::string LastName(const Officer* officer) {
    SDK::FText text{};
    g_game.characterName(officer, &text);
    const std::string name = ReadText(text);
    g_game.destroyText(&text);
    return name;
}

void Arrange(Page& page) {
    Widget* widget = page.widget;
    Step("menu page: context %d", page.context);
    if (g_menu.widget.object != widget) {
        g_menu = {};
        g_menu.widget.Set(widget);
    }
    Step("menu page: the squad");
    SDK::USWATManager* manager = Manager();
    if (!manager) return;
    const std::vector<Officer*> squad = Officers(manager);
    Step("menu page: what is looked at");
    Officer* looked =
        AsOfficer(g_game.weakGet(reinterpret_cast<const std::uint8_t*>(widget) + kContextHit), squad);

    g_menu.individual = g_menu.held = false;
    Officer* member = g_menu.member.Get<Officer>();
    if (g_menu.member.object && (!AsOfficer(member, squad) || widget->ActiveTeamType != g_menu.team)) {
        g_menu.member = {};  // they fell, or another team was picked
        member = nullptr;
    }
    // One officer's own waiting order shows as a team's does: Execute and Cancel, no more.
    Officer* holder = member ? member : page.context == 2 ? looked : nullptr;
    if (holder && HasWaiting(manager, holder)) {
        Step("menu page: the officer's waiting order");
        g_menu.title = core::MemberTitle(Member(holder), LastName(holder));
        g_menu.individual = true;
        g_menu.pages.Show(false);
        Array fresh;
        WithQueue(manager, holder, widget, [&] { g_game.buildQueued(widget, &fresh); });
        Mark(fresh, holder);
        Replace(*page.list, fresh);
        page.context = 1;
        return;
    }
    // Execute and Cancel are the team's. The game builds them, and nothing else, whenever the
    // team picked has an order waiting, so also over one officer's menu: theirs stays theirs.
    const bool waiting = page.context == 1;
    if (waiting && !member) {
        g_menu.title.clear();
        g_menu.pages.Show(false);
        return;
    }

    // A menu about one officer, by their key or by looking at them, is headed by them.
    Officer* titled = member ? member : page.context == 2 ? looked : nullptr;
    g_menu.title = titled ? core::MemberTitle(Member(titled), LastName(titled)) : std::string();

    if (page.context == 3) OfferPull(widget, *page.list);
    Officer* about = looked;
    if (member) {
        g_menu.individual = true;
        about = member;
        // A door or a suspect has its own page, told to the member alone.
        const bool contextual = page.context == 3 || (page.context == 2 && !looked);
        if (g_menu.pages.Show(contextual) || !contextual) {
            Array fresh = MemberPage(widget, member, manager);
            Replace(*page.list, fresh);
            g_menu.held = true;
            if (contextual || waiting) page.context = 0;
        } else {
            Mark(*page.list, member);
        }
    } else if (g_menu.pages.Show(page.context == 2 || page.context == 3)) {
        Array team;
        Step("menu page: the team's in place of the context's");
        g_game.buildTeam(widget, &team);
        Replace(*page.list, team);
        g_menu.held = true;
        page.context = 0;
    } else if (page.context == 2 && looked) {
        Array fresh = MemberPage(widget, looked, manager);
        Replace(*page.list, fresh);
        g_menu.individual = g_menu.held = true;
    }
    NamePlaces(*page.list, about, squad);
}

SDK::APlayerCharacter* Player(SDK::UWorld* world);

// The game goes on building the page of a closed menu. That one is left the game's own, and
// what was known about the menu that closed (a member, the page switched to) is forgotten.
bool Closed(void* widget) {
    SDK::APlayerCharacter* player = Player(SDK::UWorld::GetWorld());
    if (!player || player->SwatCommandWidget != widget || player->bIsSwatCommandOpen) return false;
    g_menu = {};
    return true;
}

void __fastcall SetPageDetour(void* widget, Array* list, std::uint8_t context) {
    std::uint8_t shown = context;
    bool ours = false;
    // With an officer's map in place the game may rebuild the page: that one is left as it is,
    // and QueueDetour builds it again afterwards.
    if (Active() && widget && list && !g_queueOwner) {
        // Arranged on a copy, so that a fault leaves the game its own page to show.
        Guarded([&] {
            if (Closed(widget)) return;
            Step("menu page: copy");
            Array copy = Copy(*list);
            Page page{static_cast<Widget*>(widget), &copy, context};
            Arrange(page);
            std::swap(*list, copy);
            shown = page.context;
            ours = true;
            Step("menu page: discard the game's copy");
            Empty(copy);
        });
    }
    if (!ours) {
        g_setPage(widget, list, shown);
        return;
    }
    Shielded([&] {
        Step("menu page: show");
        g_setPage(widget, list, shown);
    });
}

bool g_titled = false;  // a member's name is up where the game shows no heading

// The game collapses the heading over a first page: back to that once it is not a member's.
void Untitle(Widget* widget) {
    if (!g_titled) return;
    if (widget->LastSubCommandPageIndex == 0 && game::IsAlive(widget->CommandDirectoryText)) {
        widget->CommandDirectoryText->SetVisibility(SDK::ESlateVisibility::Collapsed);
    }
    g_titled = false;
}

SDK::FLinearColor Shade(const std::array<float, 3>& colour, float alpha) {
    return {colour[0], colour[1], colour[2], alpha};
}

bool Shaded(const SDK::FLinearColor& now, const std::array<float, 3>& colour) {
    return now.R == colour[0] && now.G == colour[1] && now.B == colour[2];
}

void Tint(SDK::UImage* image, const std::array<float, 3>& colour) {
    if (game::IsAlive(image) && !Shaded(image->ColorAndOpacity, colour)) {
        image->SetColorAndOpacity(Shade(colour, image->ColorAndOpacity.A));
    }
}

void Tint(SDK::UTextWidget* text, const std::array<float, 3>& colour) {
    if (!game::IsAlive(text) || !game::IsAlive(text->txt_Text)) return;
    auto* block = reinterpret_cast<SDK::UTextBlock*>(text->txt_Text);
    SDK::FSlateColor shade = block->ColorAndOpacity;
    if (Shaded(shade.SpecifiedColor, colour)) return;
    shade.SpecifiedColor = Shade(colour, shade.SpecifiedColor.A);
    block->SetColorAndOpacity(shade);
}

// The four parts of a menu line that the game gives a team's colour: border, icon and words.
void PaintEntry(SDK::USwatCommandEntryWidget* entry, const std::array<float, 3>& colour) {
    if (!game::IsAlive(entry)) return;
    SDK::UBorder* border = entry->EntryBorder;
    if (game::IsAlive(border) && border->BrushColor.A > 0 && !Shaded(border->BrushColor, colour)) {  // none on a last line
        border->SetBrushColor(Shade(colour, border->BrushColor.A));
    }
    Tint(entry->ExtendedImage, colour);
    Tint(entry->CommandText, colour);
    Tint(entry->KeybindText, colour);
}

// A menu about one officer is in the colour of orders to one officer throughout. The game
// colours it by the team picked, and white while an officer, suspect or civilian is looked at.
void PaintMenu(Widget* widget) {
    const auto& colour = Cfg().individualColour;
    if (Active() && colour && g_menu.widget.object == widget && g_menu.individual) {
        for (SDK::USwatCommandEntryWidget* entry :
             {widget->SwatCommandEntry_1, widget->SwatCommandEntry_2, widget->SwatCommandEntry_3,
              widget->SwatCommandEntry_4, widget->SwatCommandEntry_5, widget->SwatCommandEntry_6,
              widget->SwatCommandEntry_7, widget->SwatCommandEntry_8, widget->SwatCommandEntry_9,
              widget->SwatCommandEntry_10, widget->Back, widget->PlacePing}) {
            PaintEntry(entry, *colour);
        }
        Tint(widget->DivTop, *colour);
        Tint(widget->DivBottom, *colour);
        Tint(widget->CommandDirectoryText, *colour);
        g_painted = true;
        return;
    }
    if (std::exchange(g_painted, false)) g_game.refresh(widget);  // the game's own colours again
    // The game colours the heading on the pages behind the first only. Over a first page, where it
    // shows none of its own, an officer's name would keep the colour of whatever was last open.
    SDK::UImage* line = widget->DivTop;
    if (Active() && g_menu.widget.object == widget && !g_menu.title.empty() && game::IsAlive(line)) {
        const SDK::FLinearColor& page = line->ColorAndOpacity;
        Tint(widget->CommandDirectoryText, {page.R, page.G, page.B});
    }
}

// The bottom line of the menu is the game's BACK entry, which it hides on a first page.
void Dress(Widget* widget) {
    if (g_menu.widget.object != widget) return;
    SDK::USwatCommandEntryWidget* entry = widget->Back;
    if (!game::IsAlive(entry)) return;
    const char* label = Active() && widget->LastSubCommandPageIndex == 0 ? g_menu.pages.Label() : nullptr;
    if (label) {
        entry->SetVisibility(SDK::ESlateVisibility::HitTestInvisible);
        Show(entry->CommandText, Kept(label));
        g_labelled = true;
    } else if (g_labelled) {
        Show(entry->CommandText, entry->SwatCommand.CommandText);
        g_labelled = false;
    }
    if (Active() && !g_menu.title.empty()) {
        Show(widget->CommandDirectoryText, Kept(g_menu.title));
        if (game::IsAlive(widget->CommandDirectoryText)) {
            widget->CommandDirectoryText->SetVisibility(SDK::ESlateVisibility::HitTestInvisible);
            g_titled = true;
        }
    } else {
        Untitle(widget);
    }
}

void __fastcall TickDetour(void* widget, void* geometry, float seconds) {
    g_tick(widget, geometry, seconds);
    if (g_ready && !g_off && widget) {
        Guarded([&] {
            Step("menu tick");
            Dress(static_cast<Widget*>(widget));
            Step("menu tick: colour");
            PaintMenu(static_cast<Widget*>(widget));
        });
    }
}

struct KeyPress {
    Widget* widget;
    const SDK::FKey* key;
    bool switched;
};

void SwitchPages(KeyPress& press) {
    Widget* widget = press.widget;
    if (g_menu.widget.object != widget || widget->LastSubCommandPageIndex != 0) return;
    // As the game itself recognises BACK.
    const SDK::FName action =
        game::MakeName(Byte(widget, kGamepad) ? L"GamepadCommandWheelCancel" : L"SwatInputKeyBack");
    std::uint64_t packed = 0;
    static_assert(sizeof action == sizeof packed);
    std::memcpy(&packed, &action, sizeof packed);
    SDK::FKey back{};
    g_game.inputKey(widget, &back, packed);
    if (std::memcmp(&back.KeyName, &press.key->KeyName, sizeof back.KeyName) != 0) return;
    press.switched = g_menu.pages.Back();
}

void __fastcall KeyDetour(void* widget, void* key, std::uint8_t pressed) {
    KeyPress press{static_cast<Widget*>(widget), static_cast<const SDK::FKey*>(key), false};
    if (Active() && widget && key) {
        Guarded([&] {
            if (pressed) NewPress("menu key");
            SwitchPages(press);
        });
    }
    if (press.switched) {  // outside the guard: building the page comes back to SetPageDetour
        Shielded([&] {
            Step("switch pages: build");
            g_game.buildPage(widget);
            Step("switch pages: key letters");
            g_game.assignKeys(widget, &AsArray(press.widget->ActiveCommandPage));
            Step("switch pages: refresh");
            g_game.refresh(widget);
        });
    }
    g_key(widget, key, pressed);
}

void Opened(Widget* widget) {
    g_menu = {};
    g_menu.widget.Set(widget);
    if (g_pending.object) {
        g_menu.member = g_pending;
        g_menu.team = widget->ActiveTeamType;
    }
}

void __fastcall OpenDetour(void* widget, std::uint8_t gamepad) {
    if (Active() && widget) {
        Guarded([&] {
            NewPress("menu opens");
            Opened(static_cast<Widget*>(widget));
        });
    }
    g_open(widget, gamepad);
}

// ---------------------------------------------------------------------------------------
// Orders

void Equip(Officer* officer, SDK::ABaseWeapon* weapon) {
    auto* inventory = officer->InventoryComp;
    if (!game::IsAlive(inventory)) return;
    Preference& preference = g_preferred[officer->Index];
    preference.officer.Set(officer);
    preference.weapon.Set(weapon);
    Step("equip: change weapons");
    inventory->EquipItemOfClass(weapon->Class, false);
    Log("Order: %s takes %s", Codename(officer), ReadText(weapon->ItemName).c_str());
}

// Whom a command is for, when it is for one officer.
Officer* Marked(Command* command, const std::vector<Officer*>& squad) {
    if (IsNineBangEntry(command)) return nullptr;
    return AsOfficer(g_game.weakGet(&command->CommandTarget2), squad);
}

struct Order {
    Widget* widget;
    Command* command;
    SDK::USWATManager* manager;
    Officer* officer;
    bool done;    // carried out here
    bool single;  // about one officer: marked for them, or their own
};

void Weigh(Order& order) {
    order.manager = Manager();
    if (!order.manager) return;
    const std::vector<Officer*> squad = Officers(order.manager);
    Command* command = order.command;
    Step("order given: type %d", static_cast<int>(command->CommandType));
    if (static_cast<int>(command->CommandType) == 0 && Subs(command).num == 0) {
        SDK::UObject* item = g_game.weakGet(&command->CommandTarget);
        Officer* officer = AsOfficer(g_game.weakGet(&command->CommandTarget2), squad);
        if (officer && item && game::IsA(item, SDK::ABaseWeapon::StaticClass())) {
            Equip(officer, static_cast<SDK::ABaseWeapon*>(item));
            g_game.close(order.widget);
            order.done = true;
            return;
        }
    }
    if (g_restricting) return;
    order.officer = Marked(command, squad);
    // Unmarked from a member's menu are that officer's own orders, which the game already
    // aims (some need a second officer), and the 9-bang entries, which reach them alone by
    // the menu they came from.
    if (!order.officer && IsNineBangEntry(command) && g_menu.widget.object == order.widget) {
        order.officer = AsOfficer(g_menu.member.Get<Officer>(), squad);
    }
    order.single = order.officer || AsOfficer(g_game.weakGet(&command->CommandTarget), squad);
}

// The on-screen flash of an order to one officer. The game dresses it in a team's colour (white
// from the menu it opens by looking at an officer) as the order is given: painted over here.
void PaintFlash(Widget* widget) {
    const auto& colour = Cfg().individualColour;
    if (!colour) return;
    Step("order given: paint the flash");
    PaintEntry(widget->SwatCommandIssued, *colour);
}

// Whom an order reaches, for what follows from it (officers.h). From a member's menu it is
// theirs, whether or not it is marked.
void Record(const Order& order) {
    Officer* one = order.officer;
    // What a queued order sends ahead of itself is for the officer it waits for, alone.
    const bool marked = one || g_queueOwner;
    if (!one) one = const_cast<Officer*>(g_queueOwner);
    if (!one && g_menu.widget.object == order.widget) one = g_menu.member.Get<Officer>();
    officers::Ordered(order.manager, one, marked, order.widget->ActiveTeamType,
                      static_cast<int>(order.command->CommandType));
}

void RunWaiting(Widget* widget);

std::uint64_t __fastcall IssueDetour(void* widget, Command* command, std::uint8_t queued, std::uint8_t extra) {
    Order order{static_cast<Widget*>(widget), command, nullptr, nullptr, false, false};
    Officer* own = nullptr;  // whose waiting order an Execute or Cancel is about
    bool teams = false;      // the team's Execute: the officers' waiting orders go with it
    if (Active() && widget && command) {
        Guarded([&] {
            NewPress("order given");
            const int type = static_cast<int>(command->CommandType);
            // The stack-up a queued door order sends ahead is carried out a moment later, when
            // the squad of one has been undone: only the mark keeps it to them.
            if (g_queueOwner && !queued && type != kExecute && type != kCancel && !IsNineBangEntry(command) &&
                !g_game.weakGet(&command->CommandTarget2)) {
                Log("Order: sent ahead to %s alone, type %d", Codename(g_queueOwner), type);
                g_game.weakSet(&command->CommandTarget2, g_queueOwner);
            }
            Weigh(order);
            if (!order.done && order.officer && (type == kExecute || type == kCancel)) {
                // From one officer's page, so about their order: with none waiting it would be
                // taken for their team's, and is dropped.
                if (HasWaiting(order.manager, order.officer)) {
                    own = order.officer;
                    Log("Order: %s %s", Codename(own), type == kExecute ? "carries out what waited" : "drops it");
                } else {
                    order.done = true;
                }
                order.officer = nullptr;  // a squad of one is DoCommand's to arrange
            }
            if (!order.done && !own && !queued && order.manager && (!g_restricting || g_queueOwner)) Record(order);
            teams = !order.done && !own && !order.officer && type == kExecute && !g_restricting && !g_queueOwner;
        });
        // After a fault it is not known whom it was for: nobody gets it.
        order.done = order.done || g_off;
    }
    if (order.done) {
        Shielded([&] {
            Step("order given: discard");
            g_game.destroy(command);  // passed by value: the callee's to destroy
        });
        return 0;
    }
    std::uint64_t result = 0;
    if (own) {
        Shielded([&] {
            Step("order given: an officer's waiting one");
            WithQueue(order.manager, own, order.widget, [&] { result = g_issue(widget, command, queued, extra); });
        });
    } else if (!order.officer) {
        result = g_issue(widget, command, queued, extra);
    } else {
        Shielded([&] {
            Only(order.manager, order.officer, order.widget, [&] {
                Step("order given: to one officer");
                result = g_issue(widget, command, queued, extra);
            });
        });
    }
    if (order.single) Shielded([&] { PaintFlash(order.widget); });
    if (teams) RunWaiting(order.widget);
    return result;
}

// The order itself, also when it comes off the queue later.
void WeighCommand(Order& order) {
    order.manager = Manager();
    if (order.manager) order.officer = Marked(order.command, Officers(order.manager));
}

std::uint64_t __fastcall DoCommandDetour(void* widget, Command* command, std::uint8_t fromQueue, std::uint8_t team,
                                         void* context) {
    Order order{static_cast<Widget*>(widget), command, nullptr, nullptr, false, false};
    doorpull::Kind pull = doorpull::Kind::None;
    if (Active() && widget && command) {
        Guarded([&] {
            Step("order carried out: for whom");
            WeighCommand(order);
            if (static_cast<int>(command->CommandType) == kOpenDoor) pull = doorpull::KindOf(ReadText(command->CommandText));
            // A queued order takes them when it is carried out, not when it is given.
            if (fromQueue && order.manager && !g_restricting) {
                Officer* one = order.officer ? order.officer : const_cast<Officer*>(g_queueOwner);
                officers::Ordered(order.manager, one, order.officer != nullptr,
                                  static_cast<SDK::ETeamType>(team), static_cast<int>(command->CommandType));
            }
        });
        if (g_off) {  // as in IssueDetour
            Shielded([&] { g_game.destroy(command); });
            return 0;
        }
    }
    const doorpull::Ordered ordered(pull);
    SDK::FHitResult beyond;  // a Move To through a doorway (officers.h)
    if (widget && command) context = officers::LookThrough(static_cast<int>(command->CommandType), context, beyond);
    std::uint64_t result = 0;
    if (!order.officer) {
        // A team's: the game's own doing, on the game's own data.
        const bool teams = order.manager && !g_restricting;
        if (teams) {
            Log("Orders: team %d's order, type %d, on the game's own data", team, static_cast<int>(command->CommandType));
        }
        result = g_doCommand(widget, command, fromQueue, team, context);
        if (teams) Shielded([&] { Settle(order.manager, team); });
        return result;
    }
    Shielded([&] {
        // Out of the game's way, which would read it as the breach's second officer.
        std::memset(&command->CommandTarget2, 0, sizeof command->CommandTarget2);
        if (g_restricting) {
            result = g_doCommand(widget, command, fromQueue, team, context);
            return;
        }
        Step("order carried out: by one officer");
        const int type = static_cast<int>(command->CommandType);
        if (type != kExecute) {
            Log("Order: %s alone carries out type %d%s", Codename(order.officer), type,
                fromQueue ? ", which waited" : "");
        }
        const auto own = static_cast<std::uint8_t>(order.officer->GetTeam());
        Only(order.manager, order.officer, order.widget,
             [&] { result = g_doCommand(widget, command, fromQueue, own, context); });
    });
    return result;
}

// The officers of the team picked who have an order waiting are each told to Execute theirs, as
// from their own menu.
void RunWaiting(Widget* widget) {
    std::vector<Officer*> waiting;
    Guarded([&] { waiting = Waiters(Manager(), widget->ActiveTeamType); });
    for (Officer* officer : waiting) {
        Shielded([&] {
            Step("execute: an officer's waiting order");
            alignas(Command) std::uint8_t room[sizeof(Command)];
            auto* command = reinterpret_cast<Command*>(room);
            SDK::FText text = MakeText("Execute");
            g_game.makeCommand(command, &text, kExecute, nullptr, 0, 1, 0, 0);
            g_game.weakSet(&command->CommandTarget2, officer);
            IssueDetour(widget, command, 0, 0);  // which destroys it
        });
    }
}

// The execute key. It runs officers' waiting orders as well as the team's; with none of the
// team's own, the key was for theirs, and the game's default order is not given as well.
void __fastcall ExecuteDetour(void* widget) {
    bool theirsOnly = false;
    if (Active() && widget && !g_queueOwner && !g_restricting) {
        auto* menu = static_cast<Widget*>(widget);
        Guarded([&] {
            theirsOnly = !Waiters(Manager(), menu->ActiveTeamType).empty() &&
                         !menu->HasQueuedCommandForTeam(menu->ActiveTeamType);
        });
        RunWaiting(menu);
    }
    if (!theirsOnly) g_execute(widget);
}

// For one officer's menu being built: their team's places show what they are working from.
void ShowTheirs(bool& looking, const Widget* widget) {
    SDK::USWATManager* manager = Manager();
    Officer* member = g_menu.widget.object == widget ? g_menu.member.Get<Officer>() : nullptr;
    if (manager && member) Look(looking, manager, static_cast<std::uint8_t>(member->GetTeam()), member);
}

void BuildInside(void* widget) {
    bool looking = false;
    ++g_building;
    __try {
        if (Active() && widget) Shielded([&] { ShowTheirs(looking, static_cast<Widget*>(widget)); });
        g_build(widget);
    } __finally {
        if (looking) LookAway();
        --g_building;
    }
}

// The builder drops a page under the first as soon as what is looked at is no longer what was
// looked at when it was entered. Its reticle trace passes through people while such a page is
// up, so one entered while looking at an officer was dropped at once. Ours are held.
//
// And while an officer of the team picked has an order waiting, the execute key's order is
// Execute, as it is for a team's: the game's own choice would go to the whole team.
void __fastcall BuildDetour(void* widget) {
    g_spared = false;
    if (Active() && widget) {
        Guarded([&] {
            auto* menu = static_cast<Widget*>(widget);
            if (g_menu.widget.object == widget && g_menu.held && menu->LastSubCommandPageIndex > 0) {
                static_cast<std::uint8_t*>(widget)[kHoldPage] = 1;
            }
        });
    }
    BuildInside(widget);
    // The execute key's order is still the team's Execute, whoever's menu is up.
    const bool teams = std::exchange(g_spared, false);
    if (Active() && widget && !g_queueOwner && (teams || !g_waiting.empty())) {
        Guarded([&] {
            SDK::USWATManager* manager = Manager();
            if (manager && (teams || !Waiters(manager, static_cast<Widget*>(widget)->ActiveTeamType).empty())) {
                manager->CurrentDefaultCommand = static_cast<SDK::ESwatCommand>(kExecute);
            }
        });
    }
}

// The builder picks the team stacked on a door that is looked at, or another when a team is
// gone. A member's menu stays theirs; the team keys still change it.
void __fastcall SetTeamDetour(void* widget, std::uint8_t team) {
    if (g_building && g_menu.widget.object == widget && g_menu.member.object && Active()) return;
    g_setTeam(widget, team);
}

// Whether a team has an order waiting. The builder asks it of the team picked before anything
// else, and told yes makes the page of Execute and Cancel and stops there: it does not see to
// what is looked at, nor keep a page under the first. One officer's menu is not about the team's
// order, so for theirs the answer is no; what they have waiting themselves is Arrange's to show.
std::uint8_t __fastcall HasQueuedDetour(void* widget, std::uint8_t team) {
    const std::uint8_t waiting = g_hasQueued(widget, team);
    if (!waiting || !widget || !g_building || g_queueOwner || !Active()) return waiting;
    bool spare = false;
    Guarded([&] {
        Step("menu build: the team has an order waiting");
        const Officer* member = g_menu.widget.object == widget ? g_menu.member.Get<Officer>() : nullptr;
        SDK::USWATManager* manager = member ? Manager() : nullptr;
        // Some other reason than the queues' to say yes stands.
        spare = manager && static_cast<const Widget*>(widget)->ActiveTeamType == g_menu.team &&
                Holds(reinterpret_cast<const std::uint8_t*>(&manager->QueuedSwatCommandMap));
    });
    if (!spare) return waiting;
    g_spared = true;
    return 0;
}

// The one officer a queued order is about: marked for them, from their menu, or aimed at them.
Officer* Whose(const Widget* widget, Command* command, const std::vector<Officer*>& squad) {
    Officer* officer = Marked(command, squad);
    if (!officer && g_menu.widget.object == widget) officer = AsOfficer(g_menu.member.Get<Officer>(), squad);
    if (!officer) officer = AsOfficer(g_game.weakGet(&command->CommandTarget), squad);
    return officer;
}

// The game's "queue this order". One officer's goes into their own map, and what it sends
// ahead of itself (a door order has them stack up) goes to them alone.
void __fastcall QueueDetour(void* widget, Command* command) {
    Officer* officer = nullptr;
    SDK::USWATManager* manager = nullptr;
    int type = 0;
    bool theirPage = false;  // Execute or Cancel on one officer's page
    if (Active() && widget && command && !g_restricting && !g_queueOwner) {
        Guarded([&] {
            NewPress("order queued");
            manager = Manager();
            if (!manager) return;
            type = static_cast<int>(command->CommandType);
            if (type == kExecute || type == kCancel) {
                theirPage = Marked(command, Officers(manager)) != nullptr;
            } else {
                officer = Whose(static_cast<Widget*>(widget), command, Officers(manager));
            }
        });
    }
    if (theirPage) {  // done at once, queue key or not: the game would queue a Cancel itself
        IssueDetour(widget, command, 0, 0);
        return;
    }
    if (!officer) {
        g_queue(widget, command);
        return;
    }
    auto* menu = static_cast<Widget*>(widget);
    Shielded([&] {
        Step("order queued: for one officer");
        WithQueue(manager, officer, menu, [&] {
            Only(manager, officer, menu, [&] { g_queue(widget, command); });
        });
        if (HasWaiting(manager, officer)) Log("Order: %s has one waiting, type %d", Codename(officer), type);
        PaintFlash(menu);
    });
    // The game rebuilt its page from within, on the officer's map: again, on the teams'.
    Shielded([&] {
        Step("order queued: the page again");
        g_game.buildPage(widget);
        g_game.assignKeys(widget, &AsArray(menu->ActiveCommandPage));
        g_game.refresh(widget);
    });
}

// The squad display asks what each officer has waiting.
std::uint8_t __fastcall QueuedForDetour(const void* manager, std::uint8_t position) {
    std::uint8_t type = 0;
    if (Active() && manager && manager == g_waitingOn && !g_queueOwner) {
        Guarded([&] {
            for (const auto& [index, waiting] : g_waiting) {
                Officer* officer = waiting.officer.Get<Officer>();
                if (officer && !officer->IsDeadOrUnconscious() &&
                    static_cast<std::uint8_t>(officer->SquadPosition) == position && Holds(waiting.map.data())) {
                    type = WaitingType(waiting.map.data());
                }
            }
        });
    }
    return type ? type : g_queuedFor(manager, position);
}

// The team keys pick a team; here they open its menu too.
template <int Which>
void __fastcall SelectDetour(void* player) {
    g_menu.member = {};  // before the game rebuilds an open menu for the team
    g_menu.title.clear();
    g_select[Which](player);
    if (!Active() || !player) return;
    Shielded([&] {
        if (static_cast<SDK::APlayerCharacter*>(player)->bIsSwatCommandOpen) return;
        NewPress("team key: open the menu");
        g_game.openCommand(player);
    });
}

// ---------------------------------------------------------------------------------------
// The weapon an officer was told to use: what they draw whenever they would draw a rifle
// or their weapon of choice.

struct Draw {
    const std::uint8_t* activity;
    SDK::ABaseItem* item;
};

void Pick(Draw& draw) {
    auto* character = *reinterpret_cast<SDK::UObject* const*>(draw.activity + kActivityCharacter);
    if (!game::IsAlive(character)) return;
    const auto it = g_preferred.find(character->Index);
    if (it == g_preferred.end() || it->second.officer.Get<Officer>() != character) return;
    auto* weapon = it->second.weapon.Get<SDK::ABaseWeapon>();
    if (!weapon) return;
    // With a shield out the game leaves the rifle slung; drawing it would put the shield away.
    SDK::ABaseItem* held = static_cast<Officer*>(character)->GetEquippedItem();
    if (game::IsAlive(held) && game::IsA(held, SDK::ABallisticsShield::StaticClass())) return;
    const std::vector<SDK::ABaseWeapon*> carried = Weapons(static_cast<Officer*>(character));
    if (std::find(carried.begin(), carried.end(), weapon) == carried.end()) return;
    if (game::IsA(weapon, SDK::ABaseMagazineWeapon::StaticClass()) &&
        !static_cast<SDK::ABaseMagazineWeapon*>(weapon)->HasAnyAmmo()) {
        return;
    }
    draw.item = weapon;
}

void Prefer(Draw& draw) {
    Guarded([&] {
        Step("weapon draw: which");
        Pick(draw);
    });
}

bool DrawChosen(void* activity, SDK::ABaseItem* item) {
    return Shielded([&] {
        Step("weapon draw: the chosen one");
        g_game.equipSpecific(activity, item);
    });
}

std::uint64_t __fastcall EquipWeaponDetour(void* activity) {
    Draw draw{static_cast<const std::uint8_t*>(activity), nullptr};
    if (Active() && activity && !g_preferred.empty()) Prefer(draw);
    if (draw.item && DrawChosen(activity, draw.item)) return 0;
    return g_equipWeapon(activity);
}

std::uint64_t __fastcall EquipItemDetour(void* activity, std::uint8_t category) {
    Draw draw{static_cast<const std::uint8_t*>(activity), nullptr};
    const bool primary = category == static_cast<std::uint8_t>(SDK::EItemCategory::IC_Primary);
    if (primary && Active() && activity && !g_preferred.empty()) Prefer(draw);
    if (draw.item && DrawChosen(activity, draw.item)) return 0;
    return g_equipItem(activity, category);
}

// ---------------------------------------------------------------------------------------
// Keys

SDK::APlayerCharacter* Player(SDK::UWorld* world) {
    auto* pawn = world ? SDK::UGameplayStatics::GetPlayerPawn(world, 0) : nullptr;
    return game::IsAlive(pawn) && game::IsA(pawn, SDK::APlayerCharacter::StaticClass())
               ? static_cast<SDK::APlayerCharacter*>(pawn)
               : nullptr;
}

struct MemberPress {
    SDK::UWorld* world;
    int member;  // 0 (Alpha) to 3
    bool shown;
};

void CloseShielded(void* widget) {
    Shielded([&] {
        Step("close the menu");
        g_game.close(widget);
    });
}

void OpenMember(MemberPress& press) {
    NewPress("member key");
    SDK::APlayerCharacter* player = Player(press.world);
    if (!player || !game::IsAlive(player->SwatCommandWidget)) return;
    Officer* officer = nullptr;
    for (Officer* one : Officers(Manager())) {
        if (Member(one) == press.member) officer = one;
    }
    const char* codename = core::MemberName(press.member);
    if (!officer) {
        Log("Orders: no %s to command", codename ? codename : "such member");
        return;
    }
    if (player->bIsSwatCommandOpen) {
        if (g_menu.widget.object == player->SwatCommandWidget && g_menu.member.object == officer) {
            press.shown = true;
            return;
        }
        CloseShielded(player->SwatCommandWidget);
    }
    g_pending.Set(officer);
    Step("member key: open %s's menu", codename);
    g_game.openCommand(player);
    g_pending = {};
    press.shown = player->bIsSwatCommandOpen;
    if (press.shown && Cfg().codenameVoice) {
        Step("member key: say the codename");
        voice::SayCodename(player, press.member);
    }
}

// OpenMember as AsTheGame takes it.
void OpenMemberShielded(void* context) {
    Shielded([&] { OpenMember(*static_cast<MemberPress*>(context)); });
}

// [Debug] Trace: which of these keys reach the player's controller, and whether the game
// still has the keyboard. Tells a key that did nothing apart from one that never arrived.
void WatchInput(SDK::UWorld* world) {
    static const wchar_t* const kKeys[] = {L"F5",   L"F6",  L"F7",    L"F8",   L"F9",   L"F10", L"F11",
                                           L"One",  L"Two", L"Three", L"Four", L"Five", L"Six", L"Seven",
                                           L"Eight", L"Nine", L"Tab", L"Insert", L"MiddleMouseButton"};
    static SDK::FName names[std::size(kKeys)];
    static bool named = false, down[std::size(kKeys)] = {};
    static int was = -1;
    SDK::APlayerController* controller = SDK::UGameplayStatics::GetPlayerController(world, 0);
    if (!game::IsAlive(controller)) return;
    if (!named) {
        for (std::size_t i = 0; i < std::size(kKeys); ++i) names[i] = game::MakeName(kKeys[i]);
        named = true;
    }
    for (std::size_t i = 0; i < std::size(kKeys); ++i) {
        SDK::FKey key{};
        key.KeyName = names[i];
        const bool now = controller->IsInputKeyDown(key);
        if (now && !down[i]) Log("Input: the game has %ls down", kKeys[i]);
        down[i] = now;
    }
    SDK::APlayerCharacter* player = Player(world);
    const bool focus = GetFocus() != nullptr;  // a window of this thread has the keyboard
    const bool cursor = controller->bShowMouseCursor;
    const bool blocked = player && Byte(player, kInputBlocked) != 0;
    const int state = (focus ? 1 : 0) | (cursor ? 2 : 0) | (blocked ? 4 : 0);
    if (state != was) Log("Input: keyboard focus %d, mouse cursor %d, order keys blocked %d", focus, cursor, blocked);
    was = state;
}

// The game toggles fullscreen on F11: not while F11 opens a member's menu.
void HoldF11(bool hold) {
    static bool held = false, original = false;
    auto* settings = SDK::UInputSettings::GetDefaultObj();
    if (!settings || hold == held) return;
    if (hold) {
        original = settings->bF11TogglesFullscreen;
        settings->bF11TogglesFullscreen = false;
    } else {
        settings->bF11TogglesFullscreen = original;
    }
    held = hold;
}

// A console a modding tool has switched on would open on a member key (UE4SS binds F10 to it,
// and the game's own list has F11) and take the keyboard with it. While the keys are ours they
// are off that list, looked at every frame as such a tool may write it again.
void HoldConsoleKeys(const std::vector<int>& members, bool hold) {
    static std::vector<std::pair<int, SDK::FName>> taken;
    static std::array<SDK::FName, 12> functionKeys;
    static bool named = false;
    auto* settings = SDK::UInputSettings::GetDefaultObj();
    if (!settings) return;
    if (!hold) {
        for (const auto& [at, name] : taken) {
            if (at < settings->ConsoleKeys.Num() && settings->ConsoleKeys[at].KeyName.IsNone()) {
                settings->ConsoleKeys[at].KeyName = name;
            }
        }
        taken.clear();
        return;
    }
    if (!named) {
        for (std::size_t i = 0; i < functionKeys.size(); ++i) {
            functionKeys[i] = game::MakeName((L"F" + std::to_wstring(i + 1)).c_str());
        }
        named = true;
    }
    for (int at = 0; at < settings->ConsoleKeys.Num(); ++at) {
        SDK::FKey& key = settings->ConsoleKeys[at];
        for (const int member : members) {
            if (member < VK_F1 || member > VK_F12 || !(key.KeyName == functionKeys[member - VK_F1])) continue;
            taken.emplace_back(at, key.KeyName);
            key.KeyName = SDK::FName();
            break;
        }
    }
}

// ---------------------------------------------------------------------------------------
// The keys that open a member's menu
//
// Four entries among the game's action mappings, so that its controls screen shows,
// changes and saves them like any other key. NeoAI.ini's [Orders] keys are only what each
// starts out as.

constexpr int kMaxKeys = 4;  // per member: the screen offers two, Input.ini may hold more

struct MenuAction {
    const wchar_t* action;
    const char* title;
    const char* says;
};

constexpr MenuAction kMenuActions[4] = {
    {L"NeoAI_MenuAlpha", "Alpha Command Menu", "Open the command menu for Alpha alone"},
    {L"NeoAI_MenuBravo", "Bravo Command Menu", "Open the command menu for Bravo alone"},
    {L"NeoAI_MenuCharlie", "Charlie Command Menu", "Open the command menu for Charlie alone"},
    {L"NeoAI_MenuDelta", "Delta Command Menu", "Open the command menu for Delta alone"}};

const SDK::FName& ActionName(int member) {
    static const std::array<SDK::FName, 4> names = {
        game::MakeName(kMenuActions[0].action), game::MakeName(kMenuActions[1].action),
        game::MakeName(kMenuActions[2].action), game::MakeName(kMenuActions[3].action)};
    return names[member];
}

// Gives an action the game has no word of its default. An unbound one stays unbound: the
// game keeps it, with the key "None".
void DefaultKeys() {
    auto* settings = SDK::UInputSettings::GetDefaultObj();
    if (!settings) return;
    for (int member = 0; member < 4; ++member) {
        bool listed = false;
        for (const SDK::FInputActionKeyMapping& mapping : settings->ActionMappings) {
            listed = listed || mapping.ActionName == ActionName(member);
        }
        if (listed) continue;
        const std::string key = core::GameKeyName(Cfg().memberKeys[member]);
        SDK::FInputActionKeyMapping mapping{};
        mapping.ActionName = ActionName(member);
        mapping.Key.KeyName = game::MakeName(key.empty() ? L"None" : Wide(key).c_str());
        settings->AddActionMapping(mapping, false);
        Log("Orders: %s is bound to %s, as NeoAI.ini has it", kMenuActions[member].title,
            key.empty() ? "nothing" : key.c_str());
    }
}

// The virtual-key codes that open `member`'s menu now; returns how many.
int BoundKeys(int member, std::array<int, kMaxKeys>& out) {
    int count = 0;
    auto* settings = SDK::UInputSettings::GetDefaultObj();
    if (!settings) return 0;
    for (const SDK::FInputActionKeyMapping& mapping : settings->ActionMappings) {
        if (count == kMaxKeys || !(mapping.ActionName == ActionName(member))) continue;
        const int code = core::GameKeyCode(mapping.Key.KeyName.ToString());
        if (code) out[count++] = code;
    }
    return count;
}

// A screen of the game's is up, one where a key may be being bound among them.
bool InAScreen(SDK::UWorld* world) {
    if (SDK::UGameplayStatics::IsGamePaused(world)) return true;
    SDK::APlayerController* controller = SDK::UGameplayStatics::GetPlayerController(world, 0);
    SDK::APlayerCharacter* player = Player(world);
    return game::IsAlive(controller) && controller->bShowMouseCursor && !(player && player->bIsSwatCommandOpen);
}

// The controls screen lists the bindings of its arrays: the four go among the team keys.
void ListKeys(SDK::UW_Options_Controls_UE5_C* screen) {
    static_assert(sizeof(SDK::FKeyBinding) == 0x48);
    DefaultKeys();
    Array& list = AsArray(screen->TeamworkControls);
    int at = list.num;
    for (int i = 0; i < list.num; ++i) {
        const auto& entry = reinterpret_cast<const SDK::FKeyBinding*>(list.data)[i];
        if (entry.BindingName == ActionName(0)) return;  // already listed
        if (neoai::names::Starts(entry.BindingName.ToString(), "SelectElement")) at = i + 1;
    }
    constexpr std::size_t kEach = sizeof(SDK::FKeyBinding);
    auto* grown = static_cast<std::uint8_t*>(g_game.realloc(list.data, (list.num + 4) * kEach, 0));
    if (!grown) return;
    list.data = grown;
    std::memmove(grown + (at + 4) * kEach, grown + at * kEach, (list.num - at) * kEach);
    std::memset(grown + at * kEach, 0, 4 * kEach);
    for (int member = 0; member < 4; ++member) {
        auto& entry = reinterpret_cast<SDK::FKeyBinding*>(grown)[at + member];
        entry.Enabled = true;
        entry.BindingName = ActionName(member);
        // The entry owns these two from here on: the screen's end frees them.
        const SDK::FText title = MakeText(kMenuActions[member].title), says = MakeText(kMenuActions[member].says);
        std::memcpy(&entry.FriendlyName, &title, sizeof title);
        std::memcpy(&entry.Description, &says, sizeof says);
        entry.AxisScale = 1.0f;
        entry.InputKeyCategory = SDK::EInputKeyCategoryV2::KE_Shared;
    }
    list.num += 4;
    list.max = list.num;
    Log("Orders: the four member keys are listed on the controls screen");
}

// ---------------------------------------------------------------------------------------
// The squad list at the bottom right: each officer's codename before their name

std::vector<SDK::USwatCommandStatusWidget*> StatusRows(SDK::UWorld* world) {
    std::vector<SDK::USwatCommandStatusWidget*> out;  // four to a list, Alpha first
    SDK::APlayerCharacter* player = Player(world);
    if (!player) return out;
    auto* hud = reinterpret_cast<SDK::UW_HumanCharacter_HUD_V2_C*>(player->HumanCharacterWidget_V2);
    if (!game::IsAlive(hud) || !neoai::names::Is(game::ClassName(hud), "W_HumanCharacter_HUD_V2_C")) return out;
    for (SDK::UW_SWATTeamStatus_V2_C* list : {hud->SWATTeamStatus_V2, hud->SWATTeamStatus_V2_Gamepad}) {
        if (!game::IsAlive(list)) continue;
        for (SDK::USwatCommandStatusWidget* row :
             {list->SWAT_Alpha_Status, list->SWAT_Beta_Status, list->SWAT_Charlie_Status, list->SWAT_Delta_Status}) {
            out.push_back(game::IsAlive(row) ? row : nullptr);
        }
    }
    return out;
}

void MoveDown(SDK::UWidget* widget, double by) {
    if (std::abs(widget->RenderTransform.Translation.Y - by) < 0.5) return;
    widget->SetRenderTranslation(SDK::FVector2D{0, by});
}

// The list is two boxes of two rows, one over the other: the game's first two positions on
// top, which are blue's. With `redOnTop` the two change places, so that it reads Alpha to
// Delta. Only where they are drawn moves; the game's widgets stay as it made them.
void OrderTeams(SDK::USwatCommandStatusWidget* first, SDK::USwatCommandStatusWidget* third, bool redOnTop) {
    if (!first || !third) return;
    SDK::UPanelWidget* upper = first->GetParent();
    SDK::UPanelWidget* lower = third->GetParent();
    if (!game::IsAlive(upper) || !game::IsAlive(lower) || upper == lower) return;
    double up = 0, down = 0;
    if (redOnTop && game::IsAlive(lower->Slot) && game::IsA(lower->Slot, SDK::UVerticalBoxSlot::StaticClass())) {
        const double gap = static_cast<SDK::UVerticalBoxSlot*>(lower->Slot)->Padding.top;
        const double above = SDK::USlateBlueprintLibrary::GetLocalSize(upper->GetCachedGeometry()).Y;
        const double below = SDK::USlateBlueprintLibrary::GetLocalSize(lower->GetCachedGeometry()).Y;
        if (above > 0 && below > 0) {  // nothing to measure until it has been drawn
            up = -(above + gap);
            down = below + gap;
        }
    }
    MoveDown(upper, down);
    MoveDown(lower, up);
}

// The game writes a name once and may write it again at any time, so this looks often.
void NameSquadList(SDK::UWorld* world, bool wanted) {
    const std::vector<SDK::USwatCommandStatusWidget*> rows = StatusRows(world);
    // A row is known by the name in it: the dead stay on the list, and the game's positions
    // move when somebody falls.
    std::vector<std::pair<std::string, int>> names;
    for (const Ref& one : g_named) {
        const Officer* officer = one.Get<Officer>();
        if (officer) names.emplace_back(LastName(officer), Member(officer));
    }
    std::vector<int> member(rows.size(), -1);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (!rows[i]) continue;
        const std::string shown = Shown(rows[i]->SwatName_Text);
        const std::string bare = core::WithCodename(shown, -1);  // in capitals on the list
        for (const auto& [name, theirs] : names) {
            if (neoai::names::Is(name, bare)) member[i] = theirs;
        }
        const std::string named = core::WithCodename(shown, wanted ? member[i] : -1);
        if (named == shown) continue;
        Show(rows[i]->SwatName_Text, Kept(named));
        static int said = 0;
        if (said < 40 && ++said) Log("Orders: the squad list says %s", named.c_str());
    }
    for (std::size_t list = 0; list + 3 < rows.size(); list += 4) {
        const int first = member[list], third = member[list + 2];
        OrderTeams(rows[list], rows[list + 2], wanted && first >= 0 && third >= 0 && third < first);
    }
}

// After a fault: takes what is ours off the screen, from a quiet place.
void Tidy(SDK::UWorld* world) {
    g_tidy = false;
    const bool labelled = g_labelled;
    g_labelled = false;
    g_menu = {};
    g_pending = {};
    Shielded([&] {
        Step("after the fault: the menu");
        SDK::APlayerCharacter* player = Player(world);
        if (!player || !game::IsAlive(player->SwatCommandWidget)) return;
        SDK::USwatCommandEntryWidget* bottom = player->SwatCommandWidget->Back;
        if (labelled && game::IsAlive(bottom)) Show(bottom->CommandText, bottom->SwatCommand.CommandText);
        Untitle(player->SwatCommandWidget);
        if (player->bIsSwatCommandOpen) AsTheGame(&CloseShielded, player->SwatCommandWidget);
    });
}

template <class Fn>
bool Find(Fn& out, std::uintptr_t rva, const char* bytes, const char* what) {
    out = reinterpret_cast<Fn>(Code(rva, bytes, what));
    return out != nullptr;
}

template <class Fn>
bool Detour(std::uintptr_t rva, const char* bytes, void* detour, Fn& original, const char* what) {
    return Hook(rva, bytes, detour, reinterpret_cast<void**>(&original), what);
}

}  // namespace

void InstallHooks() {
    Functions& f = g_game;
    // Non-short-circuit: every mismatch is logged.
    const bool found =
        Find(f.buildPage, 0x4CE95E0, "48 89 4C 24 08 55 56 48 8D AC 24 38 FA FF FF 48 81 EC C8 06 00 00",
             "the command menu's builder") &
        Find(f.buildTeam, 0x4CB51D0, "40 55 53 41 54 41 55 48 8D AC 24 A8 F2 FF FF 48 81 EC 58 0E 00 00",
             "the team page") &
        Find(f.buildMember, 0x4CBAAB0, "40 55 56 41 55 41 56 41 57 48 8D AC 24 50 E8 FF FF B8 B0 18 00 00",
             "the character page") &
        Find(f.assignKeys, 0x4CE0E80, "40 55 53 56 57 41 56 48 8B EC 48 81 EC 80 00 00 00 4C 89 64 24 78",
             "the menu's key assignment") &
        Find(f.refresh, 0x4CD9980,
             "40 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 A8 48 81 EC 58 01 00 00 48 8B 81 A8 07 00 00",
             "the menu's refresh") &
        Find(f.openCommand, 0x4B82C20, "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 84 C0 74 2F 80 BB D9 30 00 00 00",
             "the command menu key") &
        Find(f.close, 0x4CC1680, "48 89 5C 24 08 57 48 83 EC 40 48 8B D9 C6 81 B1 08 00 00 00",
             "the menu's close") &
        Find(f.inputKey, 0x4CCBAD0, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 49 8B D8 48 8B FA",
             "the menu's key lookup") &
        Find(f.makeCommand, 0x4CB3380,
             "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 20 48 8B 05 "
             "?? ?? ?? ?? 4D 8B F1",
             "the command constructor") &
        Find(f.makeMenu, 0x4CB34B0,
             "41 56 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 4C 8B F1 48 89 5C 24 50 48 89 6C 24 58 49 8B E9",
             "the submenu constructor") &
        Find(f.copy, 0x4769920, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B 02 48 8B F1",
             "the command copy") &
        Find(f.destroy, 0x476A400, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 8B 79 58 48 8B F1 48 8B 59 50",
             "the command destructor") &
        Find(f.grow, 0xBD0590, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 48 63 59 08 8B F2 48 8B F9 3B DA",
             "the command array's growth") &
        Find(f.free, 0xB7C9D0, "48 85 C9 74 2E 53 48 83 EC 20 48 8B D9 48 8B 0D", "FMemory::Free") &
        Find(f.destroyText, 0xB6C350, "40 53 48 83 EC 20 48 8B 59 08 48 85 DB 74 38", "the text destructor") &
        Find(f.weakSet, 0xE6EE90, "40 53 48 83 EC 20 48 8B D9 48 85 D2 74 1A 8B 52 0C 89 11",
             "the weak pointer assignment") &
        // Not 2EEE940 (FActorInstanceHandle::FetchActor), which reads on past the pointer.
        Find(f.weakGet, 0xE77DF0,
             "44 8B 49 04 45 85 C9 74 44 8B 01 85 C0 78 3E 3B 05 ?? ?? ?? ?? 7D 36 8B C8 0F B7 C0",
             "the weak pointer read") &
        Find(f.equipSpecific, 0x4CFFC00, "48 89 5C 24 08 57 48 83 EC 30 48 8B D9 48 8B FA 48 8B 89 08 02 00 00",
             "the activity's equip") &
        Find(f.characterName, 0x4B186E0, "40 53 48 83 EC 30 48 8B DA 48 8B 91 A8 29 00 00 48 85 D2 74 18",
             "the character's name") &
        Find(f.realloc, 0xB8B370, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F1 41 8B D8 48 8B 0D",
             "FMemory::Realloc");
    if (!found) {
        Log("The SWAT order menus stay the game's");
        return;
    }

    g_keyAt = Code(0x4CD1000, "44 88 44 24 18 48 89 54 24 10 55 57 41 54 41 55 41 57 48 8D AC 24 70 FF FF FF",
                   "the menu's key handler");
    constexpr const char* kSelect[3] = {
        "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8B 8B 70 1D 00 00 48 85 C9 74 0C B2 01",
        "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8B 8B 70 1D 00 00 48 85 C9 74 0C B2 02",
        "40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8B 8B 70 1D 00 00 48 85 C9 74 0C B2 05"};
    constexpr std::uintptr_t kSelectRva[3] = {0x4B746B0, 0x4B74650, 0x4B74680};
    for (int i = 0; i < 3; ++i) g_selectAt[i] = Code(kSelectRva[i], kSelect[i], "a team key");

    const bool hooked =
        Detour(0x4CDF510, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 80 B9 B1 08 00 00 00",
               reinterpret_cast<void*>(&SetPageDetour), g_setPage, "the menu's page") &&
        Detour(0x4CD8FE0, "40 53 56 57 48 81 EC C0 00 00 00 0F 29 B4 24 A0 00 00 00 33 DB",
               reinterpret_cast<void*>(&TickDetour), g_tick, "the menu's tick") &&
        g_keyAt && Detour(0x4CD1000, "44 88 44 24 18 48 89 54 24 10", reinterpret_cast<void*>(&KeyDetour), g_key,
                          "the menu's keys") &&
        Detour(0x4CDAF50, "4C 8B DC 55 53 56 57 41 55 41 56 49 8D AB 28 FD FF FF 48 81 EC A8 03 00 00",
               reinterpret_cast<void*>(&OpenDetour), g_open, "the menu's opening") &&
        Detour(0x4CC81B0, "48 8B C4 48 89 58 20 55 56 57 41 54 41 55 41 56 41 57 48 8D A8 78 FD FF FF",
               reinterpret_cast<void*>(&IssueDetour), g_issue, "the order given") &&
        Detour(0x4CC3820, "48 8B C4 48 89 58 18 44 88 48 20 48 89 50 10 48 89 48 08",
               reinterpret_cast<void*>(&DoCommandDetour), g_doCommand, "DoCommand");
    if (!hooked) {
        Log("The SWAT order menus stay the game's");
        return;
    }
    g_ready = true;

    // Without these an officer's queued order takes their team's place, as in the game.
    if (Find(g_game.buildQueued, 0x4CBA830, "40 53 56 57 48 81 EC E0 00 00 00 48 8B F2 48 8B F9",
             "the Execute and Cancel page") &&
        Detour(0x4CDCCA0, "40 55 56 41 56 41 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 68 05 00 00",
               reinterpret_cast<void*>(&QueueDetour), g_queue, "the order queued")) {
        if (!Detour(0x4DFFB30, "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55 41 56 41 57 48 8D 6C 24 B9",
                    reinterpret_cast<void*>(&QueuedForDetour), g_queuedFor, "what an officer has waiting")) {
            Log("The squad display does not show an officer's own waiting order");
        }
        if (!Detour(0x4CD2D30, "40 55 53 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC 80 07 00 00",
                    reinterpret_cast<void*>(&ExecuteDetour), g_execute, "the execute key's order")) {
            Log("The execute key does not run an officer's waiting order: their own menu does");
        }
        if (!Detour(0x4CE95E0, "48 89 4C 24 08 55 56 48 8D AC 24 38 FA FF FF 48 81 EC C8 06 00 00",
                    reinterpret_cast<void*>(&BuildDetour), g_build, "the menu's builder")) {
            Log("A submenu entered while looking at an officer may drop back, as in the game");
        } else if (!Detour(0x4CDF5A0, "48 89 5C 24 18 56 48 83 EC 20 0F B6 81 ?? ?? ?? ??",
                           reinterpret_cast<void*>(&SetTeamDetour), g_setTeam, "the menu's team")) {
            Log("An officer's menu may turn into a team's at a door, as in the game");
        } else if (!Detour(0x4CCFE30, "88 54 24 10 55 41 56 48 8D 6C 24 B1 48 81 EC A8 00 00 00",
                           reinterpret_cast<void*>(&HasQueuedDetour), g_hasQueued, "whether a team has an order waiting")) {
            Log("An officer's menu keeps to its first page while their team has an order waiting");
        }
    } else {
        Log("An officer's queued order takes their team's place, as in the game");
    }

    // Without these the menus still work.
    const bool keys = g_selectAt[0] && g_selectAt[1] && g_selectAt[2] &&
                      Detour(kSelectRva[0], kSelect[0], reinterpret_cast<void*>(&SelectDetour<0>), g_select[0],
                             "the red team key") &&
                      Detour(kSelectRva[1], kSelect[1], reinterpret_cast<void*>(&SelectDetour<1>), g_select[1],
                             "the blue team key") &&
                      Detour(kSelectRva[2], kSelect[2], reinterpret_cast<void*>(&SelectDetour<2>), g_select[2],
                             "the gold team key");
    if (!keys) Log("The team keys only pick the team, as in the game");
    const bool weapons =
        Detour(0x4CFFC70, "40 53 48 83 EC 20 48 8B D9 48 8B 89 08 02 00 00 E8",
               reinterpret_cast<void*>(&EquipWeaponDetour), g_equipWeapon, "the activity's weapon draw") &&
        Detour(0x4CFFA80, "48 89 5C 24 10 57 48 83 EC 20 48 8B D9 0F B6 FA 48 8B 89 08 02 00 00",
               reinterpret_cast<void*>(&EquipItemDetour), g_equipItem, "the activity's item draw");
    if (!weapons) Log("A weapon picked with Equip may be put away again by the AI");
}

bool Hooked() {
    return g_ready;
}

bool Failed() {
    return g_off;
}

bool Swallows(const SDK::UObject* character, const std::string& line) {
    if (!Active() || !Cfg().codenameVoice || !core::NamesTeam(line)) return false;
    bool swallow = false;
    Shielded([&] {
        SDK::APlayerCharacter* player = Player(SDK::UWorld::GetWorld());
        if (!player || player != character) return;
        // While a member's menu opens, or is up: their codename is said instead.
        swallow = (g_pending.object || (g_menu.member.object && player->bIsSwatCommandOpen)) && voice::Ready();
        if (swallow) Log("Orders: not said, one officer is addressed: %s", line.c_str());
    });
    return swallow;
}

void BeforeControlsScreen(SDK::UObject* screen) {
    if (!g_ready || g_off || !Cfg().orders || !g_game.realloc) return;
    // Called from the event hook, which already holds the guard: Guarded would refuse to run.
    Shielded([&] {
        Step("controls screen");
        ListKeys(static_cast<SDK::UW_Options_Controls_UE5_C*>(screen));
    });
}

void FaultNext() {
    g_faultNext = true;
}

void AsOne(SDK::USWATManager* manager, SDK::ASWATCharacter* officer, void (*body)(void*), void* context) {
    std::uint8_t team = 0;
    Shielded([&] { team = OriginOf(manager, officer).team; });
    WithOnly(manager, officer, nullptr, team, body, context);
}

void FollowUp(SDK::USWATManager* manager, SDK::ASWATCharacter* owner, SDK::ASWATCharacter* const* told, int count,
              void (*body)(void*), void* context) {
    if (!g_ready || !game::IsAlive(owner)) {
        body(context);
        return;
    }
    bool separate = false;
    std::uint8_t team = 0;
    Shielded([&] {
        const Origin origin = OriginOf(manager, owner);
        team = origin.team;
        separate = Separate(manager, owner, told, count, origin);
    });
    if (!separate) {
        body(context);
        Shielded([&] { Settle(manager, team); });
        return;
    }
    // With nobody named it goes to whom the game would send it, and the order's lists stay whole.
    WithOrder(manager, team, told ? told : &owner, told ? count : 1, !told, body, context);
}

void Frame(SDK::UWorld* world, bool live) {
    static bool down[4][kMaxKeys] = {};
    static ULONGLONG named = 0;
    std::vector<int> keys;  // every key that opens a menu
    if (g_ready && !g_off) {
        // Before anything asks for one: the names are given while the squad is whole.
        Shielded([&] {
            Step("codenames");
            TakeCodenames(Officers(Manager()));
            Keeping(Manager());
        });
        Shielded([&] {
            Step("member keys");
            DefaultKeys();
            for (int member = 0; member < 4; ++member) {
                std::array<int, kMaxKeys> bound{};
                const int count = BoundKeys(member, bound);
                for (int k = 0; k < count; ++k) {
                    keys.push_back(bound[k]);
                    if (director::KeyPressed(bound[k], down[member][k]) && live && Active() && !InAScreen(world)) {
                        MemberPress press{world, member, false};
                        AsTheGame(&OpenMemberShielded, &press);
                    }
                }
            }
        });
    }
    if (g_ready && !g_off && live && GetTickCount64() - named >= 100) {
        named = GetTickCount64();
        Shielded([&] {
            Step("squad list");
            NameSquadList(world, Active());
        });
    }
    const bool f11 = std::find(keys.begin(), keys.end(), VK_F11) != keys.end();
    if (g_ready) HoldF11(f11 && live && Active());
    if (g_ready) HoldConsoleKeys(keys, live && Active());
    if (g_ready && live && Cfg().trace) Shielded([&] { WatchInput(world); });
    if (g_tidy) Tidy(world);
}

// ---------------------------------------------------------------------------------------
// The test stage

std::vector<std::string> Squad(SDK::UWorld*) {
    std::vector<std::string> out;
    if (!g_ready) return out;
    Shielded([&] {
    Step("stage: squad");
    for (Officer* officer : Officers(Manager())) {
        std::string weapons;
        for (SDK::ABaseWeapon* weapon : Weapons(officer)) {
            weapons += (weapons.empty() ? "" : "|") + ReadText(weapon->ItemName);
        }
        Stacked stacked;
        const bool queued = StackOf(officer, stacked);
        auto* held = officer->GetEquippedWeapon();
        SDK::ASWATController* controller = Controller(officer);
        SDK::UBaseActivity* activity = controller ? controller->CurrentActivity : nullptr;
        const neoai::Vec3 at = game::Location(officer);
        int line_ = 0;
        const std::uint8_t* order = nullptr;
        const bool fallenIn = FallenIn(officer, line_, order);
        // The names may hold spaces: last, in this order.
        char line[640];
        snprintf(line, sizeof line,
                 "name=%s codename=%s team=%d area=%d place=%d line=%d activity=%s pos=%.0f,%.0f,%.0f look=%.0f "
                 "last=%s held=%s weapons=%s",
                 game::Name(officer).c_str(), Codename(officer), static_cast<int>(officer->GetTeam()),
                 queued ? stacked.area : 0, queued ? static_cast<int>(stacked.spot->StackUpPosition) : -1,
                 fallenIn ? line_ : -1,
                 game::IsAlive(activity) ? game::ClassName(activity).c_str() : "none", at.x, at.y, at.z,
                 controller ? controller->GetControlRotation().Yaw : 0.0, LastName(officer).c_str(), game::IsAlive(held) ? ReadText(held->ItemName).c_str() : "none",
                 weapons.c_str());
        out.push_back(line);
    }
    });
    return out;
}

namespace {

// The controls screen a test has open.
Ref g_stageScreen;

// The rows of that screen that hold a member's keys, two to an action.
std::vector<SDK::UControlsBind*> KeyRows(const SDK::UObject* screen, int member) {
    std::vector<SDK::UControlsBind*> out(2, nullptr);
    auto* objects = SDK::UObject::GObjects.GetTypedPtr();
    for (int i = 0; screen && i < objects->Num(); ++i) {
        const SDK::UObject* object = objects->GetByIndex(i);
        if (!game::IsAlive(object) || !neoai::names::Is(game::ClassName(object), "W_ControlsBind_C")) continue;
        auto* row = static_cast<SDK::UControlsBind*>(const_cast<SDK::UObject*>(object));
        if (static_cast<const SDK::UObject*>(row->SettingsMenu) != screen || !(row->BindName == ActionName(member))) {
            continue;
        }
        if (row->BindIndex == 0 || row->BindIndex == 1) out[row->BindIndex] = row;
    }
    return out;
}

void DescribeKeys(const SDK::UObject* screen, std::vector<std::string>& out) {
    for (int member = 0; member < 4; ++member) {
        std::array<int, kMaxKeys> bound{};
        const int count = BoundKeys(member, bound);
        std::string keys;
        for (int i = 0; i < count; ++i) keys += (keys.empty() ? "" : ",") + core::GameKeyName(bound[i]);
        std::string line = "member=" + std::to_string(member) + " keys=" + (keys.empty() ? "none" : keys);
        if (screen) {
            const std::vector<SDK::UControlsBind*> rows = KeyRows(screen, member);
            for (int i = 0; i < 2; ++i) {
                std::string shown = "missing";
                if (rows[i] && game::IsAlive(rows[i]->BindingText)) shown = ReadText(rows[i]->BindingText->GetText());
                line += " row" + std::to_string(i) + "=" + (shown.empty() ? "blank" : shown);
            }
            // The title may hold spaces: last.
            if (rows[0]) line += " title=" + ReadText(rows[0]->BindFriendlyName);
        }
        out.push_back(line);
    }
}

void Describe(const Array& list, const std::string& path, std::vector<std::string>& out) {
    for (int i = 0; i < list.num; ++i) {
        Command* command = At(list, i);
        const std::string at = path + std::to_string(i + 1);
        SDK::UObject* target = g_game.weakGet(&command->CommandTarget);
        SDK::UObject* target2 = g_game.weakGet(&command->CommandTarget2);
        char line[640];
        snprintf(line, sizeof line, "line=%s type=%d subs=%d target=%s target2=%s text=%s", at.c_str(),
                 static_cast<int>(command->CommandType), Subs(command).num,
                 target ? game::Name(target).c_str() : "none", target2 ? game::Name(target2).c_str() : "none",
                 ReadText(command->CommandText).c_str());
        out.push_back(line);
        Describe(Subs(command), at + ".", out);
    }
}

Widget* OpenMenu(SDK::UWorld* world) {
    SDK::APlayerCharacter* player = Player(world);
    if (!player || !player->bIsSwatCommandOpen || !game::IsAlive(player->SwatCommandWidget)) return nullptr;
    return player->SwatCommandWidget;
}

// A copy of an FKey for a callee that destroys its argument.
SDK::FKey CopyKey(const SDK::FKey& key) {
    SDK::FKey copy;
    std::memcpy(&copy, &key, sizeof copy);
    if (auto* controller = *reinterpret_cast<std::uint8_t**>(reinterpret_cast<std::uint8_t*>(&copy) + 0x10)) {
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(controller + 8));
    }
    return copy;
}

struct Press {
    Widget* widget;
    SDK::FKey key;
};

void PressKey(void* context) {
    Press& press = *static_cast<Press*>(context);
    Shielded([&] {
        Step("stage: a menu key");
        reinterpret_cast<KeyFn>(g_keyAt)(press.widget, &press.key, 1);
    });
}

std::string Colour(const SDK::FLinearColor& colour) {
    char text[64];
    snprintf(text, sizeof text, "%.3f,%.3f,%.3f,%.2f", colour.R, colour.G, colour.B, colour.A);
    return text;
}

std::string Colour(SDK::UTextWidget* text) {
    if (!game::IsAlive(text) || !game::IsAlive(text->txt_Text)) return "none";
    return Colour(reinterpret_cast<SDK::UTextBlock*>(text->txt_Text)->ColorAndOpacity.SpecifiedColor);
}

void DescribeMenu(SDK::UWorld* world, std::vector<std::string>& out) {
    Step("stage: list the menu");
    Widget* widget = g_ready ? OpenMenu(world) : nullptr;
    if (!widget) return;
    SDK::USwatCommandEntryWidget* back = widget->Back;
    Officer* member = g_menu.member.Get<Officer>();
    char line[640];
    // The two texts may hold spaces: last, in this order.
    SDK::UTextWidget* heading = widget->CommandDirectoryText;
    snprintf(line, sizeof line, "open=1 team=%d depth=%d member=%s bottom=%d heading=%d colour=%s bottomtext=%s title=%s",
             static_cast<int>(widget->ActiveTeamType), widget->LastSubCommandPageIndex,
             member ? Codename(member) : "none",
             game::IsAlive(back) ? static_cast<int>(back->GetVisibility()) : -1,
             game::IsAlive(heading) ? static_cast<int>(heading->GetVisibility()) : -1, Colour(heading).c_str(),
             game::IsAlive(back) ? Shown(back->CommandText).c_str() : "", Shown(heading).c_str());
    out.push_back(line);
    Describe(AsArray(widget->ActiveCommandPage), "", out);
}

// One entry's three coloured parts: its border, its icon and its words.
std::string Colours(SDK::USwatCommandEntryWidget* entry) {
    if (!game::IsAlive(entry)) return "border=none image=none label=none";
    std::string out = "border=";
    out += game::IsAlive(entry->EntryBorder) ? Colour(entry->EntryBorder->BrushColor) : "none";
    out += " image=";
    out += game::IsAlive(entry->ExtendedImage) ? Colour(entry->ExtendedImage->ColorAndOpacity) : "none";
    out += " label=" + Colour(entry->CommandText);
    return out;
}

void DescribeFlash(SDK::UWorld* world, std::vector<std::string>& out) {
    Step("stage: the order's flash");
    SDK::APlayerCharacter* player = Player(world);
    Widget* widget = player ? player->SwatCommandWidget : nullptr;
    if (!game::IsAlive(widget)) return;
    SDK::USwatCommandEntryWidget* issued = widget->SwatCommandIssued;
    char line[640];
    snprintf(line, sizeof line, "override=%d overrideteam=%d team=%d entryteam=%d shown=%d %s",
             widget->bOverrideActiveTeamType ? 1 : 0, static_cast<int>(widget->OverrideActiveTeamType),
             static_cast<int>(widget->ActiveTeamType),
             game::IsAlive(issued) ? static_cast<int>(issued->ActiveTeamType) : -1,
             game::IsAlive(issued) ? static_cast<int>(issued->GetVisibility()) : -1, Colours(issued).c_str());
    out.push_back(line);
}

}  // namespace

std::vector<std::string> Flash(SDK::UWorld* world) {
    std::vector<std::string> out;
    if (g_ready) Shielded([&] { DescribeFlash(world, out); });
    return out;
}

std::vector<std::string> Menu(SDK::UWorld* world) {
    std::vector<std::string> out;
    Shielded([&] { DescribeMenu(world, out); });
    if (out.empty()) out.emplace_back("open=0");
    return out;
}

bool PressMember(SDK::UWorld* world, int member) {
    if (!Active()) return false;
    MemberPress press{world, member, false};
    AsTheGame(&OpenMemberShielded, &press);
    return press.shown;
}

bool PressTeam(SDK::UWorld* world, int team) {
    const int which = team == 1 ? 0 : team == 2 ? 1 : team == 5 ? 2 : -1;
    SDK::APlayerCharacter* player = Player(world);
    if (!g_ready || which < 0 || !player || !g_selectAt[which]) return false;
    struct Call {
        void* at;
        void* player;
    } call{g_selectAt[which], player};
    AsTheGame(
        [](void* context) {
            Shielded([&] {
                Step("stage: a team key");
                const Call& c = *static_cast<Call*>(context);
                reinterpret_cast<SelectFn>(c.at)(c.player);
            });
        },
        &call);
    return true;
}

bool PressOpen(SDK::UWorld* world) {
    SDK::APlayerCharacter* player = Player(world);
    if (!g_ready || !player) return false;
    AsTheGame(
        [](void* context) {
            Shielded([&] {
                Step("stage: the menu button");
                g_game.openCommand(context);
            });
        },
        player);
    return true;
}

bool PressBack(SDK::UWorld* world) {
    Press press{};
    bool ready = false;
    Shielded([&] {
        Step("stage: the BACK key");
        press.widget = g_ready ? OpenMenu(world) : nullptr;
        if (!press.widget) return;
        const SDK::FName action = game::MakeName(
            Byte(press.widget, kGamepad) ? L"GamepadCommandWheelCancel" : L"SwatInputKeyBack");
        std::uint64_t packed = 0;
        std::memcpy(&packed, &action, sizeof packed);
        g_game.inputKey(press.widget, &press.key, packed);
        ready = true;
    });
    if (ready) AsTheGame(&PressKey, &press);
    return ready;
}

bool PressLine(SDK::UWorld* world, int line, bool queue) {
    Press press{};
    bool ready = false;
    Shielded([&] {
        Step("stage: line %d's key", line);
        press.widget = g_ready ? OpenMenu(world) : nullptr;
        if (!press.widget) return;
        const Array& page = AsArray(press.widget->ActiveCommandPage);
        if (line < 1 || line > page.num) return;
        press.key = CopyKey(At(page, line - 1)->InputKey);
        ready = true;
    });
    if (!ready) return false;
    auto* held = reinterpret_cast<std::uint8_t*>(press.widget) + kQueueHeld;
    const std::uint8_t before = *held;
    if (queue) *held |= 1;
    AsTheGame(&PressKey, &press);
    if (queue) Shielded([&] { if (OpenMenu(world) == press.widget) *held = before; });
    return true;
}

bool CloseMenu(SDK::UWorld* world) {
    Widget* widget = nullptr;
    Shielded([&] { widget = g_ready ? OpenMenu(world) : nullptr; });
    if (!widget) return false;
    AsTheGame(&CloseShielded, widget);
    return true;
}

void PutUp(void* screen) {
    Shielded([&] { static_cast<SDK::UUserWidget*>(screen)->AddToViewport(1000); });
}

std::vector<std::string> Screens(SDK::UWorld* world, const std::string& act, int member, const std::string& key) {
    std::vector<std::string> out;
    if (!g_ready || !world || member < 0 || member > 3) return out;
    Shielded([&] {
        Step("stage: screens");
        if (act == "hud") {
            const std::vector<SDK::USwatCommandStatusWidget*> rows = StatusRows(world);
            for (std::size_t i = 0; i < rows.size(); ++i) {
                if (!rows[i]) continue;
                // Where on the screen its top is, to see what order they read in.
                const SDK::FVector2D at = SDK::USlateBlueprintLibrary::LocalToAbsolute(rows[i]->GetCachedGeometry(), {0, 0});
                out.push_back("row=" + std::to_string(i) + " position=" +
                              std::to_string(static_cast<int>(rows[i]->SquadPosition)) + " y=" +
                              std::to_string(static_cast<int>(at.Y)) + " text=" + Shown(rows[i]->SwatName_Text));
            }
            return;
        }
        if (act == "status") {
            for (SDK::USwatCommandStatusWidget* row : StatusRows(world)) {
                if (!row) continue;
                std::string line = "name=" + Shown(row->SwatName_Text);
                for (SDK::UTextWidget* text : {row->CurrentCommand_Text, row->CurrentCommand_Pulse_Text}) {
                    line += " command=" + Shown(text) + " colour=" + Colour(text);
                }
                out.push_back(line);
            }
            out.push_back("looked");
            return;
        }
        if (act == "said") {
            auto* objects = SDK::UObject::GObjects.GetTypedPtr();
            for (int i = 0; i < objects->Num() && out.size() < 20; ++i) {
                SDK::UObject* object = objects->GetByIndex(i);
                if (!game::IsAlive(object) || object->IsDefaultObject()) continue;
                std::string text;
                if (game::IsA(object, SDK::UTextBlock::StaticClass())) {
                    text = ReadText(static_cast<SDK::UTextBlock*>(object)->Text);
                } else if (game::IsA(object, SDK::URichTextBlock::StaticClass())) {
                    text = ReadText(static_cast<SDK::URichTextBlock*>(object)->Text);
                }
                if (text.find(key) != std::string::npos) out.push_back("text=" + text);
            }
            out.push_back("looked");
            return;
        }
        SDK::UUserWidget* screen = g_stageScreen.Get<SDK::UUserWidget>();
        if (act == "controls" && !screen) {
            SDK::UClass* type = SDK::UObject::FindClassFast("W_Options_Controls_UE5_C");
            SDK::APlayerController* controller = SDK::UGameplayStatics::GetPlayerController(world, 0);
            if (!type || !controller) return;
            screen = SDK::UWidgetBlueprintLibrary::Create(world, type, controller);
            if (!screen) return;
            g_stageScreen.Set(screen);
            // In play the game puts this screen up, so the hook on its setting up must see it.
            AsTheGame(&PutUp, screen);
        }
        if (act == "bind" && screen) {
            SDK::UControlsBind* row = KeyRows(screen, member)[0];
            if (!row) return;
            SDK::FKey fresh{};
            fresh.KeyName = game::MakeName(Wide(key).c_str());
            row->RebindKey(fresh);
            row->SetKeybindingText();
        }
        DescribeKeys(screen, out);
        if (act == "controls" && screen) {
            // The order the screen lists them in.
            const Array& list = AsArray(static_cast<SDK::UW_Options_Controls_UE5_C*>(screen)->TeamworkControls);
            for (int i = 0; i < list.num; ++i) {
                const auto& entry = reinterpret_cast<const SDK::FKeyBinding*>(list.data)[i];
                out.push_back("entry=" + std::to_string(i) + " name=" + entry.BindingName.ToString());
            }
        }
        if (act == "shut" && screen) {
            screen->RemoveFromParent();
            g_stageScreen = {};
            if (auto* settings = SDK::UInputSettings::GetDefaultObj()) settings->SaveKeyMappings();
        }
    });
    return out;
}

}  // namespace mod::orders
