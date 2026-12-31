#include "overlay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "aimless.h"
#include "body.h"
#include "civilian.h"
#include "ammotypes.h"
#include "config.h"
#include "game.h"
#include "hiding.h"
#include "hunt.h"
#include "log.h"
#include "movement.h"

namespace mod::overlay {
namespace {

constexpr int kMaxLabels = 24;
constexpr double kTextEverySeconds = 0.2;

struct Block {
    SDK::UTextBlock* widget = nullptr;
    int index = -1;
    bool shown = false;
    neoai::ActorId agent = 0;
};

Block g_header;
std::vector<Block> g_labels;
double g_nextText = 0;
bool g_failed = false;

const char* RoleName(neoai::Role role) {
    switch (role) {
        case neoai::Role::Suspect: return "SUSPECT";
        case neoai::Role::Civilian: return "CIVILIAN";
        case neoai::Role::Swat: return "SWAT";
        case neoai::Role::Player: return "PLAYER";
    }
    return "?";
}


// What the gun in hand is like to shoot: how big, how quick to bring round, how it kicks
// and what its selector offers.
void WeaponLine(const Gun& gun, char* out, int size) {
    const neoai::WeaponHandling& h = gun.profile.handling;
    std::string modes;
    if (gun.profile.fireModes & neoai::kSingleFire) modes += "single ";
    if (gun.profile.fireModes & neoai::kBurstFire) modes += "burst ";
    if (gun.profile.fireModes & neoai::kAutoFire) modes += "auto ";
    if (!modes.empty()) modes.pop_back();
    char weight[16] = "";
    if (h.weightKg > 0) snprintf(weight, sizeof weight, " %.1fkg", h.weightKg);
    snprintf(out, static_cast<std::size_t>(size), "\n%s%s reach %.0fcm swing %.2fs kick %.1f [%s]", gun.name.c_str(), weight,
             h.reachCm, h.swingSeconds, h.climbDegrees, modes.c_str());
}

const char* Awareness(const Agent& agent, double now) {
    for (const auto& [id, sight] : agent.sights) {
        if (now - sight.last < 1.0) return "ENGAGED";
    }
    if (now - agent.threatAt < 10.0) return "searching";
    if (agent.memory.Alertness(now) > 0.3f) return "alert";
    return agent.memory.Contacts(now).empty() ? "unaware" : "suspicious";
}

SDK::UGameViewportSubsystem* Viewport() {
    return static_cast<SDK::UGameViewportSubsystem*>(
        SDK::USubsystemBlueprintLibrary::GetEngineSubsystem(SDK::UGameViewportSubsystem::StaticClass()));
}

// Widgets only referenced from here would be collected as garbage; this keeps one for good.
void KeepForever(const SDK::UObject* object) {
    auto* objects = SDK::UObject::GObjects.GetTypedPtr();
    SDK::FUObjectItem* chunk = objects->GetDecrytedObjPtr()[object->Index / SDK::TUObjectArray::ElementsPerChunk];
    SDK::FUObjectItem& item = chunk[object->Index % SDK::TUObjectArray::ElementsPerChunk];
    auto* flags = reinterpret_cast<std::int32_t*>(reinterpret_cast<std::uint8_t*>(&item) + 8);
    *flags |= 1 << 30;  // EInternalObjectFlags::RootSet
}

bool Ready(SDK::UWorld* world, Block& block, float fontSize) {
    if (block.widget && game::IsAlive(block.widget, block.index)) return true;
    block = {};
    if (!game::IsAlive(world->OwningGameInstance)) return false;
    auto* object = SDK::UGameplayStatics::SpawnObject(SDK::UTextBlock::StaticClass(), world->OwningGameInstance);
    if (!object) return false;
    auto* text = static_cast<SDK::UTextBlock*>(object);
    KeepForever(text);
    SDK::FSlateFontInfo font = text->Font;
    font.Size = fontSize;
    text->SetFont(font);
    SDK::FVector2D offset{};
    offset.X = 1;
    offset.Y = 1;
    text->SetShadowOffset(offset);
    SDK::FLinearColor black{};
    black.A = 1;
    text->SetShadowColorAndOpacity(black);
    block.widget = text;
    block.index = text->Index;
    return true;
}

void Show(Block& block, float x, float y, int order) {
    auto* viewport = Viewport();
    if (!viewport) return;
    SDK::FGameViewportWidgetSlot slot{};
    slot.Offsets.Left = x;
    slot.Offsets.top = y;
    slot.Offsets.Right = 900;
    slot.Offsets.bottom = 180;
    slot.ZOrder = order;
    slot.bAutoRemoveOnWorldRemoved = false;
    if (viewport->IsWidgetAdded(block.widget)) {
        viewport->SetWidgetSlot(block.widget, slot);
    } else if (viewport->AddWidget(block.widget, slot)) {
        block.widget->SetVisibility(SDK::ESlateVisibility::HitTestInvisible);
    }
    block.shown = true;
}

void Remove(Block& block) {
    if (!block.shown || !block.widget || !game::IsAlive(block.widget, block.index)) return;
    auto* viewport = Viewport();
    if (viewport && viewport->IsWidgetAdded(block.widget)) viewport->RemoveWidget(block.widget);
    block.shown = false;
}

void SetText(Block& block, const std::string& text) {
    const std::wstring wide(text.begin(), text.end());
    const SDK::FString string(wide.c_str());
    block.widget->SetText(SDK::UKismetTextLibrary::Conv_StringToText(string));
}

void SetColor(Block& block, float r, float g, float b) {
    SDK::FSlateColor color{};
    color.SpecifiedColor.R = r;
    color.SpecifiedColor.G = g;
    color.SpecifiedColor.B = b;
    color.SpecifiedColor.A = 1;
    block.widget->SetColorAndOpacity(color);
}

}  // namespace

std::string Describe(const Agent& agent, double now) {
    char line[200];
    std::string text;
    snprintf(line, sizeof line, "%s %s  %s\n", RoleName(agent.role), neoai::SkillName(agent.skill),
             agent.down ? "down" : agent.compliant ? "compliant" : agent.feigning ? "playing dead" : agent.rising ? "getting up" : Awareness(agent, now));
    text += line;
    const std::string who = identity::Describe(agent);
    if (!who.empty()) text += who + "\n";
    snprintf(line, sizeof line, "stress %.0f%%  morale %.0f%%", agent.stress * 100, agent.morale * 100);
    text += line;
    if (agent.suppression > 0.05f) {
        snprintf(line, sizeof line, "  suppressed %.0f%%", agent.suppression * 100);
        text += line;
    }
    if (agent.aim.target && agent.aim.built > 0) {
        snprintf(line, sizeof line, "  aim %.0f%%", agent.aim.built * 100);
        text += line;
    }
    if (now - agent.duel.dodgedAt < 2.0) {
        snprintf(line, sizeof line, "\ndodging: %s", neoai::DodgeWayName(agent.duel.way));
        text += line;
    }
    const Gun gun = ReadGun(agent, now);
    if (gun.weapon) {
        snprintf(line, sizeof line, "  ammo %d/%d +%d %s", gun.rounds, gun.profile.magazineCapacity, gun.spares,
                 ammotypes::LoadedRow(gun.weapon).c_str());
        text += line;
        WeaponLine(gun, line, sizeof line);
        text += line;
    }
    if (now - agent.chanceAt < 3.0) {
        snprintf(line, sizeof line, "\nhit %.0f%% (believes %.0f%%)  shots %d held %d", agent.trueChance * 100,
                 agent.perceivedChance * 100, agent.fired, agent.held);
        text += line;
        char seen[64];
        body::Describe(agent.look.body, seen, sizeof seen);
        if (now - agent.planAt < 3.0) {
            const char* mode = agent.planMode == neoai::FireMode::Auto    ? "AUTO"
                               : agent.planMode == neoai::FireMode::Burst ? "BURST"
                                                                          : "SINGLE";
            snprintf(line, sizeof line, "\n%s x%d  sees %s", mode, agent.planRounds, seen);
        } else {
            snprintf(line, sizeof line, "\nsees %s", seen);
        }
        text += line;
    } else if (agent.role == neoai::Role::Suspect && agent.surrenderOdds > 0 && !agent.compliant &&
               !agent.surrenderLatched) {
        snprintf(line, sizeof line, "\ngive-up odds, last time %.0f%%  refused %d", agent.surrenderOdds * 100,
                 agent.stand.refused);
        text += line;
    }
    const std::string hiding = hiding::Describe(agent, now);
    if (!hiding.empty()) text += "\n" + hiding;
    if (now - agent.swingAt < 3.0) {
        snprintf(line, sizeof line, "\nswing %.0f%% (believes %.0f%%)  taken %d held %d", agent.swingChance * 100,
                 agent.swingPerceived * 100, agent.swings, agent.swingsHeld);
        text += line;
    }
    const std::string placing = placement::Describe(agent);
    if (!placing.empty()) text += "\n" + placing;
    const std::string hunting = hunt::Describe(agent);
    const std::string searching = hunting.empty() ? search::Describe(agent) : hunting;
    if (!searching.empty()) text += "\n" + searching;
    const std::string pushing = tactics::Describe(agent);
    if (!pushing.empty()) text += "\n" + pushing;
    const std::string lying = ambush::Describe(agent);
    if (!lying.empty()) text += "\n" + lying;
    const std::string wasting = aimless::Describe(agent, now);
    if (!wasting.empty()) text += "\n" + wasting;
    const std::string minding = civilian::Describe(agent);
    if (!minding.empty()) text += "\n" + minding;
    const std::string moving = movement::Describe(agent, now);
    if (!moving.empty()) text += "\n" + moving;
    if (agent.gaveUp) {
        text += agent.compliant ? "\nGAVE UP" : "\ngave up earlier, left to the game (stock AI)";
    } else if (agent.surrenderLatched) {
        text += agent.compliant ? "\nGAVE UP" : "\ngave up earlier, resisting again (stock AI)";
    } else if (now - agent.decisionAt < 3.0) {
        text += "\n" + agent.decision;
    }
    return text;
}

void Hide() {
    Remove(g_header);
    for (Block& label : g_labels) Remove(label);
}

void Update(SDK::UWorld* world, Roster& roster, double now, const std::string& status) {
    if (g_failed) return;
    auto* player = SDK::UGameplayStatics::GetPlayerController(world, 0);
    if (!game::IsAlive(player) || !game::IsAlive(player->Pawn)) {
        Hide();
        return;
    }
    const bool refresh = now >= g_nextText || now + 1.0 < g_nextText;
    if (refresh) g_nextText = now + kTextEverySeconds;

    if (!Ready(world, g_header, 11)) {
        g_failed = true;
        Log("Overlay: could not create a text block; the readout is off");
        return;
    }
    if (refresh || !g_header.shown) SetText(g_header, status);
    Show(g_header, 24, 24, 10000);

    // The nearest AI in front of the camera.
    const Config& cfg = Cfg();
    const neoai::Vec3 eyes = game::Location(player->Pawn);
    std::vector<std::pair<float, Agent*>> nearby;
    for (Agent* agent : roster.All()) {
        if (!agent->ai || agent->down) continue;
        const float distance = game::Distance(eyes, agent->location);
        if (distance <= cfg.overlayRange) nearby.emplace_back(distance, agent);
    }
    std::sort(nearby.begin(), nearby.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    const int wanted = std::clamp(cfg.overlayMaxAgents, 0, kMaxLabels);
    g_labels.resize(kMaxLabels);
    int used = 0;
    std::vector<SDK::FVector2D> placed;  // top left corners of the labels already down
    for (const auto& [distance, agent] : nearby) {
        if (used >= wanted) break;
        neoai::Vec3 above = agent->location;
        above.z += game::Crouched(agent->actor) ? 75.0f : 110.0f;
        SDK::FVector2D screen{};
        if (!SDK::UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(player, game::ToGame(above), &screen,
                                                                             false)) {
            continue;
        }
        const SDK::FVector2D size = SDK::UWidgetLayoutLibrary::GetViewportSize(world);
        const float scale = SDK::UWidgetLayoutLibrary::GetViewportScale(world);
        if (scale > 0 && (screen.X < 0 || screen.Y < 0 || screen.X > size.X / scale || screen.Y > size.Y / scale)) {
            continue;
        }
        Block& label = g_labels[used];
        if (!Ready(world, label, 9)) break;
        if (refresh || label.agent != agent->id || !label.shown) {
            label.agent = agent->id;
            SetText(label, Describe(*agent, now));
            switch (agent->role) {
                case neoai::Role::Suspect: SetColor(label, 1.0f, 0.55f, 0.45f); break;
                case neoai::Role::Civilian: SetColor(label, 1.0f, 0.95f, 0.55f); break;
                default: SetColor(label, 0.55f, 0.8f, 1.0f); break;
            }
        }
        // Nearer characters keep their spot; a label that would print over one moves up.
        constexpr double kWide = 310, kTall = 96;
        SDK::FVector2D at{screen.X - 70, screen.Y - 50};
        for (bool moved = true; moved;) {
            moved = false;
            for (const SDK::FVector2D& other : placed) {
                if (std::abs(at.X - other.X) < kWide && std::abs(at.Y - other.Y) < kTall) {
                    at.Y = other.Y - kTall;
                    moved = true;
                }
            }
        }
        placed.push_back(at);
        Show(label, static_cast<float>(at.X), static_cast<float>(at.Y), 9000 - used);
        ++used;
    }
    for (int i = used; i < kMaxLabels; ++i) Remove(g_labels[i]);
}

}  // namespace mod::overlay
