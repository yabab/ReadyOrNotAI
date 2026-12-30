#include "crouch.h"

#include <unordered_map>

#include "agents.h"
#include "config.h"
#include "game.h"
#include "log.h"

namespace mod::crouch {
namespace {

std::unordered_map<const SDK::UObject*, Hold> g_worn;  // move style components with ours on
bool g_putting = false;  // the override being put on is ours (StepAside)
bool g_missing = false;  // said so already, and not to be tried again in this level

SDK::URoNMoveStyleComponent* StyleOf(const Agent& agent) {
    if (!agent.ai || !game::IsA(agent.actor, SDK::ACyberneticCharacter::StaticClass())) return nullptr;
    SDK::URoNMoveStyleComponent* style = static_cast<SDK::ACyberneticCharacter*>(agent.actor)->MoveStyle;
    return game::IsAlive(style) ? style : nullptr;
}

Hold InHand(const Agent& agent) {
    const SDK::ABaseMagazineWeapon* weapon = agent.actor->GetEquippedWeapon();
    if (!game::IsAlive(weapon)) return Hold::None;
    switch (weapon->WeaponType) {
        case SDK::EWeaponType::WT_PistolsLethal:
        case SDK::EWeaponType::WT_PistolsNonLethal: return Hold::Pistol;
        case SDK::EWeaponType::WT_None:
        case SDK::EWeaponType::WT_Unarmed: return Hold::None;
        default: return Hold::Long;
    }
}

// In memory already when there are officers about: their own blueprint uses these.
SDK::UAnimSequence* Load(const wchar_t* path) {
    const auto soft = SDK::UKismetSystemLibrary::MakeSoftObjectPath(SDK::FString(path));
    SDK::UObject* asset = SDK::UKismetSystemLibrary::LoadAsset_Blocking(
        SDK::UKismetSystemLibrary::Conv_SoftObjPathToSoftObjRef(soft));
    return game::IsA(asset, SDK::UAnimSequence::StaticClass()) ? static_cast<SDK::UAnimSequence*>(asset) : nullptr;
}

void Take(SDK::URoNMoveStyleComponent* style) {
    g_worn.erase(style);
    if (style->bIsOverriding) style->ClearOverrideMoveStyle();
}

#define SWAT_ANIMATIONS L"/Game/ReadyOrNot/Animations/TP/swt_base/"
#define TURN(name) SWAT_ANIMATIONS L"turns/" name L"." name

// The style as they now wear it, a copy of the game's row that is theirs alone. The animation
// blueprint takes it over whole when it next sees that the style's name has changed.
bool Fit(SDK::FRoNMovementStyle& worn, Hold hold, SDK::UAimOffsetBlendSpace* aim, SDK::UBlendSpace* aimSpace) {
    if (hold == Hold::Pistol) {
        SDK::UAnimSequence* pose = Load(SWAT_ANIMATIONS L"base_poses/tp_swt_crouch_pis_up_pose.tp_swt_crouch_pis_up_pose");
        if (!pose) return false;
        worn.bUseUpperBodyIdleOverride = true;
        worn.UpperBodyIdleOverride = pose;
        if (worn.IdleData.BaseIdleData.Num() > 0) worn.IdleData.BaseIdleData[0] = pose;
        if (game::IsAlive(aim)) worn.TurnData.AimOffset = aim;
        if (game::IsAlive(aimSpace)) worn.TurnData.AO_BS = aimSpace;
    }
    const auto put = [](SDK::UAnimSequence*& turn, const wchar_t* path) {
        if (SDK::UAnimSequence* crouched = Load(path)) turn = crouched;
    };
    put(worn.TurnData.Turn90_Left, TURN(L"tp_swt_crouch_rif_turn_left_90"));
    put(worn.TurnData.Turn90_Right, TURN(L"tp_swt_crouch_rif_turn_right_90"));
    put(worn.TurnData.Turn180_Left, TURN(L"tp_swt_crouch_rif_turn_left_180"));
    put(worn.TurnData.Turn180_Right, TURN(L"tp_swt_crouch_rif_turn_right_180"));
    return true;
}

}  // namespace

bool On(Agent& agent) {
    auto* style = StyleOf(agent);
    if (!style) return false;
    const Hold hold = InHand(agent);
    const auto worn = g_worn.find(style);
    if (worn != g_worn.end() && worn->second == hold && style->bIsOverriding) return true;
    if (worn != g_worn.end()) Take(style);
    if (!Cfg().crouchAnimation || g_missing || hold == Hold::None || style->bIsOverriding) return false;

    static const SDK::FName kStyle = game::MakeName(L"male01_mlo_rifle_crouch_strafe");
    static const SDK::FName kName = game::MakeName(L"rifle_crouch_strafe");
    SDK::UAimOffsetBlendSpace* aim = style->ActiveMoveStyle.TurnData.AimOffset;
    SDK::UBlendSpace* aimSpace = style->ActiveMoveStyle.TurnData.AO_BS;
    g_putting = true;
    style->SetOverrideMoveStyleByName(kStyle);
    g_putting = false;
    SDK::FRoNMovementStyle& now = style->ActiveMoveStyle;
    if (now.Name != kName || !game::IsAlive(now.StrafeBS) || !Fit(now, hold, aim, aimSpace)) {
        style->ClearOverrideMoveStyle();
        g_missing = true;
        LogAlways("The game's crouched move style is not to be had here: suspects' crouch is made by bending them");
        return false;
    }
    g_worn[style] = hold;
    Log("crouch: %s, the game's own, %s in hand", game::Name(agent.actor).c_str(),
        hold == Hold::Pistol ? "a pistol" : "a long gun");
    return true;
}

void Off(Agent& agent) {
    auto* style = StyleOf(agent);
    if (style && g_worn.count(style)) Take(style);
}

bool Taken(const Agent& agent) {
    const auto* style = StyleOf(agent);
    return style && style->bIsOverriding && !g_worn.count(style);
}

Hold Holding(const Agent& agent) {
    const auto worn = g_worn.find(StyleOf(agent));
    return worn == g_worn.end() ? Hold::None : worn->second;
}

void StepAside(SDK::UObject* style) {
    if (g_putting || !g_worn.count(style)) return;
    Take(static_cast<SDK::URoNMoveStyleComponent*>(style));
}

void Reset() {
    g_worn.clear();
    g_missing = false;
}

}  // namespace mod::crouch
