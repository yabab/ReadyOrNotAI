#include "officers.h"

#include <Windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

#include <neoai/following.h>
#include <neoai/stacking.h>

#include "config.h"
#include "director.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "movement.h"
#include "natives.h"
#include "orders.h"
#include "rooms.h"

namespace mod::officers {
namespace {

using Officer = SDK::ASWATCharacter;
using neoai::Following;

// The game's build 5.3.2 (v1.6.1).
constexpr std::size_t kActivityCharacter = 0x208;  // UBaseActivity: whose it is
constexpr std::size_t kActivityGoal = 0x130;       // ...where it takes them
constexpr std::size_t kActivityTeamState = 0x248;  // UTeamBaseActivity: its order's data
constexpr std::size_t kActivityStackPlace = 0x250;  // UTeamStackUpActivity: the place to stack at
constexpr std::size_t kSearchActivity = 0xB10;     // ASWATController
constexpr std::size_t kSearchRoomOnly = 0x269;     // USearchAndSecureActivity
constexpr std::size_t kSearchCount = 0x2B0;
constexpr std::size_t kSearchTarget = 0x2B8;
constexpr int kSquadLimit = 16;

// A TArray as it lies in memory.
struct Array {
    void* data;
    std::int32_t num, max;
};

bool g_off = false;             // a fault: the game's own ways until it restarts
bool g_securing = false;        // inside the game's look for things to secure
Officer* g_trapFor = nullptr;   // inside what follows from this one finding a trap
const char* g_following = nullptr;  // inside this follow-up
Following g_orders;             // who was last told something of their own

bool Active() {
    return !g_off && !Disabled() && director::Changing();
}

void Fault() {
    g_off = true;
    LogAlways("Officers: a fault; orders and what follows from them are the game's until it restarts");
}

SDK::USWATManager* Manager(SDK::UWorld* world) {
    auto* manager = static_cast<SDK::USWATManager*>(
        SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(world, SDK::USWATManager::StaticClass()));
    return game::IsAlive(manager) ? manager : nullptr;
}

SDK::ASWATController* Controller(const Officer* officer) {
    auto* controller = officer->Controller;
    return game::IsAlive(controller) && game::IsA(controller, SDK::ASWATController::StaticClass())
               ? static_cast<SDK::ASWATController*>(controller)
               : nullptr;
}

Following::Officer Id(const Officer* officer) {
    return reinterpret_cast<Following::Officer>(officer);
}

template <class T>
T Read(const void* object, std::size_t at) {
    T value;
    std::memcpy(&value, static_cast<const std::uint8_t*>(object) + at, sizeof value);
    return value;
}

// ---------------------------------------------------------------------------------------
// Falling in is not securing
//
// The game looks now and then for people to restrain and evidence to collect, and gives the
// job to the nearest officer who is falling in, holding or covering.

using SecureFn = void(__fastcall*)(void* manager, void* a, void* b, void* c);
using GiveFn = std::uint64_t(__fastcall*)(SDK::UBaseActivity* activity, Officer* officer, std::uint64_t queue,
                                          std::uint64_t extra);
SecureFn g_secure = nullptr;
GiveFn g_give = nullptr;

// Whether this is a job that would take `officer` out of a Fall In.
bool Declined(SDK::UBaseActivity* activity, Officer* officer) {
    bool declined = false;
    __try {
        if (game::IsAlive(activity) && game::IsAlive(officer) &&
            game::IsA(officer, SDK::ASWATCharacter::StaticClass()) &&
            (game::IsA(activity, SDK::UArrestTargetActivity::StaticClass()) ||
             game::IsA(activity, SDK::UCollectEvidenceActivity::StaticClass()))) {
            SDK::ASWATController* controller = Controller(officer);
            declined = controller && game::IsA(controller->CurrentActivity, SDK::UTeamFallinActivity::StaticClass());
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
    }
    return declined;
}

void __fastcall SecureDetour(void* manager, void* a, void* b, void* c) {
    const bool before = g_securing;
    g_securing = true;
    g_secure(manager, a, b, c);
    g_securing = before;
}

// The log of a job offered by that look: who was offered what, and what they were at.
void WriteJob(SDK::UBaseActivity* activity, Officer* officer, bool declined) {
    SDK::ASWATController* controller = Controller(officer);
    const SDK::UObject* doing = controller ? controller->CurrentActivity : nullptr;
    Log("Officers: %s %s %s while on %s", game::Name(officer).c_str(), declined ? "is kept from" : "takes",
        game::ClassName(activity).c_str(), game::IsAlive(doing) ? game::ClassName(doing).c_str() : "nothing");
}

void NoteJob(SDK::UBaseActivity* activity, Officer* officer, bool declined) {
    // The game offers a job it was refused again at once: said when it changes.
    static const void* lastJob = nullptr;
    static const void* lastOfficer = nullptr;
    static bool lastDeclined = false;
    if (lastJob == activity && lastOfficer == officer && lastDeclined == declined) return;
    lastJob = activity;
    lastOfficer = officer;
    lastDeclined = declined;
    __try {
        if (game::IsAlive(activity) && game::IsAlive(officer)) WriteJob(activity, officer, declined);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
    }
}

// The log of a job that came of a follow-up: who was given what.
void WriteFollowUp(SDK::UBaseActivity* activity, Officer* officer) {
    if (!game::IsA(officer, SDK::ASWATCharacter::StaticClass())) return;
    Log("Officers: %s is given %s as %s", game::Name(officer).c_str(), game::ClassName(activity).c_str(), g_following);
}

void NoteFollowUp(SDK::UBaseActivity* activity, Officer* officer) {
    __try {
        if (game::IsAlive(activity) && game::IsAlive(officer)) WriteFollowUp(activity, officer);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
    }
}

std::uint64_t __fastcall GiveDetour(SDK::UBaseActivity* activity, Officer* officer, std::uint64_t queue,
                                    std::uint64_t extra) {
    if (g_following && Cfg().trace) NoteFollowUp(activity, officer);
    if (g_securing) {
        const bool declined = Active() && !Cfg().fallInSecures && Declined(activity, officer);
        if (Cfg().trace) NoteJob(activity, officer, declined);
        if (declined) return 0;
    }
    return g_give(activity, officer, queue, extra);
}

// ---------------------------------------------------------------------------------------
// What follows from an order stays with whoever got it
//
// The game's follow-ups go to whoever of USWATManager::SwatAI is on the team. For the length
// of the call that list holds the officers the order is still theirs.

struct Kept {
    Officer* members[kSquadLimit];
    int count;
};

// `body` with only `kept` on the squad list. __finally also runs when a fault unwinds.
void WithList(Array& list, const Kept& kept, void (*body)(void*), void* context) {
    void* const data = list.data;
    const int num = list.num;
    Officer* before[kSquadLimit];
    std::memcpy(before, data, num * sizeof(Officer*));
    __try {
        std::memcpy(data, kept.members, kept.count * sizeof(Officer*));
        list.num = kept.count;
        body(context);
    } __finally {
        if (list.data == data && list.num == kept.count) {
            std::memcpy(data, before, num * sizeof(Officer*));
            list.num = num;
        } else {
            Log("Officers: the squad list changed during a follow-up");
        }
    }
}

// Whom the follow-up of `owner`'s order goes to (following.h): `alone`, or `kept`. False:
// the whole squad, as the game would.
bool Choose(SDK::USWATManager* manager, Officer* owner, Officer*& alone, Kept& kept) {
    const Array& list = reinterpret_cast<const Array&>(manager->SwatAI);
    if (list.num <= 0 || list.num > kSquadLimit) return false;
    auto* const* members = static_cast<Officer* const*>(list.data);
    std::vector<Following::Officer> squad;
    for (int i = 0; i < list.num; ++i) squad.push_back(Id(members[i]));
    const std::vector<Following::Officer> chosen = g_orders.Choose(Id(owner), squad);
    if (chosen.size() == squad.size()) return false;
    if (chosen.size() == 1 && chosen[0] == Id(owner) && g_orders.Alone(Id(owner))) {
        alone = owner;
        return true;
    }
    for (const Following::Officer id : chosen) kept.members[kept.count++] = reinterpret_cast<Officer*>(id);
    return true;
}

// Choose, with a fault in it leaving the game to it.
bool Chosen(SDK::USWATManager* manager, Officer* owner, Officer*& alone, Kept& kept) {
    bool some = false;
    __try {
        some = Active() && Cfg().followUps && game::IsAlive(manager) && Choose(manager, owner, alone, kept);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
    }
    return some;
}

void Follow(SDK::USWATManager* manager, Officer* owner, void (*body)(void*), void* context, const char* what) {
    Officer* alone = nullptr;
    Kept kept{};
    const char* const before = g_following;
    g_following = what;
    if (!Chosen(manager, owner, alone, kept)) {
        orders::FollowUp(manager, owner, nullptr, 0, body, context);
        g_following = before;
        return;
    }
    __try {
        if (alone) {
            if (Cfg().trace) Log("Officers: %s stays with the one officer it was ordered of", what);
            orders::AsOne(manager, alone, body, context);
        } else if (kept.count > 0) {
            if (Cfg().trace) Log("Officers: %s goes to the %d still on the order", what, kept.count);
            struct Call {
                SDK::USWATManager* manager;
                const Kept* kept;
                void (*body)(void*);
                void* context;
            } call{manager, &kept, body, context};
            orders::FollowUp(
                manager, owner, kept.members, kept.count,
                [](void* data) {
                    const Call& one = *static_cast<const Call*>(data);
                    WithList(reinterpret_cast<Array&>(one.manager->SwatAI), *one.kept, one.body, one.context);
                },
                &call);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
    }
    g_following = before;
}

// ---------------------------------------------------------------------------------------
// Nobody goes in ahead of the order (docs\design.md, "SWAT officers")
//
// The game's check before going in has a shortcut for a Move and Clear given to three or
// more: the first in line goes as soon as they and the second are stacked, whether or not
// the rest are. The shortcut also says no to everyone while any of them is more than 3 m
// from where they are headed, as the first is on the way in, so the rest are left at the
// door. Without it the game waits for everyone on the order to be stacked, as it does for
// one team or one officer. It takes the shortcut only for an order that counts more than
// two officers, so for the length of the check the order counts two.

constexpr std::size_t kOrderBreach = 0x108;  // the order's data: EDoorBreachType
constexpr std::size_t kOrderCount = 0x49;    // ...FSharedTeamData::NumInTeam
constexpr std::uint8_t kBreachMove = 2;      // EDoorBreachType::Move: Move and Clear
constexpr std::uint8_t kNoShortcut = 2;      // the most officers it is not taken for

using ReadyFn = std::uint8_t(__fastcall*)(SDK::UBaseActivity* activity);
using DoorFn = SDK::AActor*(__fastcall*)(const std::uint8_t* data);
DoorFn g_doorOf = nullptr;  // the game's: the door an order's data is about
ReadyFn g_canBreach = nullptr;
ReadyFn g_canClear = nullptr;  // the game's: whether an officer may go from the breach to the clear

// How far apart, on the level.
float Apart(const SDK::AActor* a, const SDK::AActor* b) {
    const SDK::FVector from = a->K2_GetActorLocation(), to = b->K2_GetActorLocation();
    return static_cast<float>(std::hypot(from.X - to.X, from.Y - to.Y));
}

// The log says it when an officer's answer changes.
void SayCheck(const SDK::UBaseActivity* activity, int count, bool may) {
    static std::map<const SDK::UBaseActivity*, bool> said;
    if (const auto [last, first] = said.try_emplace(activity, may); !first) {
        if (last->second == may) return;
        last->second = may;
    }
    const auto* owner = Read<const Officer*>(activity, kActivityCharacter);
    if (!game::IsAlive(owner)) return;
    Log("Officers: %s %s (Move and Clear given to %d)", game::Name(owner).c_str(),
        may ? "goes in" : "waits at the door", count);
}

std::uint8_t __fastcall CanBreachDetour(SDK::UBaseActivity* activity) {
    std::uint8_t* data = nullptr;
    __try {
        if (Active() && Cfg().waitForTeam) data = Read<std::uint8_t*>(activity, kActivityTeamState);
        if (data && (data[kOrderBreach] != kBreachMove || data[kOrderCount] <= kNoShortcut)) data = nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
        data = nullptr;
    }
    if (!data) return g_canBreach(activity);

    const std::uint8_t count = data[kOrderCount];
    std::uint8_t may = 0;
    data[kOrderCount] = kNoShortcut;
    __try {
        may = g_canBreach(activity);
    } __finally {
        data[kOrderCount] = count;
    }
    __try {
        SayCheck(activity, count, may != 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
    }
    return may;
}

// ---------------------------------------------------------------------------------------
// Nobody shares a place in a stack (docs\design.md, "SWAT officers")
//
// An order's data lists whom it was given to, and the game seats an officer among those alone:
// it looks at as many spots as the list is long, and when they arrive it frees every spot at
// the door and seats the list again. One sent on their own to a door where others stand so
// took the front spot from whoever had it. Where somebody outside an officer's order is
// stacked at the door, NeoAI picks their spot; otherwise the game does.

constexpr std::size_t kActivityController = 0x200;  // UBaseActivity: whose orders it takes
constexpr std::size_t kPlace = 0x240;               // UTeamBaseActivity: the place in line
constexpr std::size_t kPlaceBefore = 0x241;
constexpr std::size_t kOneDepth = 0x258;    // UTeamStackUpActivity: its side's spots are one deep
constexpr std::size_t kSomeBehind = 0x259;  // ...there is a spot behind theirs
constexpr std::size_t kSeatOff = 0x25A;     // ...it is not to be seated
constexpr std::size_t kSideBefore = 0x291;
constexpr std::size_t kSide = 0x292;        // EStackupGenArea
constexpr std::size_t kSpotDepth = 0x2A8;   // AStackUpActor
constexpr std::size_t kSpotPlace = 0x2A9;
constexpr std::size_t kSpotHolder = 0x2B8;  // OccupiedBy
constexpr std::size_t kOrderWhere = 0x18;   // the order's data: where it was given
constexpr std::size_t kOrderList = 0x68;    // ...StackUpSortedSwat
constexpr std::size_t kOrderStyle = 0x98;   // ...EStackUpStyle
constexpr std::size_t kOrderFlags = 0xA4;   // ...1: a new order, 2: given from the door's other side
constexpr float kSameSpot = 50.0f;          // cm: a double door's two halves can share a place

using SeatFn = void(__fastcall*)(std::uint8_t* activity);
using FrontFn = bool(__fastcall*)(SDK::AActor* door, const SDK::FVector* at);
SeatFn g_seat = nullptr;
FrontFn g_inFront = nullptr;  // the game's: whether a place is on the door's front side

template <class T>
void Write(void* object, std::size_t at, T value) {
    std::memcpy(static_cast<std::uint8_t*>(object) + at, &value, sizeof value);
}

// The activity an officer is stacking up or breaching with, now or next, or null.
std::uint8_t* Stacking(const Officer* officer) {
    SDK::ASWATController* controller = Controller(officer);
    if (!controller) return nullptr;
    auto stack = [](SDK::UBaseActivity* activity) {
        return game::IsAlive(activity) && game::IsA(activity, SDK::UTeamStackUpActivity::StaticClass());
    };
    if (stack(controller->CurrentActivity)) return reinterpret_cast<std::uint8_t*>(controller->CurrentActivity);
    for (SDK::UBaseActivity* queued : controller->ActivityQueue) {
        if (stack(queued)) return reinterpret_cast<std::uint8_t*>(queued);
    }
    return nullptr;
}

// An officer who left a stack is still noted at their spot there, and sent back would walk to
// it whoever has it by now: it is forgotten, so that they are seated as the first time.
void LeaveSpot(const Officer* officer) {
    SDK::ASWATController* controller = Controller(officer);
    if (!controller || !game::IsAlive(controller->StackUpActivity) || Stacking(officer)) return;
    auto* activity = reinterpret_cast<std::uint8_t*>(controller->StackUpActivity);
    auto* spot = Read<SDK::AActor*>(activity, kActivityStackPlace);
    if (!game::IsAlive(spot)) return;
    if (Read<SDK::AController*>(spot, kSpotHolder) == controller) {
        Write<SDK::AController*>(spot, kSpotHolder, nullptr);
    }
    Write<SDK::AActor*>(activity, kActivityStackPlace, nullptr);
}

// Seats the officer of `activity` when somebody outside their order is stacked at its door.
// False: the game's seating stands.
bool SeatBehind(std::uint8_t* activity) {
    namespace stacking = neoai::stacking;
    if (Read<std::uint8_t>(activity, kSeatOff)) return false;
    const auto* officer = Read<const Officer*>(activity, kActivityCharacter);
    const auto* data = Read<const std::uint8_t*>(activity, kActivityTeamState);
    SDK::UWorld* world = SDK::UWorld::GetWorld();
    if (!game::IsAlive(officer) || !data || !world) return false;
    SDK::AActor* actor = g_doorOf(data);
    if (!game::IsAlive(actor) || !game::IsA(actor, SDK::ADoor::StaticClass())) return false;
    const Array list = Read<Array>(data, kOrderList);
    if (list.num <= 0 || list.num > kSquadLimit) return false;
    auto* const* listed = static_cast<Officer* const*>(list.data);

    auto* door = static_cast<SDK::ADoor*>(actor);
    const SDK::TArray<SDK::AStackUpActor*>* sides[] = {&door->FrontLeftStackUpPoints, &door->FrontRightStackUpPoints,
                                                       &door->BackLeftStackUpPoints, &door->BackRightStackUpPoints};
    std::vector<SDK::AStackUpActor*> spots;
    std::vector<stacking::Spot> places;
    for (int area = 1; area <= 4; ++area) {
        for (SDK::AStackUpActor* spot : *sides[area - 1]) {
            if (!game::IsAlive(spot)) continue;
            const SDK::AActor* holder = Read<SDK::AController*>(spot, kSpotHolder);
            const bool player = game::IsAlive(holder) && game::IsA(holder, SDK::APlayerController::StaticClass());
            spots.push_back(spot);
            places.push_back({area, Read<std::uint8_t>(spot, kSpotPlace), player, Apart(officer, spot)});
        }
    }

    struct Other {
        SDK::AActor* spot;
        SDK::AController* controller;
    };
    std::vector<Other> others;
    bool outsider = false;
    // Every officer in the level, not the squad list: while an order to some of them is being
    // given that list holds only those, and the game reseats a stack inside that, as when one
    // already stacked is sent across.
    SDK::TArray<SDK::AActor*> officers{};
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::ASWATCharacter::StaticClass(), &officers);
    for (SDK::AActor* each : officers) {
        auto* one = static_cast<Officer*>(each);
        if (one == officer || !game::IsAlive(one) || one->IsDeadOrUnconscious()) continue;
        const std::uint8_t* theirs = Stacking(one);
        auto* spot = theirs ? Read<SDK::AActor*>(theirs, kActivityStackPlace) : nullptr;
        if (!game::IsAlive(spot)) continue;
        bool here = false;
        for (std::size_t i = 0; i < spots.size(); ++i) {
            if (Apart(spot, spots[i]) > kSameSpot) continue;
            places[i].taken = true;
            here = true;
        }
        if (!here) continue;
        others.push_back({spot, one->Controller});
        outsider = outsider || std::find(listed, listed + list.num, one) == listed + list.num;
    }
    if (!outsider) return false;

    const SDK::FVector where = Read<SDK::FVector>(data, kOrderWhere);
    const bool front = g_inFront(door, &where);
    const int taken = stacking::Seat(places, front, data[kOrderStyle], Read<std::uint8_t>(activity, kSideBefore));
    if (taken < 0) return false;

    SDK::AActor* spot = spots[taken];
    auto* controller = Read<SDK::AController*>(activity, kActivityController);
    auto* old = Read<SDK::AActor*>(activity, kActivityStackPlace);
    if (game::IsAlive(old) && Read<SDK::AController*>(old, kSpotHolder) == controller) {
        Write<SDK::AController*>(old, kSpotHolder, nullptr);
    }
    // A re-seating of their order frees every spot at the door: the others hold theirs.
    for (const Other& other : others) Write(other.spot, kSpotHolder, other.controller);
    Write(spot, kSpotHolder, controller);

    const auto area = static_cast<std::uint8_t>(places[taken].area);
    const auto place = static_cast<std::uint8_t>(places[taken].place);
    const std::uint8_t depth = Read<std::uint8_t>(spot, kSpotDepth);
    bool oneDepth = true, behind = false;
    for (std::size_t i = 0; i < spots.size(); ++i) {
        if (places[i].area != area) continue;
        const bool level = Read<std::uint8_t>(spots[i], kSpotDepth) == depth;
        oneDepth = oneDepth && level;
        behind = behind || (level && places[i].place > place);
    }
    Write(activity, kActivityStackPlace, spot);
    Write(activity, kPlace, place);
    Write(activity, kPlaceBefore, place);
    Write(activity, kSide, area);
    Write(activity, kSideBefore, area);
    Write<std::uint8_t>(activity, kOneDepth, oneDepth);
    if (behind) Write<std::uint8_t>(activity, kSomeBehind, 1);

    // The game seats them again as they arrive: said when it changes.
    static std::map<const void*, const void*> said;
    if (said[activity] != spot) {  // in the plain log, beside the order that led to it
        said[activity] = spot;
        Log("Officers: %s takes place %d on the %s, with %d already at the door", game::Name(officer).c_str(),
            place + 1, area == stacking::LeftArea(front) ? "left" : "right", static_cast<int>(others.size()));
    }
    return true;
}

// A plain stack up's: a breach's steps wait on whoever is first in its own order.
bool StackUpOnly(const std::uint8_t* activity) {
    const auto* object = reinterpret_cast<const SDK::UObject*>(activity);
    return game::IsAlive(object) && game::IsA(object, SDK::UTeamStackUpActivity::StaticClass()) &&
           !game::IsA(object, SDK::UTeamBreachAndClearActivity::StaticClass());
}

// Every seating, for the trace: who was seated, by whom, how many the squad list held at that
// moment and where it left them.
void TraceSeat(const std::uint8_t* activity, bool ours) {
    const auto* officer = Read<const Officer*>(activity, kActivityCharacter);
    const auto* data = Read<const std::uint8_t*>(activity, kActivityTeamState);
    SDK::UWorld* world = SDK::UWorld::GetWorld();
    SDK::USWATManager* manager = world ? Manager(world) : nullptr;
    if (!game::IsAlive(officer) || !data || !manager) return;
    auto* spot = Read<SDK::AActor*>(activity, kActivityStackPlace);
    Log("Officers: seating %s by %s: squad list %d, order list %d, style %d, flags %02x, area %d, spot %s",
        game::Name(officer).c_str(), ours ? "NeoAI" : "the game", manager->SwatAI.Num(),
        Read<Array>(data, kOrderList).num, data[kOrderStyle], data[kOrderFlags],
        Read<std::uint8_t>(activity, kSide), game::IsAlive(spot) ? game::Name(spot).c_str() : "none");
}

void __fastcall SeatDetour(std::uint8_t* activity) {
    bool seated = false;
    __try {
        seated = Active() && Cfg().stackBehind && StackUpOnly(activity) && SeatBehind(activity);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
    }
    if (!seated) g_seat(activity);
    __try {
        if (Cfg().trace && Active()) TraceSeat(activity, seated);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
    }
}

using FinishedFn = void(__fastcall*)(SDK::USWATManager* manager, std::uint8_t* activity, void* extra);
using TrapFn = void(__fastcall*)(std::uint8_t* activity, void* a, void* b, void* c);
using CharacterTrapFn = std::uint64_t(__fastcall*)(Officer* character, void* a, std::uint64_t b, std::uint64_t c,
                                                   std::uint64_t d);
using DisarmFn = std::uint64_t(__fastcall*)(SDK::USWATManager* manager, void* door, std::uint64_t team,
                                            const void* location);
FinishedFn g_finishedClearing = nullptr;
FinishedFn g_finishedSearch = nullptr;
TrapFn g_breachTrap = nullptr;
CharacterTrapFn g_characterTrap = nullptr;
DisarmFn g_disarm = nullptr;

struct Finished {
    FinishedFn original;
    SDK::USWATManager* manager;
    std::uint8_t* activity;
    void* extra;  // the clear: whether the game ordered it itself. The search: its door
};

void RunFinished(void* context) {
    const auto* call = static_cast<const Finished*>(context);
    call->original(call->manager, call->activity, call->extra);
}

void AfterActivity(FinishedFn original, SDK::USWATManager* manager, std::uint8_t* activity, void* extra,
                   const char* what) {
    Finished call{original, manager, activity, extra};
    Officer* owner = activity ? Read<Officer*>(activity, kActivityCharacter) : nullptr;
    Follow(manager, owner, &RunFinished, &call, what);
}

void __fastcall FinishedClearingDetour(SDK::USWATManager* manager, std::uint8_t* activity, void* automatic) {
    AfterActivity(g_finishedClearing, manager, activity, automatic, "the search after a clear");
}

void __fastcall FinishedSearchDetour(SDK::USWATManager* manager, std::uint8_t* activity, void* door) {
    AfterActivity(g_finishedSearch, manager, activity, door, "the clear of the next room");
}

void __fastcall BreachTrapDetour(std::uint8_t* activity, void* a, void* b, void* c) {
    Officer* const before = g_trapFor;
    g_trapFor = activity ? Read<Officer*>(activity, kActivityCharacter) : nullptr;
    g_breachTrap(activity, a, b, c);
    g_trapFor = before;
}

std::uint64_t __fastcall CharacterTrapDetour(Officer* character, void* a, std::uint64_t b, std::uint64_t c,
                                             std::uint64_t d) {
    Officer* const before = g_trapFor;
    g_trapFor = character;
    const std::uint64_t result = g_characterTrap(character, a, b, c, d);
    g_trapFor = before;
    return result;
}

struct Disarm {
    SDK::USWATManager* manager;
    void* door;
    std::uint64_t team, result;
    const void* location;
};

void RunDisarm(void* context) {
    auto* call = static_cast<Disarm*>(context);
    call->result = g_disarm(call->manager, call->door, call->team, call->location);
}

std::uint64_t __fastcall DisarmDetour(SDK::USWATManager* manager, void* door, std::uint64_t team,
                                      const void* location) {
    if (!g_trapFor) return g_disarm(manager, door, team, location);
    Disarm call{manager, door, team, 0, location};
    Follow(manager, g_trapFor, &RunDisarm, &call, "disarming a trap");
    return call.result;
}

// ---------------------------------------------------------------------------------------
// A search passes over what nobody can deal with
//
// Search and Secure (and Search Area, Search Room, and the search after a clear) goes to the
// nearest thing still to secure, and has a way with four sorts: people, loose items, evidence
// and hiding places. The level lists others too, the reportable things of its scene mostly,
// and for those it does nothing at all: whoever picks one stands there for good.

constexpr std::size_t kSearchList = 0x2A8;  // USearchAndSecureActivity: what it goes through

using SearchFn = void(__fastcall*)(std::uint8_t* search, float dt);
SearchFn g_search = nullptr;

bool DealtWith(const SDK::UObject* thing) {
    return game::IsA(thing, SDK::ACyberneticCharacter::StaticClass()) ||
           game::IsA(thing, SDK::ABaseItem::StaticClass()) ||
           game::IsA(thing, SDK::AEvidenceActor::StaticClass()) ||
           game::IsA(thing, SDK::ACoverLandmark::StaticClass());
}

// A test parks the characters it wants out of the way far under the level (stage.cpp): an
// officer sent to one would stand there for good.
bool Parked(const SDK::UObject* thing) {
    return Cfg().stage && game::IsA(thing, SDK::ACyberneticCharacter::StaticClass()) &&
           game::Location(static_cast<const SDK::AActor*>(thing)).z < -15000.0f;
}

void PassOver(std::uint8_t* search) {
    __try {
        if (!Active() || !Cfg().searchPassesOver) return;
        const Array list = Read<Array>(search, kSearchList);  // the search's own copy
        auto** things = static_cast<SDK::UObject**>(list.data);
        for (int i = 0; i < list.num; ++i) {
            if (game::IsAlive(things[i]) && (!DealtWith(things[i]) || Parked(things[i]))) things[i] = nullptr;
        }
        const auto* target = Read<SDK::UObject*>(search, kSearchTarget);
        if (game::IsAlive(target) && (!DealtWith(target) || Parked(target))) {
            std::memset(search + kSearchTarget, 0, sizeof target);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
    }
}

void __fastcall SearchDetour(std::uint8_t* search, float dt) {
    PassOver(search);
    g_search(search, dt);
}

// ---------------------------------------------------------------------------------------
// Move To beyond a doorway
//
// Looking through a doorway, the command menu's trace meets the doorway's own box, and Move To
// puts them half a metre short of what it met: on the near side, where they already are.

constexpr int kDoorwaysDeep = 4;
constexpr float kPastDoorway = 5.0f, kLookFar = 5000.0f;  // cm

// The doorway whose box `hit` is, when it can be walked through.
SDK::AActor* OpenDoorway(const SDK::FHitResult& hit) {
    auto* box = hit.Component.Get();
    if (!game::IsAlive(box) || !game::IsA(box, SDK::UDoorwayComponent::StaticClass())) return nullptr;
    SDK::AActor* owner = box->GetOwner();
    if (!game::IsAlive(owner) || !game::IsA(owner, SDK::ADoorwayWithoutDoor::StaticClass())) return nullptr;
    if (game::IsA(owner, SDK::ADoor::StaticClass())) {
        auto* door = static_cast<SDK::ADoor*>(owner);
        if (!door->IsOpen() && !door->IsDoorBroken() && !door->IsDoorwayOnly()) return nullptr;
    }
    return owner;
}

// `hit` carried on through the doorways it stopped at.
bool Beyond(SDK::UWorld* world, SDK::FHitResult& hit) {
    SDK::AActor* passed = nullptr;
    bool through = false;
    for (int i = 0; i < kDoorwaysDeep; ++i) {
        SDK::AActor* doorway = OpenDoorway(hit);
        if (!doorway) break;
        const neoai::Vec3 at = game::ToCore(hit.Location);
        const neoai::Vec3 from = game::ToCore(hit.TraceStart), to = game::ToCore(hit.TraceEnd);
        const float x = to.x - from.x, y = to.y - from.y, z = to.z - from.z;
        const float length = std::sqrt(x * x + y * y + z * z);
        if (length < 1.0f) break;
        auto along = [&](float cm) {
            return neoai::Vec3{at.x + x / length * cm, at.y + y / length * cm, at.z + z / length * cm};
        };
        SDK::FHitResult next{};
        if (!game::LineHit(world, along(kPastDoorway), along(kLookFar), doorway, passed, next)) break;
        next.TraceStart = hit.TraceStart;
        hit = next;
        passed = doorway;
        through = true;
    }
    return through;
}

// ---------------------------------------------------------------------------------------
// Where a Move To went, for the log

using MoveFn = void(__fastcall*)(SDK::USWATManager* manager, std::uint8_t team, const SDK::FVector* at);
MoveFn g_move = nullptr;

void __fastcall MoveDetour(SDK::USWATManager* manager, std::uint8_t team, const SDK::FVector* at) {
    __try {
        if (at) movement::TeamMoved(team, game::ToCore(*at));
        if (Cfg().trace && at) Log("Officers: team %d, Move To %.0f,%.0f,%.0f", team, at->X, at->Y, at->Z);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
    }
    g_move(manager, team, at);
}

// ---------------------------------------------------------------------------------------

std::string Where(const neoai::Vec3& at) {
    char text[64];
    snprintf(text, sizeof text, "%.0f,%.0f,%.0f", at.x, at.y, at.z);
    return text;
}

neoai::Vec3 VectorAt(const void* object, std::size_t at) {
    return game::ToCore(Read<SDK::FVector>(object, at));
}

// What an officer's body is inside, so that one who does not walk can be told apart from one
// who cannot: "actor/component", or "-".
std::string Inside(SDK::UWorld* world, Officer* officer) {
    auto* capsule = officer->CapsuleComponent;
    if (!game::IsAlive(capsule)) return "-";
    SDK::AActor* self = officer;
    const SDK::TArray<SDK::AActor*> ignore(&self, 1, 1);
    SDK::FVector from = officer->K2_GetActorLocation(), to = from;
    to.Z += 0.5f;
    SDK::FHitResult hit{};
    SDK::FLinearColor none{};
    static const SDK::FName pawn = game::MakeName(L"Pawn");
    // Drawn in by 3 cm, so that what is only touched does not count.
    if (!SDK::UKismetSystemLibrary::CapsuleTraceSingleByProfile(
            world, from, to, capsule->GetScaledCapsuleRadius() - 3.0f, capsule->GetScaledCapsuleHalfHeight() - 3.0f,
            pawn, false, ignore, SDK::EDrawDebugTrace::None, &hit, true, none, none, 0.0f) ||
        !hit.bStartPenetrating) {
        return "-";
    }
    const SDK::UPrimitiveComponent* component = hit.Component.Get();
    if (!game::IsAlive(component)) return "something";
    const SDK::UObject* owner = component->GetOwner();
    return (game::IsAlive(owner) ? game::Name(owner) : "?") + "/" + game::Name(component);
}

// An officer's place in line and clearing stage while clearing a room: "place/stage".
std::string Clearing(const SDK::UBaseActivity* activity, const Officer* officer) {
    if (!activity || !game::IsA(activity, SDK::UBreachAndClearActivity::StaticClass())) return "-";
    const auto* squads = static_cast<const SDK::UBreachAndClearActivity*>(activity)->SquadsActivity;
    if (!game::IsAlive(squads)) return "-";
    const SDK::FBreachAndClearData& data = squads->BreachAndClearData;
    int place = -1, stage = -1;
    for (int i = 0; i < data.ClearingOrder.Num(); ++i) {
        if (data.ClearingOrder[i] == officer) place = i;
    }
    for (int i = 0; i < data.CurrentClearingStage.NumAllocated(); ++i) {
        if (data.CurrentClearingStage.IsValidIndex(i) && data.CurrentClearingStage[i].First == officer) {
            stage = data.CurrentClearingStage[i].Second;
        }
    }
    return std::to_string(place) + "/" + std::to_string(stage);
}

}  // namespace

void Ordered(SDK::USWATManager* manager, Officer* one, bool marked, SDK::ETeamType team, int type) {
    auto told = [](Officer* officer) {
        movement::Ordered(officer);
        if (Active() && Cfg().stackBehind) LeaveSpot(officer);
    };
    if (one) {
        told(one);
        g_orders.One(Id(one), marked, type);
        return;
    }
    if (!game::IsAlive(manager)) return;
    std::vector<Following::Officer> members;
    for (Officer* officer : manager->SwatAI) {
        if (game::IsAlive(officer) && (team == SDK::ETeamType::TT_SQUAD || officer->GetTeam() == team)) {
            told(officer);
            members.push_back(Id(officer));
        }
    }
    g_orders.Team(members, type);
}

void InstallHooks() {
    if (Hook(0x4DEEC20, "40 55 53 41 55 48 8D 6C 24 B0 48 81 EC 50 01 00 00 4C 8B E9",
             reinterpret_cast<void*>(&SecureDetour), reinterpret_cast<void**>(&g_secure),
             "the look for things to secure")) {
        if (!Hook(0x4DC3580, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 41 0F B6 F0 48 8B DA 48 8B F9",
                  reinterpret_cast<void*>(&GiveDetour), reinterpret_cast<void**>(&g_give),
                  "the giving of an activity")) {
            Log("Officers falling in also restrain and collect, as in the game");
        }
    }
    // Non-short-circuit: every mismatch is logged.
    const bool after =
        Hook(0x4E11910, "44 88 44 24 18 48 89 54 24 10 55 53 57 41 57 48 8B EC 48 83 EC 78",
             reinterpret_cast<void*>(&FinishedClearingDetour), reinterpret_cast<void**>(&g_finishedClearing),
             "what follows a clear") &
        Hook(0x4E11D50,
             "40 55 56 57 48 8D AC 24 10 FE FF FF 48 81 EC F0 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4",
             reinterpret_cast<void*>(&FinishedSearchDetour), reinterpret_cast<void**>(&g_finishedSearch),
             "what follows a room search");
    const bool traps =
        Hook(0x4E06AC0, "48 89 5C 24 18 48 89 74 24 20 55 57 41 54 41 55 41 57 48 8D 6C 24 C9 48 81 EC 90 00 00 00",
             reinterpret_cast<void*>(&DisarmDetour), reinterpret_cast<void**>(&g_disarm), "the order to disarm") &&
        Hook(0x4D95E20, "48 89 5C 24 18 55 56 57 48 8B EC 48 83 EC 70 4C 89 B4 24 98 00 00 00",
             reinterpret_cast<void*>(&BreachTrapDetour), reinterpret_cast<void**>(&g_breachTrap),
             "a trap found while breaching") &&
        Hook(0x4B32780, "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55 41 54 41 55 41 56 41 57 48 8D 6C 24 D1",
             reinterpret_cast<void*>(&CharacterTrapDetour), reinterpret_cast<void**>(&g_characterTrap),
             "a trap found at a door");
    if (!after || !traps) LogAlways("What follows from an order may reach officers it was not given to");
    g_doorOf = reinterpret_cast<DoorFn>(
        Code(0x4F1BBE0, "48 83 EC 28 48 83 C1 50 E8 ?? ?? ?? ?? 48 8B C8", "the door of an order"));
    g_canClear = reinterpret_cast<ReadyFn>(
        Code(0x4D75E70, "48 89 5C 24 08 57 48 83 EC 20 48 8B D9 48 8B 89 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0",
             "the check before clearing"));
    if (!Hook(0x4D757B0, "40 55 53 56 57 48 8B EC 48 83 EC 68 48 8B F9 48 8B 89 ?? ?? ?? ??",
              reinterpret_cast<void*>(&CanBreachDetour), reinterpret_cast<void**>(&g_canBreach),
              "the check before going in")) {
        Log("The first in line may go in ahead of the others, as in the game");
    }
    g_inFront = reinterpret_cast<FrontFn>(Code(
        0x4A10580, "4C 8B DC 48 81 EC B8 00 00 00 48 8B 81 ?? ?? ?? ?? 48 85 C0", "which side of a door"));
    if (!g_inFront || !g_doorOf ||
        !Hook(0x4D72CE0, "48 8B C4 48 89 48 08 55 41 56 48 8D A8 ?? ?? ?? ?? 48 81 EC B8 01 00 00",
              reinterpret_cast<void*>(&SeatDetour), reinterpret_cast<void**>(&g_seat), "the seating of a stack")) {
        LogAlways("An officer sent to a door may take the place of one already stacked there");
    }
    if (!Hook(0x4D8EAD0, "40 55 53 56 57 48 8D 6C 24 C1 48 81 EC E8 00 00 00 0F 29 B4 24 D0 00 00 00 48 8B F1",
              reinterpret_cast<void*>(&SearchDetour), reinterpret_cast<void**>(&g_search), "a search")) {
        LogAlways("A search may leave officers standing at things they cannot deal with");
    }
    Hook(0x4E07830, "40 55 53 56 41 54 48 8D AC 24 28 FD FF FF 48 81 EC D8 03 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4",
         reinterpret_cast<void*>(&MoveDetour), reinterpret_cast<void**>(&g_move), "Move To");
}

// ---------------------------------------------------------------------------------------
// The test stage

// What a Move To was aimed at, for the log. Apart from LookThrough, whose __try allows no strings.
void LogAim(int type, const SDK::FHitResult& hit) {
    auto* part = hit.Component.Get();
    auto* owner = game::IsAlive(part) ? part->GetOwner() : nullptr;
    const bool door = game::IsAlive(owner) && game::IsA(owner, SDK::ADoor::StaticClass());
    Log("Officers: Move To (order %d) is aimed at %s of %s, open %d, at %.0f,%.0f,%.0f", type,
        game::IsAlive(part) ? game::ClassName(part).c_str() : "-",
        game::IsAlive(owner) ? game::ClassName(owner).c_str() : "-",
        door ? static_cast<int>(static_cast<SDK::ADoor*>(owner)->IsOpen()) : -1, hit.Location.X, hit.Location.Y,
        hit.Location.Z);
}

void* LookThrough(int type, void* looked, SDK::FHitResult& beyond) {
    const bool moves = type == static_cast<int>(SDK::ESwatCommand::SC_MoveTo) ||
                       type == static_cast<int>(SDK::ESwatCommand::SC_MoveTo_Individual) ||
                       type == static_cast<int>(SDK::ESwatCommand::SC_MoveToAndBack_Individual);
    if (!moves || !looked || !Active() || !Cfg().moveThroughDoorways) return looked;
    bool through = false;
    __try {
        SDK::UWorld* world = SDK::UWorld::GetWorld();
        std::memcpy(&beyond, looked, sizeof beyond);
        if (world && Cfg().trace) LogAim(type, beyond);
        through = world && Beyond(world, beyond);
        if (through && Cfg().trace) Log("Officers: Move To looks through the doorway");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Fault();
        through = false;
    }
    return through ? &beyond : looked;
}

// What a stack-up or clear activity reads of its order, for the log and the tests: who the
// leader waits for is everyone under the same number who has not arrived.
struct OrderNumbers {
    std::uint32_t number = 0;  // the first of the order's 16 bytes that name it
    int slot = -1, arrived = -1, count = -1, listed = -1, entering = -1, status = -2;
    float stack = -1;  // cm from the officer to their place in the stack
    float door = -1;   // ...and from that place to the door
};

OrderNumbers OrderOf(const SDK::UBaseActivity* activity) {
    OrderNumbers out;
    if (!activity || !activity->Class || activity->Class->Size < 0x260 ||
        !game::IsA(activity, SDK::UTeamBaseActivity::StaticClass())) {
        return out;
    }
    __try {
        out.slot = Read<std::uint8_t>(activity, 0x240);
        out.arrived = Read<std::uint8_t>(activity, 0x25B);
        if (const auto* machine = Read<const std::uint8_t*>(activity, 0x210)) {
            if (const auto* state = Read<const std::uint8_t*>(machine, 0x38)) out.status = Read<std::int32_t>(state, 0x68);
        }
        if (const auto* data = Read<const std::uint8_t*>(activity, kActivityTeamState)) {
            out.number = Read<std::uint32_t>(data, 0x08);
            out.count = Read<std::uint8_t>(data, 0x49);
            out.listed = Read<std::int32_t>(data, 0x70);
            out.entering = Read<std::int32_t>(data, 0x100);
        }
        const auto* place = Read<const SDK::AActor*>(activity, kActivityStackPlace);
        const auto* officer = Read<const Officer*>(activity, kActivityCharacter);
        if (game::IsAlive(place) && game::IsAlive(officer)) out.stack = Apart(officer, place);
        const auto* record = Read<const std::uint8_t*>(activity, kActivityTeamState);
        const SDK::AActor* door = record && g_doorOf ? g_doorOf(record) : nullptr;
        if (game::IsAlive(place) && game::IsAlive(door)) out.door = Apart(place, door);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return out;
}

// ---------------------------------------------------------------------------------------
// How a breach is getting on, for the log
//
// The steps of a team's breach wait on one another through the order's data: whoever opens the
// door, the shield who goes to the front, those still changing places. A line says all of it for an
// officer when any of it changes, and every few seconds while it does not.

constexpr ULONGLONG kBreachLook = 250, kBreachRepeat = 5000;  // ms

const Officer* OfficerAt(const std::uint8_t* data, std::size_t at) {
    const auto* officer = Read<const Officer*>(data, at);
    return game::IsAlive(officer) ? officer : nullptr;
}

std::string NameAt(const std::uint8_t* data, std::size_t at) {
    const auto* object = Read<const SDK::UObject*>(data, at);
    return game::IsAlive(object) ? game::Name(object) : "-";
}

// `apart` gets how far they are from where the breach has them go, -1 for nowhere.
std::string BreachState(const SDK::USWATManager* manager, SDK::UBaseActivity* activity, const Officer* officer,
                        float& apart) {
    const auto* data = Read<const std::uint8_t*>(activity, kActivityTeamState);
    if (!data) return {};
    int stage = -1;
    if (const auto* machine = Read<const std::uint8_t*>(activity, 0x210)) {
        if (const auto* state = Read<const std::uint8_t*>(machine, 0x38)) stage = Read<std::int32_t>(state, 0x68);
    }
    const neoai::Vec3 goal = game::ToCore(Read<SDK::FVector>(activity, kActivityGoal));
    const neoai::Vec3 at = game::Location(officer);
    const bool headed = goal.x != 0 || goal.y != 0;
    apart = headed ? std::hypot(goal.x - at.x, goal.y - at.y) : -1.0f;
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(manager);
    const bool teams = data >= bytes && data < bytes + 0xD18;
    const auto* door = g_doorOf ? g_doorOf(data) : nullptr;
    char text[640];
    snprintf(text, sizeof text,
             "stage %d, place %d%s, may clear %d; order %08x (%s) type %d, told %d, stacked %d, going in %d, scan %d, "
             "flags %02x; door %s, being opened by %s, breached by %s; opens %s, breaches %s, scans %s, shield %s",
             stage, Read<std::uint8_t>(activity, 0x240),
             Read<std::uint8_t>(activity, 0x242) ? " (changing places)" : "",
             g_canClear && game::IsAlive(door) ? g_canClear(activity) : -1, Read<std::uint32_t>(data, 0x08),
             teams ? "the team's" : "their own", data[kOrderBreach], data[kOrderCount], Read<std::int32_t>(data, 0x70),
             Read<std::int32_t>(data, 0x100), data[0x109], data[0x11C],
             game::IsAlive(door) ? game::Name(door).c_str() : "-", NameAt(data, 0xE0).c_str(),
             NameAt(data, 0xE8).c_str(), NameAt(data, 0xA8).c_str(), NameAt(data, 0xB0).c_str(),
             NameAt(data, 0xB8).c_str(), NameAt(data, 0xC0).c_str());
    return text;
}

void WatchBreach(SDK::UWorld* world) {
    struct Said {
        std::string state;
        ULONGLONG when = 0;
    };
    static std::map<int, Said> said;  // by the officer's object index
    SDK::USWATManager* manager = Manager(world);
    if (!manager) return;
    const ULONGLONG now = GetTickCount64();
    for (Officer* officer : manager->SwatAI) {
        if (!game::IsAlive(officer)) continue;
        SDK::ASWATController* controller = Controller(officer);
        SDK::UBaseActivity* activity = controller ? controller->CurrentActivity : nullptr;
        if (!game::IsAlive(activity) || !game::IsA(activity, SDK::UTeamBreachAndClearActivity::StaticClass())) {
            if (said.erase(officer->Index)) {
                Log("Breach: %s is done with it, now on %s", game::Name(officer).c_str(),
                    game::IsAlive(activity) ? game::ClassName(activity).c_str() : "nothing");
            }
            continue;
        }
        float apart = -1;
        const std::string state = BreachState(manager, activity, officer, apart);
        Said& last = said[officer->Index];
        if (state == last.state && now - last.when < kBreachRepeat) continue;
        Log("Breach: %s %s%.0f cm to go: %s", game::Name(officer).c_str(), state == last.state ? "still " : "", apart,
            state.c_str());
        last = {state, now};
    }
}

void Frame(SDK::UWorld* world) {
    static ULONGLONG next = 0;
    static bool faulted = false;  // only a log: it stops, and nothing else does
    if (faulted || !Cfg().log || GetTickCount64() < next || !Active()) return;
    next = GetTickCount64() + kBreachLook;
    __try {
        WatchBreach(world);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        faulted = true;
        Log("Breach: a fault while looking at one; not looked at again");
    }
}

std::vector<std::string> Report(SDK::UWorld* world) {
    std::vector<std::string> out;
    SDK::USWATManager* manager = Manager(world);
    if (!manager) return out;
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(manager);
    for (Officer* officer : manager->SwatAI) {
        if (!game::IsAlive(officer)) continue;
        const neoai::Vec3 at = game::Location(officer);
        SDK::ASWATController* controller = Controller(officer);
        const SDK::UBaseActivity* activity = controller ? controller->CurrentActivity : nullptr;
        if (!game::IsAlive(activity)) activity = nullptr;
        std::string goal = "-", state = "-";
        if (activity && activity->Class && activity->Class->Size >= static_cast<int>(kActivityTeamState + 8)) {
            goal = Where(VectorAt(activity, kActivityGoal));
            if (game::IsA(activity, SDK::UTeamBaseActivity::StaticClass())) {
                const auto* data = Read<const std::uint8_t*>(activity, kActivityTeamState);
                // "team": the order is their team's, and its data in the manager. "own": it was given
                // to them, or to some of the team, and has data of its own (orders.cpp).
                if (data) state = data >= bytes && data < bytes + 0xD18 ? "team" : "own";
            }
        }
        const SDK::UObject* search = controller ? Read<SDK::UObject*>(controller, kSearchActivity) : nullptr;
        int securables = -1, roomOnly = 0;
        std::string target = "-";
        if (game::IsAlive(search)) {
            securables = Read<std::int32_t>(search, kSearchCount);
            roomOnly = Read<std::uint8_t>(search, kSearchRoomOnly);
            const auto* object = Read<const SDK::UObject*>(search, kSearchTarget);
            if (game::IsAlive(object)) target = game::Name(object);
        }
        const SDK::UObject* held = officer->GetEquippedItem();
        // Path following: 0 idle, 1 waiting, 2 paused, 3 moving.
        const int walking = controller ? static_cast<int>(controller->GetMoveStatus()) : -1;
        const SDK::FVector velocity = officer->GetVelocity();
        const std::string inside = Inside(world, officer);
        const OrderNumbers on = OrderOf(activity);
        char line[1024];
        snprintf(line, sizeof line,
                 "name=%s team=%d alone=%d pos=%s room=%d held=%s activity=%s queued=%d goal=%s order=%s "
                 "securables=%d target=%s roomonly=%d clear=%s move=%d speed=%.0f inside=%s "
                 "number=%08x slot=%d arrived=%d count=%d listed=%d entering=%d status=%d stack=%.0f door=%.0f",
                 game::Name(officer).c_str(), static_cast<int>(officer->GetTeam()),
                 static_cast<int>(g_orders.Alone(Id(officer))),
                 Where(at).c_str(), rooms::RoomOf(world, at),
                 game::IsAlive(held) ? game::ClassName(held).c_str() : "-",
                 activity ? game::ClassName(activity).c_str() : "-", controller ? controller->ActivityQueue.Num() : 0,
                 goal.c_str(), state.c_str(), securables, target.c_str(), roomOnly,
                 Clearing(activity, officer).c_str(), walking, std::hypot(velocity.X, velocity.Y), inside.c_str(),
                 on.number, on.slot, on.arrived, on.count, on.listed, on.entering, on.status, on.stack, on.door);
        out.push_back(line);
    }
    return out;
}

// Whether the game would have `actor` secured, and whether it has been, if it is a T.
template <class T>
bool Securable(SDK::AActor* actor, int& can, int& done) {
    if (!game::IsA(actor, T::StaticClass())) return false;
    const auto* object = static_cast<T*>(actor);
    can = object->CanBeSecured();
    done = object->IsSecured();
    return true;
}

std::vector<std::string> Securables(SDK::UWorld* world) {
    std::vector<std::string> out;
    SDK::AReadyOrNotGameState* state = game::GameState(world);
    if (!state) return out;
    for (SDK::AActor* actor : state->AllSecurables) {
        if (!game::IsAlive(actor)) continue;
        const neoai::Vec3 at = game::Location(actor);
        int arrested = 0, down = 0;
        if (game::IsA(actor, SDK::AReadyOrNotCharacter::StaticClass())) {
            auto* character = static_cast<SDK::AReadyOrNotCharacter*>(actor);
            arrested = character->IsArrested();
            down = character->IsDeadOrUnconscious() ? 2 : character->IsIncapacitated() ? 1 : 0;
        }
        int can = -1, done = -1;
        Securable<SDK::ABaseItem>(actor, can, done) || Securable<SDK::ACyberneticCharacter>(actor, can, done) ||
            Securable<SDK::AThrownEvidenceActor>(actor, can, done) ||
            Securable<SDK::ACollectedEvidenceActor>(actor, can, done) ||
            Securable<SDK::ACoverLandmark>(actor, can, done);
        char line[320];
        snprintf(line, sizeof line, "name=%s class=%s arrested=%d down=%d can=%d done=%d room=%d pos=%s",
                 game::Name(actor).c_str(), game::ClassName(actor).c_str(), arrested, down, can, done,
                 rooms::RoomOf(world, at), Where(at).c_str());
        out.push_back(line);
    }
    return out;
}

std::vector<std::string> Openings(SDK::UWorld* world) {
    std::vector<std::string> out;
    SDK::TArray<SDK::AActor*> found;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::ADoorwayWithoutDoor::StaticClass(), &found);
    for (SDK::AActor* actor : found) {
        if (!game::IsAlive(actor) || game::IsA(actor, SDK::ADoor::StaticClass())) continue;
        SDK::FVector origin{}, extent{};
        actor->GetActorBounds(false, &origin, &extent, false);
        const neoai::Vec3 forward = game::Forward(actor);
        char line[256];
        snprintf(line, sizeof line, "id=%d pos=%s forward=%.2f,%.2f extent=%.0f,%.0f,%.0f", actor->Index,
                 Where(game::ToCore(origin)).c_str(), forward.x, forward.y, extent.X, extent.Y, extent.Z);
        out.push_back(line);
    }
    return out;
}

std::vector<std::string> Looked(SDK::UWorld* world) {
    auto* pawn = SDK::UGameplayStatics::GetPlayerPawn(world, 0);
    if (!game::IsAlive(pawn) || !game::IsA(pawn, SDK::APlayerCharacter::StaticClass())) return {};
    const auto* widget = static_cast<SDK::APlayerCharacter*>(pawn)->SwatCommandWidget;
    if (!game::IsAlive(widget)) return {};
    const SDK::FHitResult& hit = widget->ContextualData1;
    const SDK::UPrimitiveComponent* component = hit.Component.Get();
    char line[512];
    snprintf(line, sizeof line, "at=%s normal=%.2f,%.2f,%.2f sent=%s what=%s",
             Where(game::ToCore(hit.Location)).c_str(), hit.ImpactNormal.X, hit.ImpactNormal.Y, hit.ImpactNormal.Z,
             Where(game::ToCore(widget->LastExecutedCommandContextualData.Location)).c_str(),
             game::IsAlive(component) && game::IsAlive(component->GetOwner())
                 ? (game::ClassName(component->GetOwner()) + "/" + game::Name(component)).c_str()
                 : "nothing");
    return {line};
}

std::vector<std::string> ClearPoints(SDK::UWorld* world, int door) {
    std::vector<std::string> out;
    SDK::TArray<SDK::AActor*> found;
    SDK::UGameplayStatics::GetAllActorsOfClass(world, SDK::ADoor::StaticClass(), &found);
    for (SDK::AActor* actor : found) {
        if (!game::IsAlive(actor) || actor->Index != door) continue;
        auto* d = static_cast<SDK::ADoor*>(actor);
        const struct {
            const char* set;
            const SDK::TArray<SDK::FClearPoint>& points;
        } sets[] = {{"frontleft", d->FrontLeftClearPoints},
                    {"frontright", d->FrontRightClearPoints},
                    {"backleft", d->BackLeftClearPoints},
                    {"backright", d->BackRightClearPoints}};
        for (const auto& s : sets) {
            for (const SDK::FClearPoint& point : s.points) {
                const neoai::Vec3 at = game::ToCore(point.Location);
                // The room is that of somebody standing there.
                char line[160];
                snprintf(line, sizeof line, "set=%s stage=%d los=%d room=%d pos=%s", s.set, point.Stage,
                         point.bHasLineOfSightToDoor ? 1 : 0, rooms::RoomOf(world, {at.x, at.y, at.z + 90}),
                         Where(at).c_str());
                out.push_back(line);
            }
        }
    }
    return out;
}

}  // namespace mod::officers
