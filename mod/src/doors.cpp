#include "doors.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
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
    bool stepping = false;  // held long enough, and getting out of the way
    neoai::Vec3 step;
    float stepped = 0;  // share of it taken
    float seconds = 0;  // it takes
    double since = 0;
    float fill = 0;  // of the prompt's ring
};

Press g_press;
Kept g_lined;  // the spot whose fourth line is on show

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

bool IsName(const SDK::FName& name, const wchar_t* text) { return name == game::MakeName(text); }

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
    o.overLockCheck = cfg.doorOverLockCheck;
    // A hold the game itself answers here: Check Lock, on a door whose lock nobody knows.
    for (const auto* slot : {&spot.comp->ActionSlot1, &spot.comp->ActionSlot2, &spot.comp->ActionSlot3}) {
        if (slot->InputEvent == SDK::EInputEvent::IE_Repeat && slot->bCondition) o.lockCheck = true;
    }
    SDK::UBleedComponent* bleed = player->BleedComponent;
    o.bandageDue = game::IsAlive(bleed) && bleed->IsBleeding() && bleed->BandageCount != 0;
    SDK::ADoor* other = Other(spot);
    o.oneWay = door->bOneWay || (other && other->bOneWay);
    if (spot.peek) {
        // A second peek shuts the door again, whatever the prompt calls it.
        o.pressOpens = door->CanPeekDoor(player) && door->CanOpenDoor(player) && door->CanPushDoor(player) &&
                       !door->IsOpen() && std::fabs(Target(door)) < std::fabs(door->IncrementAngle) / 2;
    } else {
        o.pressOpens = door->CanOpenDoor(player) && !door->CanCloseDoor(player);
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

// The game opens or peeks the door as for a press, which is away from the player; the angle
// it chose is then turned about, before the leaf has moved.
void Pull(const Spot& spot, SDK::APlayerCharacter* player) {
    SDK::ADoor* const leaves[] = {spot.door, Other(spot)};
    float before[2] = {};
    for (int i = 0; i < 2; ++i) {
        if (leaves[i]) before[i] = Target(leaves[i]);
    }
    const neoai::Vec3 at = game::Location(player);
    const float room = neoai::door::RoomToSwing(Leaves(spot, at), at, Degrees(spot), Room(player));
    bool lockCheck = false;
    for (const auto* slot : {&spot.comp->ActionSlot1, &spot.comp->ActionSlot2, &spot.comp->ActionSlot3}) {
        if (slot->InputEvent == SDK::EInputEvent::IE_Repeat && slot->bCondition) lockCheck = true;
    }
    if (spot.peek && lockCheck && !Locked(spot)) {
        // A press here would start the lock check: the peek is asked for itself. A locked
        // door is left to the press, which finds that out.
        struct Call {
            SDK::ADoor* door;
            SDK::APlayerCharacter* by;
        } call{spot.door, player};
        AsTheGame(
            [](void* context) {
                auto* c = static_cast<Call*>(context);
                c->door->PeekDoor(c->by, c->door->IncrementAngle, true);
            },
            &call);
    } else {
        Stock(player);
    }
    for (int i = 0; i < 2; ++i) {
        if (!leaves[i]) continue;
        const float after = Target(leaves[i]);
        if (std::fabs(after - leaves[i]->GetTargetAngle()) > 0.01f) {
            Log("Doors: the door's target angle is not where it is expected; left as the game has it");
            return;
        }
        float turned = neoai::door::Towards(before[i], after);
        if (turned == after) continue;  // locked, wedged or closing: nothing of ours
        turned = std::copysign(std::min(std::fabs(turned), room), turned);
        Target(leaves[i]) = turned;
        Log("Doors: %s pulled %s: target %.0f in place of %.0f", game::Name(leaves[i]).c_str(),
            spot.peek ? "for a peek" : "open", turned, after);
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
    if (SpotOf(g_press.on.comp, spot) && Offered(Read(spot, player, true))) Pull(spot, player);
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
    const float needed = Cfg().doorHoldSeconds;
    const float held = player->HoldingUseTime;
    switch (neoai::door::HoldStep(player->bHoldingUse, player->LastInteractableComponent == spot.comp, held, needed)) {
        case neoai::door::Use::Waiting:
            g_press.fill = std::clamp(held / needed, 0.0f, 1.0f);
            spot.comp->CurrentProgress = g_press.fill;
            return;
        case neoai::door::Use::Press:
            Stock(player);
            break;
        case neoai::door::Use::Hold:
            g_press.fill = 0;
            spot.comp->CurrentProgress = 0;
            // Switched off, or the door taken in hand by another since: the press it was.
            if (Offered(Read(spot, player, changing))) {
                Begin(world, spot, player);
                return;
            }
            Stock(player);
            break;
        case neoai::door::Use::Dropped:
            break;
    }
    spot.comp->CurrentProgress = 0;
    g_press = {};
}

// The line's own words, written once: the component owns the text from then on. The game
// puts "HOLD <key> TO" in front, with the key the player has bound, as for its own lines.
void Write(const Spot& spot) {
    SDK::FPlayerActionPromptSlot& slot = spot.comp->ActionSlot4;
    if (!slot.InputActionName.IsNone()) return;
    const SDK::FPlayerActionPromptSlot& press = spot.peek ? spot.comp->ActionSlot1 : spot.comp->ActionSlot2;
    slot.InputActionName = game::MakeName(L"Use");
    slot.InputEvent = SDK::EInputEvent::IE_Repeat;
    // Both strings are made by the game, which will free them with the component.
    slot.ActionText = SDK::UKismetTextLibrary::Conv_StringToText(
        SDK::FString(spot.peek ? L"Pull Door Ajar" : L"Pull Door Open"));
    slot.ColorLabel = SDK::UKismetStringLibrary::Concat_StrStr(press.ColorLabel, SDK::FString(L""));
}

// What the prompt's fourth line shows: markup taken out, spaces as underscores, "-" for
// nothing. Read off the widget the player sees, for the test stage.
std::string Drawn(SDK::APlayerCharacter* player, SDK::UInteractableComponent* comp) {
    SDK::UPlayerActionPromptWidget* line = nullptr;
    if (comp->bShowActionPromptInWorld) {
        if (game::IsAlive(comp->IconWidget)) line = comp->IconWidget->PlayerActionPrompt_Widget4;
    } else if (game::IsAlive(player->HumanCharacterWidget_V2)) {
        line = player->HumanCharacterWidget_V2->PlayerActionText_Slot_4;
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
    if (g_lined.comp && (!looked || g_lined.comp != spot.comp)) {
        if (g_lined.Alive()) g_lined.comp->ActionSlot4.bCondition = false;
        g_lined = {};
    }
    if (!looked) return;
    const bool offered = Offered(Read(spot, player, changing));
    if (offered) {
        Write(spot);
        g_lined.Keep(spot.comp);
    }
    if (g_lined.comp == spot.comp) spot.comp->ActionSlot4.bCondition = offered;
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
        return;
    }
    if (g_press.on.comp) Answer(world, player, changing);
    Show(player, changing);
}

bool Deferred(void* useable, SDK::AActor* who, SDK::UObject* component, bool changing) {
    SDK::APlayerCharacter* player = Player(game::World());
    if (!player || who != player || !component) return false;
    // A second key on the same action while the first is being answered.
    if (g_press.on.comp == component && g_press.on.Alive()) return true;
    // Already up: the game answers on the way up when the hold would dress a wound.
    if (!player->bHoldingUse) return false;
    Spot spot;
    if (!SpotOf(component, spot) || !Offered(Read(spot, player, changing))) return false;
    g_press = {};
    g_press.on.Keep(spot.comp);
    g_press.useable = useable;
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
    const std::string drawn = looked ? Drawn(player, spot.comp) : "-";
    char text[800];
    std::snprintf(
        text, sizeof text,
        "spot=%s offered=%d opens=%d lockcheck=%d oneway=%d sub=%d line=%d yaw=%.1f target=%.1f max=%.0f inc=%.0f "
        "hinge=%.0f,%.0f mid=%.0f,%.0f width=%.0f midside=%.0f clear=%.0f room=%.0f pos=%.0f,%.0f,%.0f locked=%d "
        "open=%d lockable=%d slot4=%d progress=%.2f down=%d trap=%d wedge=%d broken=%d drawn=%.60s",
        !looked ? "none" : spot.peek ? "peek" : "open", static_cast<int>(looked && Offered(o)),
        static_cast<int>(o.pressOpens), static_cast<int>(o.lockCheck), static_cast<int>(door->bOneWay),
        game::IsAlive(door->DriveSubDoor) ? door->DriveSubDoor->Index : 0,
        static_cast<int>(looked && spot.comp->ActionSlot4.bCondition), yaw, Target(door), door->MaxOpenClose,
        door->IncrementAngle, leaf.hinge.x, leaf.hinge.y, mid.x, mid.y, leaf.width, side, clear, Room(player), at.x,
        at.y, at.z, static_cast<int>(door->IsLocked()), static_cast<int>(door->IsOpen()),
        static_cast<int>(door->DoorData.bLockable), static_cast<int>(looked ? !LineFree(spot.comp->ActionSlot4) : 0),
        looked ? spot.comp->CurrentProgress : 0.0f, static_cast<int>(player->bHoldingUse),
        static_cast<int>(door->GetAttachedTrap() != nullptr), static_cast<int>(door->GetAttachedWedge() != nullptr),
        static_cast<int>(door->IsDoorBroken()), drawn.c_str());
    return text;
}

}  // namespace mod::doors
