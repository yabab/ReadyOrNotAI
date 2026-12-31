#include "identity.h"

#include <cstring>

#include "agents.h"
#include "config.h"
#include "game.h"
#include "log.h"
#include "natives.h"

namespace mod::identity {
namespace {

// A spawn point draws one of its entries for each character and keeps a copy of it, unnamed in
// the SDK, which AAISpawn::DoSpawn reads: the roster table at +0x2B8 and the row at +0x2C0.
constexpr std::uintptr_t kDoSpawnRva = 0x4A00D90;
constexpr const char* kDoSpawnBytes =
    "48 89 5C 24 20 55 56 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC B0 01 00 00";
constexpr std::ptrdiff_t kChosenEntry = 0x2B0;
constexpr double kWaitForEntry = 3.0;  // s a spawner may take to be named on whoever it sent

bool Entry(const SDK::FDataTableRowHandle& entry, State& s) {
    const SDK::UObject* table = entry.DataTable;
    if (!game::IsAlive(table) || !game::IsA(table, SDK::UDataTable::StaticClass()) || entry.RowName.IsNone()) {
        return false;
    }
    s.table = game::Name(table);
    s.row = entry.RowName.ToString();
    s.faction = neoai::FactionOf(s.table, s.row);
    return true;
}

// The entry a suspect came from. False while there is no spawn point to ask.
bool ReadEntry(const Agent& agent, State& s) {
    const SDK::AAISpawn* spawner = static_cast<const SDK::ACyberneticCharacter*>(agent.actor)->SpawnedFromSpawner;
    if (!game::IsAlive(spawner)) return false;
    if (const SDK::FDataTableRowHandle* chosen = Origin(agent); chosen && Entry(*chosen, s)) return true;
    // Without it, all the point could have sent out, if they are of one faction.
    State first;
    for (int i = 0; i < std::min(spawner->SpawnArray.Num(), 16); ++i) {
        State other;
        if (!Entry(spawner->SpawnArray[i].SpawnedAI, other)) continue;
        if (first.row.empty()) first = other;
        else if (other.faction != first.faction) return true;  // nobody can say: unlisted
    }
    if (!first.row.empty()) s.table = first.table, s.row = first.row, s.faction = first.faction;
    return true;
}

float RosterStress(const Agent& agent) {
    if (!game::IsA(agent.actor, SDK::ASWATCharacter::StaticClass())) return -1;
    const SDK::URosterCharacter* roster = static_cast<const SDK::ASWATCharacter*>(agent.actor)->RosterCharacter;
    if (!game::IsAlive(roster)) return -1;
    const float stress = roster->StressLevel;
    return stress >= 0 && stress <= 1 ? stress : -1;
}

neoai::Skill SkillOf(const Agent& agent, const State& s) {
    using neoai::Role;
    if (agent.role == Role::Swat) {
        return s.mood >= 0 ? neoai::OfficerSkill(neoai::MoodOf(s.mood)) : neoai::DrawOfficerSkill(agent.id);
    }
    const neoai::Skill listed = SkillFor(agent.archetype, agent.role);
    if (agent.role != Role::Suspect || s.faction == neoai::Faction::Unlisted) return listed;
    return neoai::DrawSkill(neoai::RowOf(s.faction).skill, agent.id, listed);
}

void Say(const Agent& agent, const State& s) {
    if (agent.role == neoai::Role::Suspect) {
        Log("identity: %s (%s) from %s/%s: %s, %s", game::Name(agent.actor).c_str(), agent.archetype.c_str(),
            s.table.empty() ? "no roster" : s.table.c_str(), s.row.empty() ? "-" : s.row.c_str(),
            neoai::SkillName(agent.skill), Describe(agent).c_str());
    } else if (agent.role == neoai::Role::Swat) {
        Log("identity: %s: %s%s%s", game::Name(agent.actor).c_str(), neoai::SkillName(agent.skill),
            s.commander ? ", " : "", s.commander ? Describe(agent).c_str() : "");
    }
}

}  // namespace

const SDK::FDataTableRowHandle* Origin(const Agent& agent) {
    if (!agent.ai) return nullptr;
    const SDK::AAISpawn* spawner = static_cast<const SDK::ACyberneticCharacter*>(agent.actor)->SpawnedFromSpawner;
    if (!game::IsAlive(spawner)) return nullptr;
    static const bool known = Code(kDoSpawnRva, kDoSpawnBytes, "AAISpawn::DoSpawn") != nullptr;
    if (!known) return nullptr;
    const auto* chosen =
        reinterpret_cast<const SDK::FSpawnData*>(reinterpret_cast<const std::uint8_t*>(spawner) + kChosenEntry);
    const SDK::FDataTableRowHandle& entry = chosen->SpawnedAI;
    return game::IsAlive(entry.DataTable) && !entry.RowName.IsNone() ? &entry : nullptr;
}

void Update(SDK::UWorld* world, Agent& agent, double now) {
    State& s = agent.who;
    bool fresh = s.reads != ConfigReads();
    if (s.since < 0 || now < s.since) {
        s.since = now;
        if (agent.role == neoai::Role::Swat) s.commander = SDK::UBpGameplayHelperLib::IsCommanderMode(world);
    }
    if (!s.settled) {
        const bool suspect = agent.role == neoai::Role::Suspect;
        const bool officer = agent.role == neoai::Role::Swat && s.commander;
        if (officer) s.mood = RosterStress(agent);
        s.settled = (suspect ? ReadEntry(agent, s) : !officer || s.mood >= 0) || now - s.since > kWaitForEntry;
        fresh = fresh || s.settled;
    }
    if (!fresh || s.staged) return;
    s.reads = ConfigReads();
    agent.skill = SkillOf(agent, s);
    agent.traits = neoai::DrawTraits(agent.role == neoai::Role::Suspect ? s.faction : neoai::Faction::None, agent.skill,
                                     agent.id);
    if (!Cfg().drugged) agent.traits.drugged = false;
    if (s.settled && !s.said) {
        s.said = true;
        Say(agent, s);
    }
}

void Stage(Agent& agent, neoai::Faction faction, neoai::Skill skill) {
    agent.who.staged = true;
    agent.who.faction = faction;
    agent.skill = skill;
    agent.traits = neoai::DrawTraits(faction, skill, agent.id);
}

std::string Describe(const Agent& agent) {
    const State& s = agent.who;
    if (agent.role == neoai::Role::Swat) {
        return s.mood >= 0 ? neoai::MoodName(neoai::MoodOf(s.mood)) : s.commander ? "mood not known" : "";
    }
    if (agent.role != neoai::Role::Suspect) return "";
    std::string text = neoai::FactionName(s.faction);
    if (agent.traits.drugged) text += ", drugged";
    return text + ", will " + neoai::WillName(agent.traits.will);
}

}  // namespace mod::identity
