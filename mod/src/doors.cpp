#include "doors.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <unordered_set>
#include <vector>

#include <neoai/door.h>

#include "config.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "natives.h"
#include "parts.h"
#include "sdk.h"

namespace mod::doors {
namespace {

// ADoor: the angle the leaf is swinging to (GetTargetAngle), which the SDK does not name.
constexpr std::uintptr_t kTargetAngle = 0x87C;
// What the leaf keeps off the player beyond their capsule, or the game takes them to be in
// its way and shuts the door again. cm.
constexpr float kMargin = 10.0f;
constexpr float kFarthestStep = 200.0f;  // cm
constexpr float kStepSpeed = 350.0f;     // cm/s, a quick step back
constexpr float kShortestStep = 0.15f;   // s
constexpr float kShut = 0.5f;            // degrees: a leaf no further round than this is shut

// A door's open or peek spot.
struct Spot {
    SDK::ADoor* door = nullptr;
    SDK::UInteractableComponent* comp = nullptr;
    bool peek = false;
    bool both = false;  // of a double door: both leaves move
};

// A component kept across frames.
struct Kept {
    SDK::UInteractableComponent* comp = nullptr;
    int index = -1;

    bool Alive() const { return comp && game::IsAlive(comp, index); }
    void Keep(SDK::UInteractableComponent* c) {
        comp = c;
        index = c->Index;
    }
};

struct Press {
    Kept on;
    void* useable = nullptr;
    neoai::door::Stroke stroke;
    bool checks = false;    // the game offers Check Lock here, which a double tap asks for
    bool stepping = false;  // held long enough, and getting out of the way
    neoai::Vec3 step;
    float stepped = 0;  // share of it taken
    float seconds = 0;  // it takes
    double since = 0;
    float fill = 0;  // of the prompt's ring
};

// A leaf the player's own pull peek left ajar, for as long as it stays so.
struct Ajar {
    SDK::ADoor* door = nullptr;
    int index = -1;
    float angle = 0;  // the pull's: its sign is the way the leaf went
};

Press g_press;
std::vector<Ajar> g_ajar;
Kept g_lined;    // the spot whose fourth line is on show
Kept g_doubled;  // the panel whose Check Lock line says a double tap
std::unordered_set<const void*> g_closeWorded;  // the spots whose fourth line says Close Door

SDK::APlayerCharacter* Player(SDK::UWorld* world) {
    SDK::APawn* pawn = world ? SDK::UGameplayStatics::GetPlayerPawn(world, 0) : nullptr;
    return game::IsAlive(pawn) && game::IsA(pawn, SDK::APlayerCharacter::StaticClass())
               ? static_cast<SDK::APlayerCharacter*>(pawn)
               : nullptr;
}

bool SpotOf(SDK::UObject* object, Spot& spot) {
    if (!game::IsAlive(object) || !game::IsA(object, SDK::UInteractableComponent::StaticClass())) return false;
    auto* comp = static_cast<SDK::UInteractableComponent*>(object);
    SDK::AActor* owner = comp->GetOwner();
    if (!game::IsAlive(owner) || !game::IsA(owner, SDK::ADoor::StaticClass())) return false;
    auto* door = static_cast<SDK::ADoor*>(owner);
    spot.door = door;
    spot.comp = comp;
    spot.peek = comp == door->DoorPushInteractableComp || comp == door->DoorSublinkPushInteractableComp;
    spot.both = comp == door->DoorSublinkOpenInteractableComp || comp == door->DoorSublinkPushInteractableComp;
    return spot.peek || spot.both || comp == door->DoorOpenInteractableComp;
}

SDK::ADoor* Other(const Spot& spot) {
    SDK::ADoor* other = spot.both ? spot.door->DriveSubDoor : nullptr;
    return game::IsAlive(other) ? other : nullptr;
}

// Locked, known to the player or not.
bool Locked(const Spot& spot) {
    SDK::ADoor* other = Other(spot);
    return spot.door->IsLocked() || (other && other->IsLocked());
}

float& Target(SDK::ADoor* door) {
    return *reinterpret_cast<float*>(reinterpret_cast<std::uint8_t*>(door) + kTargetAngle);
}

// Not shut since, opened wide or swung across: a shove that moves it a little does not count.
bool StillAjar(const Ajar& a) {
    if (!game::IsAlive(a.door, a.index)) return false;
    const float target = Target(a.door);
    return target * a.angle > 0 && std::fabs(target) <= std::fabs(a.door->IncrementAngle) + 0.5f;
}

// The spot's leaves stand as the player's pull peek left them: at least one ajar by it, and any
// other shut.
bool PulledAjar(const Spot& spot) {
    bool pulled = false;
    for (SDK::ADoor* leaf : {spot.door, Other(spot)}) {
        if (!leaf) continue;
        if (std::any_of(g_ajar.begin(), g_ajar.end(),
                        [leaf](const Ajar& a) { return a.door == leaf && StillAjar(a); })) {
            pulled = true;
        } else if (Target(leaf) != 0) {
            return false;
        }
    }
    return pulled;
}

bool IsName(const SDK::FName& name, const wchar_t* text) { return name == game::MakeName(text); }

// The second line of a single door's panel is the game's Check Lock, a hold, which the mod
// words as a double tap while the pull is on.
bool CheckLine(const Spot& spot) {
    if (spot.comp != spot.door->DoorPushInteractableComp) return false;
    const SDK::FPlayerActionPromptSlot& slot = spot.comp->ActionSlot2;
    return IsName(slot.InputActionName, L"Use") &&
           (slot.InputEvent == SDK::EInputEvent::IE_Repeat || slot.InputEvent == SDK::EInputEvent::IE_DoubleClick);
}

// The game offers to check the lock here: a door whose lock nobody knows.
bool LockChecks(const Spot& spot) { return CheckLine(spot) && spot.comp->ActionSlot2.bCondition; }

// The fourth line of a door's prompt is the mod's: the game fills three at most.
bool LineFree(const SDK::FPlayerActionPromptSlot& slot) {
    return slot.InputActionName.IsNone() ||
           (slot.InputEvent == SDK::EInputEvent::IE_Repeat && IsName(slot.InputActionName, L"Use"));
}

neoai::door::Offering Read(const Spot& spot, SDK::APlayerCharacter* player, bool changing) {
    neoai::door::Offering o;
    const Config& cfg = Cfg();
    SDK::ADoor* door = spot.door;
    o.enabled = changing && cfg.doorPull && LineFree(spot.comp->ActionSlot4);
    if (!o.enabled) return o;
    SDK::UBleedComponent* bleed = player->BleedComponent;
    o.bandageDue = game::IsAlive(bleed) && bleed->IsBleeding() && bleed->BandageCount != 0;
    SDK::ADoor* other = Other(spot);
    o.oneWay = door->bOneWay || (other && other->bOneWay);
    if (spot.peek) {
        // A second peek shuts the door again, whatever the prompt calls it.
        o.pressOpens = door->CanPeekDoor(player) && door->CanOpenDoor(player) && door->CanPushDoor(player) &&
                       !door->IsOpen() && std::fabs(Target(door)) < std::fabs(door->IncrementAngle) / 2;
    } else {
        const bool opens = door->CanOpenDoor(player);
        const bool closes = door->CanCloseDoor(player);
        o.pressOpens = opens && !closes;
        // Pulled ajar, the press closes it as the game has it and the hold opens it the rest of
        // the way. From the other side the prompt is Open, and the pull is the ordinary one.
        o.pulledAjar = opens && closes && PulledAjar(spot);
        // Ajar away from them, as a peek leaves it: the game has Open to give and no Close.
        o.pushedAjar = o.pressOpens && (std::fabs(Target(door)) > kShut ||
                                        (other && std::fabs(Target(other)) > kShut));
    }
    return o;
}

// How far round the panel is, degrees, the way the level turns.
float Opened(SDK::ADoor* door) {
    const SDK::FVector scale = door->GetActorScale3D();
    const float open = static_cast<float>(door->DoorStatic->RelativeRotation.Yaw);
    return scale.X * scale.Y < 0 ? -open : open;  // a mirrored door turns the other way
}

neoai::Vec3 Turned(const neoai::Vec3& at, const neoai::Vec3& hinge, float degrees) {
    const float turn = degrees / 57.29578f;
    const float x = at.x - hinge.x, y = at.y - hinge.y;
    return {hinge.x + x * std::cos(turn) - y * std::sin(turn), hinge.y + x * std::sin(turn) + y * std::cos(turn),
            hinge.z};
}

// The middle of the panel, where it is now: its mesh's, or the doorway's swung round with it
// where the panel has no mesh of its own to ask.
neoai::Vec3 PanelMiddle(SDK::ADoor* door) {
    SDK::UStaticMeshComponent* panel = door->DoorStatic;
    if (!game::IsAlive(panel)) return game::ToCore(door->GetDoorMidLocation());
    if (game::IsAlive(panel->StaticMesh)) {
        return game::ToCore(SDK::UKismetMathLibrary::TransformLocation(panel->K2_GetComponentToWorld(),
                                                                       panel->StaticMesh->GetBounds().Origin));
    }
    return Turned(game::ToCore(door->GetDoorMidLocation()), game::ToCore(panel->K2_GetComponentLocation()),
                  Opened(door));
}

// The leaf as it stands closed: hinged where the panel turns, and lying towards its middle
// once turned back by how far it is open.
neoai::door::Leaf LeafOf(SDK::ADoor* door, const neoai::Vec3& player) {
    SDK::UStaticMeshComponent* panel = door->DoorStatic;
    if (!game::IsAlive(panel)) return {};
    const neoai::Vec3 hinge = game::ToCore(panel->K2_GetComponentLocation());
    return neoai::door::MakeLeaf(hinge, Turned(PanelMiddle(door), hinge, -Opened(door)), player);
}

std::vector<neoai::door::Leaf> Leaves(const Spot& spot, const neoai::Vec3& player) {
    std::vector<neoai::door::Leaf> leaves{LeafOf(spot.door, player)};
    if (SDK::ADoor* other = Other(spot)) leaves.push_back(LeafOf(other, player));
    return leaves;
}

float Degrees(const Spot& spot) {
    return std::fabs(spot.peek ? spot.door->IncrementAngle : spot.door->MaxOpenClose);
}

float Room(const SDK::APlayerCharacter* player) {
    const float radius = game::IsAlive(player->CapsuleComponent) ? player->CapsuleComponent->GetScaledCapsuleRadius()
                                                                  : 34.0f;
    return radius + kMargin;
}

// The game's own press, seen by the mod's hooks as any press is.
void Stock(SDK::APlayerCharacter* player) {
    struct Call {
        void* useable;
        SDK::AActor* who;
        SDK::UObject* comp;
    } call{g_press.useable, player, g_press.on.comp};
    AsTheGame(
        [](void* context) {
            auto* c = static_cast<Call*>(context);
            Interact(c->useable, c->who, c->comp);
        },
        &call);
}

// The peek the game gives a quick press at a panel whose lock can be checked: its press itself
// only starts timing the key towards the check, and the key is up by now or taken by the pull.
void Peek(SDK::ADoor* door, SDK::APlayerCharacter* player) {
    struct Call {
        SDK::ADoor* door;
        SDK::APlayerCharacter* by;
    } call{door, player};
    AsTheGame(
        [](void* context) {
            auto* c = static_cast<Call*>(context);
            c->door->PeekDoor(c->by, c->door->IncrementAngle, true);
        },
        &call);
}

void AsAPress(const Spot& spot, SDK::APlayerCharacter* player) {
    if (g_press.checks) Peek(spot.door, player);
    else Stock(player);
}

// What the game does once the key has been held at the panel: its next tick of the door finds
// the time run out and checks the lock.
void CheckLock(const Spot& spot) {
    if (!LockChecks(spot)) return;
    spot.door->bHeldPushDoor = true;
    spot.door->PushDoorHoldTime = 100.0f;  // well past the game's 0.45
    Log("Doors: double tap; the lock is checked");
}

// The game opens or peeks the door as for a press, which is away from the player; the angle
// it chose is then turned about, before the leaf has moved. On a door pulled ajar the press
// would close it, and the leaf is sent on the way it stands instead.
void Pull(const Spot& spot, SDK::APlayerCharacter* player) {
    const bool onward = Read(spot, player, true).pulledAjar;
    SDK::ADoor* const leaves[] = {spot.door, Other(spot)};
    float before[2] = {};
    for (int i = 0; i < 2; ++i) {
        if (leaves[i]) before[i] = Target(leaves[i]);
    }
    const neoai::Vec3 at = game::Location(player);
    const float room = neoai::door::RoomToSwing(Leaves(spot, at), at, Degrees(spot), Room(player));
    // A press where the lock can be checked would only start that: the peek is asked for itself,
    // and finds a locked door locked without moving it.
    if (LockChecks(spot)) Peek(spot.door, player);
    else Stock(player);
    for (int i = 0; i < 2; ++i) {
        if (!leaves[i]) continue;
        const float after = Target(leaves[i]);
        if (std::fabs(after - leaves[i]->GetTargetAngle()) > 0.01f) {
            LogAlways("Doors: the door's target angle is not where it is expected; left as the game has it");
            return;
        }
        float turned = 0;
        if (onward) {
            if (after == before[i]) continue;  // the game left it: nothing of ours
            turned = neoai::door::Onward(before[i], leaves[i]->MaxOpenClose, room);
            if (turned == after) continue;
        } else {
            turned = neoai::door::Towards(before[i], after);
            if (turned == after) continue;  // locked, wedged or closing: nothing of ours
            turned = std::copysign(std::min(std::fabs(turned), room), turned);
        }
        Target(leaves[i]) = turned;
        if (spot.peek) {
            std::erase_if(g_ajar, [&](const Ajar& a) { return a.door == leaves[i]; });
            g_ajar.push_back({leaves[i], leaves[i]->Index, turned});
        }
        Log("Doors: %s pulled %s: target %.0f in place of %.0f", game::Name(leaves[i]).c_str(),
            spot.peek ? "for a peek" : "open", turned, after);
    }
}

// The game's own closing, as the player's. The leaf comes no nearer than its frame, so there
// is nothing to step out of.
void Shut(const Spot& spot, SDK::APlayerCharacter* player) {
    for (SDK::ADoor* leaf : {spot.door, Other(spot)}) {
        if (!leaf || std::fabs(Target(leaf)) <= kShut) continue;
        struct Call {
            SDK::ADoor* door;
            SDK::APlayerCharacter* by;
        } call{leaf, player};
        AsTheGame(
            [](void* context) {
                auto* c = static_cast<Call*>(context);
                c->door->CloseDoor(c->by, false, true);
            },
            &call);
        Log("Doors: %s closed from ajar", game::Name(leaf).c_str());
    }
}

// The hold has been long enough: out of the leaf's way first, then the pull.
void Begin(SDK::UWorld* world, const Spot& spot, SDK::APlayerCharacter* player) {
    const neoai::Vec3 at = game::Location(player);
    const std::vector<neoai::door::Leaf> leaves = Leaves(spot, at);
    neoai::Vec3 step{};
    // No step for a door that will not come.
    if (Cfg().doorStepBack && !Locked(spot)) {
        step = neoai::door::StepClear(leaves, at, Degrees(spot), Room(player), kFarthestStep);
    }
    const float length = std::hypot(step.x, step.y);
    if (length < 1.0f) {
        Pull(spot, player);
        g_press = {};
        return;
    }
    Log("Doors: %.0f cm out of the leaf's way first", length);
    g_press.stepping = true;
    g_press.step = step;
    g_press.stepped = 0;
    g_press.seconds = std::max(kShortestStep, length / kStepSpeed);
    g_press.since = game::Time(world);
}

void Step(SDK::UWorld* world, SDK::APlayerCharacter* player) {
    const float share = std::clamp(static_cast<float>((game::Time(world) - g_press.since) / g_press.seconds), 0.0f, 1.0f);
    const float more = share - g_press.stepped;
    g_press.stepped = share;
    // Swept, so that walls and people stop it.
    const neoai::Vec3 by{g_press.step.x * more, g_press.step.y * more, 0};
    SDK::FHitResult hit{};
    player->K2_AddActorWorldOffset(game::ToGame(by), true, &hit, false);
    if (share < 1.0f) return;
    Spot spot;
    if (SpotOf(g_press.on.comp, spot)) {
        const neoai::door::Offering o = Read(spot, player, true);
        if (Offered(o) && !o.pushedAjar) Pull(spot, player);
    }
    g_press = {};
}

void Answer(SDK::UWorld* world, SDK::APlayerCharacter* player, bool changing) {
    Spot spot;
    if (!g_press.on.Alive() || !SpotOf(g_press.on.comp, spot)) {
        g_press = {};
        return;
    }
    if (g_press.stepping) {
        Step(world, player);
        return;
    }
    const Config& cfg = Cfg();
    const neoai::door::StrokeTimes times{cfg.doorHoldSeconds, g_press.checks ? cfg.doorTapSeconds : 0.0f};
    const float held = player->HoldingUseTime;
    const neoai::door::Offering offering = Read(spot, player, changing);
    const bool offered = Offered(offering);
    const bool first = !g_press.stroke.released;
    switch (neoai::door::StrokeStep(g_press.stroke, player->bHoldingUse, player->LastInteractableComponent == spot.comp,
                                    held, game::Time(world), times)) {
        case neoai::door::Use::Waiting:
            // The ring fills towards the hold only: a second tap is not one.
            g_press.fill = offered && first && player->bHoldingUse ? std::clamp(held / times.hold, 0.0f, 1.0f) : 0.0f;
            if (offered) spot.comp->CurrentProgress = g_press.fill;
            return;
        case neoai::door::Use::Press:
            if (g_press.stroke.released) {
                Log("Doors: no second tap %.2f s after the first; a press", game::Time(world) - g_press.stroke.since);
            }
            AsAPress(spot, player);
            break;
        case neoai::door::Use::Hold:
            g_press.fill = 0;
            spot.comp->CurrentProgress = 0;
            // No hold of ours here (a one-way frame, say), switched off, or the door taken in
            // hand by another since: the press it was.
            if (offered && offering.pushedAjar) {
                Shut(spot, player);
                break;
            }
            if (offered) {
                Begin(world, spot, player);
                return;
            }
            AsAPress(spot, player);
            break;
        case neoai::door::Use::DoubleTap:
            CheckLock(spot);
            break;
        case neoai::door::Use::Dropped:
            break;
    }
    spot.comp->CurrentProgress = 0;
    g_press = {};
}

// The line's own words, written when they change: the component owns the text from then on.
// The game puts "HOLD <key> TO" in front, with the key the player has bound, as for its own
// lines. False when a line already worded now says something else.
bool Write(const Spot& spot, bool closes) {
    SDK::FPlayerActionPromptSlot& slot = spot.comp->ActionSlot4;
    const bool written = !slot.InputActionName.IsNone();
    if (written && g_closeWorded.contains(spot.comp) == closes) return true;
    // The strings are made by the game, which will free what the component holds with it.
    slot.ActionText = SDK::UKismetTextLibrary::Conv_StringToText(
        SDK::FString(closes ? L"Close Door" : spot.peek ? L"Pull Door Ajar" : L"Pull Door Open"));
    if (closes) g_closeWorded.insert(spot.comp);
    else g_closeWorded.erase(spot.comp);
    if (written) return false;
    const SDK::FPlayerActionPromptSlot& press = spot.peek ? spot.comp->ActionSlot1 : spot.comp->ActionSlot2;
    slot.InputActionName = game::MakeName(L"Use");
    slot.InputEvent = SDK::EInputEvent::IE_Repeat;
    slot.ColorLabel = SDK::UKismetStringLibrary::Concat_StrStr(press.ColorLabel, SDK::FString(L""));
    return true;
}

// What the prompt's second or fourth line shows: markup taken out, spaces as underscores, "-"
// for nothing. Read off the widget the player sees, for the test stage.
std::string Drawn(SDK::APlayerCharacter* player, SDK::UInteractableComponent* comp, int number) {
    SDK::UPlayerActionPromptWidget* line = nullptr;
    if (comp->bShowActionPromptInWorld) {
        if (auto* icon = comp->IconWidget; game::IsAlive(icon)) {
            line = number == 2 ? icon->PlayerActionPrompt_Widget2 : icon->PlayerActionPrompt_Widget4;
        }
    } else if (auto* hud = player->HumanCharacterWidget_V2; game::IsAlive(hud)) {
        line = number == 2 ? hud->PlayerActionText_Slot_2 : hud->PlayerActionText_Slot_4;
    }
    if (!game::IsAlive(line) || !line->IsVisible()) return "-";
    std::string text;
    bool tag = false;
    for (char c : SDK::UKismetTextLibrary::Conv_TextToString(line->GetActionText()).ToString()) {
        if (c == '<') tag = true;
        else if (c == '>') tag = false;
        else if (!tag) text += c == ' ' ? '_' : c;
    }
    return text.empty() ? "-" : text;
}

void Show(SDK::APlayerCharacter* player, bool changing) {
    Spot spot;
    const bool looked = player && SpotOf(player->LastInteractableComponent, spot);
    // Only the panel looked at ever words its Check Lock as a double tap: anything that stops
    // that puts the game's hold back.
    const bool doubled = looked && changing && Cfg().doorPull && CheckLine(spot);
    if (g_doubled.comp && (!doubled || g_doubled.comp != spot.comp)) {
        if (g_doubled.Alive()) g_doubled.comp->ActionSlot2.InputEvent = SDK::EInputEvent::IE_Repeat;
        g_doubled = {};
    }
    if (doubled) {
        spot.comp->ActionSlot2.InputEvent = SDK::EInputEvent::IE_DoubleClick;
        g_doubled.Keep(spot.comp);
    }
    if (g_lined.comp && (!looked || g_lined.comp != spot.comp)) {
        if (g_lined.Alive()) g_lined.comp->ActionSlot4.bCondition = false;
        g_lined = {};
    }
    if (!looked) return;
    const neoai::door::Offering o = Read(spot, player, changing);
    bool show = Offered(o);
    if (show) {
        // New words go up a frame later, so that the prompt draws the line afresh.
        show = Write(spot, o.pushedAjar);
        g_lined.Keep(spot.comp);
    }
    if (g_lined.comp == spot.comp) spot.comp->ActionSlot4.bCondition = show;
}

}  // namespace

void Fill() {
    if (g_press.fill > 0 && g_press.on.Alive()) g_press.on.comp->CurrentProgress = g_press.fill;
}

bool OwnsLine(const void* prompt) {
    return prompt && g_lined.Alive() && static_cast<const void*>(g_lined.comp->IconWidget) == prompt;
}

void Frame(SDK::UWorld* world, bool changing) {
    SDK::APlayerCharacter* player = Player(world);
    if (!player) {
        g_press = {};
        g_lined = {};
        g_doubled = {};
        g_ajar.clear();
        return;
    }
    std::erase_if(g_ajar, [](const Ajar& a) { return !StillAjar(a); });
    if (g_press.on.comp) Answer(world, player, changing);
    Show(player, changing);
}

bool Deferred(void* useable, SDK::AActor* who, SDK::UObject* component, bool changing) {
    SDK::UWorld* world = game::World();
    SDK::APlayerCharacter* player = Player(world);
    if (!player || who != player || !component) return false;
    if (g_press.on.comp && g_press.on.Alive()) {
        // A second key on the same action while the first is being answered, or the second tap.
        if (g_press.on.comp == component) return true;
        // Something else is used while a tap waits for its second: the tap was a press.
        Spot waiting;
        if (g_press.stroke.released && SpotOf(g_press.on.comp, waiting)) AsAPress(waiting, player);
        g_press = {};
    }
    Spot spot;
    if (!SpotOf(component, spot)) return false;
    const bool checks = changing && Cfg().doorPull && LockChecks(spot);
    if (!checks && !Offered(Read(spot, player, changing))) return false;
    // Already up: the game answers on the way up when the hold would dress a wound. Where there
    // is no second tap to wait for, that press is the game's.
    if (!player->bHoldingUse && !checks) return false;
    g_press = {};
    g_press.on.Keep(spot.comp);
    g_press.useable = useable;
    g_press.checks = checks;
    if (!player->bHoldingUse) {
        g_press.stroke.released = true;
        g_press.stroke.since = game::Time(world);
    }
    return true;
}

bool SpotAt(SDK::ADoor* door, const std::string& part, neoai::Vec3& at) {
    SDK::UInteractableComponent* comp = part == "peek"   ? door->DoorPushInteractableComp
                                        : part == "both" ? door->DoorSublinkOpenInteractableComp
                                                         : door->DoorOpenInteractableComp;
    if (!game::IsAlive(comp)) return false;
    at = game::ToCore(comp->K2_GetComponentLocation());
    return true;
}

std::string Status(SDK::UWorld* world, SDK::ADoor* door, bool changing) {
    SDK::APlayerCharacter* player = Player(world);
    if (!player) return "no player";
    const neoai::Vec3 at = game::Location(player);
    Spot spot;
    const bool looked = SpotOf(player->LastInteractableComponent, spot) && spot.door == door;
    neoai::door::Offering o;
    if (looked) o = Read(spot, player, changing);
    const neoai::door::Leaf leaf = LeafOf(door, at);
    const float yaw = game::IsAlive(door->DoorStatic) ? static_cast<float>(door->DoorStatic->RelativeRotation.Yaw) : 0;
    // How far the panel's middle is out of the doorway, towards the player (+) or away, and
    // how much room the open panel leaves them.
    float side = 0, clear = -1;
    const neoai::Vec3 mid = PanelMiddle(door);
    if (leaf.width > 0) {
        side = (mid.x - leaf.hinge.x) * leaf.toward.x + (mid.y - leaf.hinge.y) * leaf.toward.y;
        clear = neoai::door::Clearance({leaf}, at, std::fabs(yaw));
    }
    const std::string drawn = looked ? Drawn(player, spot.comp, 4) : "-";
    const std::string second = looked ? Drawn(player, spot.comp, 2) : "-";
    char text[900];
    std::snprintf(
        text, sizeof text,
        "spot=%s offered=%d opens=%d lockcheck=%d oneway=%d sub=%d line=%d yaw=%.1f target=%.1f max=%.0f inc=%.0f "
        "hinge=%.0f,%.0f mid=%.0f,%.0f width=%.0f midside=%.0f clear=%.0f room=%.0f pos=%.0f,%.0f,%.0f locked=%d "
        "open=%d lockable=%d known=%d slot4=%d progress=%.2f down=%d trap=%d wedge=%d broken=%d drawn2=%.60s "
        "drawn=%.60s",
        !looked ? "none" : spot.peek ? "peek" : "open", static_cast<int>(looked && Offered(o)),
        static_cast<int>(o.pressOpens), static_cast<int>(looked && LockChecks(spot)), static_cast<int>(door->bOneWay),
        game::IsAlive(door->DriveSubDoor) ? door->DriveSubDoor->Index : 0,
        static_cast<int>(looked && spot.comp->ActionSlot4.bCondition), yaw, Target(door), door->MaxOpenClose,
        door->IncrementAngle, leaf.hinge.x, leaf.hinge.y, mid.x, mid.y, leaf.width, side, clear, Room(player), at.x,
        at.y, at.z, static_cast<int>(door->IsLocked()), static_cast<int>(door->IsOpen()),
        static_cast<int>(door->DoorData.bLockable), static_cast<int>(door->bSWATKnowsLockState),
        static_cast<int>(looked ? !LineFree(spot.comp->ActionSlot4) : 0),
        looked ? spot.comp->CurrentProgress : 0.0f, static_cast<int>(player->bHoldingUse),
        static_cast<int>(door->GetAttachedTrap() != nullptr), static_cast<int>(door->GetAttachedWedge() != nullptr),
        static_cast<int>(door->IsDoorBroken()), second.c_str(), drawn.c_str());
    return text;
}

}  // namespace mod::doors
