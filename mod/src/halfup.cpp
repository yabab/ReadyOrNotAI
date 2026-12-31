#include "halfup.h"

#include <unordered_set>

#include "agents.h"
#include "game.h"

namespace mod::halfup {
namespace {

std::unordered_set<const SDK::UObject*> g_worn;  // move style components with ours on
bool g_putting = false;                          // the override being put on is ours

SDK::URoNMoveStyleComponent* StyleOf(const Agent& agent) {
    if (!agent.ai || !game::IsAlive(agent.actor, agent.index) ||
        !game::IsA(agent.actor, SDK::ACyberneticCharacter::StaticClass())) {
        return nullptr;
    }
    SDK::URoNMoveStyleComponent* style = static_cast<SDK::ACyberneticCharacter*>(agent.actor)->MoveStyle;
    return game::IsAlive(style) ? style : nullptr;
}

void Take(SDK::URoNMoveStyleComponent* style) {
    g_worn.erase(style);
    if (style->bIsOverriding) style->ClearOverrideMoveStyle();
}

}  // namespace

bool On(const Agent& agent) {
    auto* style = StyleOf(agent);
    if (!style) return false;
    if (g_worn.count(style) && style->bIsOverriding) return true;
    g_worn.erase(style);
    if (style->bIsOverriding) return false;
    const SDK::FName name = static_cast<SDK::ACyberneticCharacter*>(agent.actor)->MovementStyleData.HesitationMoveStyle;
    if (name.IsNone()) return false;
    g_putting = true;
    style->SetOverrideMoveStyleByName(name);
    g_putting = false;
    if (!style->bIsOverriding) return false;
    g_worn.insert(style);
    return true;
}

void Off(const Agent& agent) {
    auto* style = StyleOf(agent);
    if (style && g_worn.count(style)) Take(style);
}

bool Worn(const Agent& agent) {
    const auto* style = StyleOf(agent);
    return style && g_worn.count(style) && style->bIsOverriding;
}

void StepAside(SDK::UObject* style) {
    if (g_putting || !g_worn.count(style)) return;
    Take(static_cast<SDK::URoNMoveStyleComponent*>(style));
}

void Reset() { g_worn.clear(); }

}  // namespace mod::halfup
