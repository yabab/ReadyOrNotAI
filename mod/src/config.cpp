#include "config.h"

#include <windows.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

#include "log.h"

namespace mod {
namespace {

constexpr int kKinds = 7;
const wchar_t* const kKindNames[kKinds] = {L"Pistol", L"Smg",    L"Rifle",     L"Shotgun",
                                          L"Lmg",    L"Sniper", L"LessLethal"};

// Hip cone (degrees), ADS multiplier, multiplier at a run, degrees per recent shot, settle seconds.
// The game's own spread fields are zero on almost every weapon the AI carries.
constexpr std::array<std::array<float, 5>, kKinds> kWeapons{{
    {1.0f, 0.55f, 2.0f, 0.9f, 0.25f},   // pistol
    {1.0f, 0.50f, 2.2f, 0.45f, 0.35f},  // submachine gun
    {0.8f, 0.40f, 3.0f, 0.7f, 0.45f},   // rifle
    {1.2f, 0.60f, 2.2f, 1.5f, 0.40f},   // shotgun
    {1.4f, 0.50f, 4.0f, 0.6f, 0.70f},   // machine gun
    {0.5f, 0.20f, 5.0f, 2.0f, 0.80f},   // marksman rifle
    {1.0f, 0.55f, 2.0f, 0.9f, 0.30f},   // less lethal
}};

Config g_config;
std::wstring g_path;
FILETIME g_written{};
std::map<std::string, neoai::Skill> g_skills;
std::array<std::array<float, 5>, kKinds> g_weapons = kWeapons;

std::wstring Trimmed(std::wstring text) {
    const auto comment = text.find(L';');
    if (comment != std::wstring::npos) text.erase(comment);
    const auto first = text.find_first_not_of(L" \t");
    if (first == std::wstring::npos) return {};
    const auto last = text.find_last_not_of(L" \t\r");
    return text.substr(first, last - first + 1);
}

std::wstring Text(const wchar_t* section, const wchar_t* key) {
    wchar_t value[256];
    GetPrivateProfileStringW(section, key, L"", value, 256, g_path.c_str());
    return Trimmed(value);
}

void Read(const wchar_t* section, const wchar_t* key, bool& out) {
    const std::wstring text = Text(section, key);
    if (!text.empty()) out = text != L"0" && _wcsicmp(text.c_str(), L"false") != 0;
}

void Read(const wchar_t* section, const wchar_t* key, float& out) {
    const std::wstring text = Text(section, key);
    if (!text.empty()) out = static_cast<float>(_wtof(text.c_str()));
}

void Read(const wchar_t* section, const wchar_t* key, int& out) {
    const std::wstring text = Text(section, key);
    if (!text.empty()) out = static_cast<int>(wcstol(text.c_str(), nullptr, 0));
}

// "F1".."F24" or a virtual key number.
void ReadKey(const wchar_t* section, const wchar_t* key, int& out) {
    const std::wstring text = Text(section, key);
    if (text.size() >= 2 && (text[0] == L'F' || text[0] == L'f')) {
        const int number = _wtoi(text.c_str() + 1);
        if (number >= 1 && number <= 24) out = VK_F1 + number - 1;
    } else if (!text.empty()) {
        out = static_cast<int>(wcstol(text.c_str(), nullptr, 0));
    }
}

std::string Narrow(const std::wstring& text) {
    std::string out;
    for (const wchar_t c : text) out += c < 128 ? static_cast<char>(c) : '?';
    return out;
}

bool ParseSkill(const std::wstring& text, neoai::Skill& out) {
    const wchar_t* const names[] = {L"Untrained", L"Amateur", L"Trained", L"Professional", L"Elite"};
    for (int i = 0; i < 5; ++i) {
        if (_wcsicmp(text.c_str(), names[i]) == 0) {
            out = static_cast<neoai::Skill>(i);
            return true;
        }
    }
    return false;
}

void LoadSkills() {
    g_skills.clear();
    std::vector<wchar_t> block(4096);
    GetPrivateProfileSectionW(L"Skills", block.data(), static_cast<DWORD>(block.size()), g_path.c_str());
    for (const wchar_t* line = block.data(); *line; line += wcslen(line) + 1) {
        const std::wstring entry(line);
        const auto equals = entry.find(L'=');
        if (entry[0] == L';' || equals == std::wstring::npos) continue;
        neoai::Skill skill;
        if (ParseSkill(Trimmed(entry.substr(equals + 1)), skill)) {
            g_skills[Narrow(Trimmed(entry.substr(0, equals)))] = skill;
        } else {
            Log("NeoAI.ini [Skills]: cannot read \"%s\"", Narrow(entry).c_str());
        }
    }
}

void LoadWeapons() {
    g_weapons = kWeapons;
    for (int kind = 0; kind < kKinds; ++kind) {
        const std::wstring text = Text(L"Weapons", kKindNames[kind]);
        if (text.empty()) continue;
        std::array<float, 5> v{};
        if (swscanf(text.c_str(), L"%f , %f , %f , %f , %f", &v[0], &v[1], &v[2], &v[3], &v[4]) == 5) {
            g_weapons[kind] = v;
        } else {
            Log("NeoAI.ini [Weapons] %s needs five numbers", Narrow(kKindNames[kind]).c_str());
        }
    }
}

void LoadTuning() {
    FILE* file = _wfsopen(g_path.c_str(), L"rb", _SH_DENYNO);
    if (!file) return;
    std::string text;
    char buffer[4096];
    for (size_t read; (read = fread(buffer, 1, sizeof buffer, file)) > 0 && text.size() < (1u << 20);) {
        text.append(buffer, read);
    }
    fclose(file);

    neoai::Tuning tuning;  // fresh, so a deleted line returns to its default
    std::vector<std::string> errors;
    neoai::ParseTuning(text, tuning, &errors, true);
    for (const std::string& error : errors) Log("NeoAI.ini %s", error.c_str());
    neoai::SetTuning(tuning);
}

void Load() {
    Config c;
    Read(L"General", L"Enabled", c.enabled);
    Read(L"General", L"Overlay", c.overlay);
    ReadKey(L"General", L"OverlayKey", c.overlayKey);
    ReadKey(L"General", L"MasterKey", c.masterKey);
    Read(L"Features", L"Stress", c.stress);
    Read(L"Features", L"ShareStress", c.shareStress);
    Read(L"Features", L"SurpriseSurrender", c.surpriseSurrender);
    Read(L"Features", L"FireDiscipline", c.fireDiscipline);
    Read(L"Features", L"AimModel", c.aimModel);
    Read(L"Features", L"Lean", c.lean);
    Read(L"Mod", L"OverlayRange", c.overlayRange);
    Read(L"Mod", L"OverlayMaxAgents", c.overlayMaxAgents);
    Read(L"Mod", L"SightRange", c.sightRange);
    Read(L"Mod", L"SightHalfAngle", c.sightHalfAngle);
    Read(L"Mod", L"SurrenderSurprise", c.surrenderSurprise);
    Read(L"Debug", L"Trace", c.trace);
    Read(L"Debug", L"Survey", c.survey);
    g_config = c;
    LoadSkills();
    LoadWeapons();
    LoadTuning();
}

bool WriteTime(FILETIME& out) {
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(g_path.c_str(), GetFileExInfoStandard, &data)) return false;
    out = data.ftLastWriteTime;
    return true;
}

}  // namespace

void ConfigInit(const std::wstring& path) {
    g_path = path;
    if (WriteTime(g_written)) {
        Load();
    } else {
        Log("No NeoAI.ini found, using defaults");
    }
}

bool ConfigPoll() {
    FILETIME written;
    if (!WriteTime(written) || CompareFileTime(&written, &g_written) == 0) return false;
    g_written = written;
    Load();
    Log("NeoAI.ini re-read");
    return true;
}

const Config& Cfg() {
    return g_config;
}

neoai::Skill SkillFor(const std::string& archetype, neoai::Role role) {
    const char* fallback = "DefaultSuspect";
    neoai::Skill skill = neoai::Skill::Amateur;
    if (role == neoai::Role::Swat) {
        fallback = "Swat";
        skill = neoai::Skill::Professional;
    } else if (role == neoai::Role::Player) {
        fallback = "Player";
        skill = neoai::Skill::Professional;
    } else if (role == neoai::Role::Civilian) {
        fallback = "DefaultCivilian";
        skill = neoai::Skill::Untrained;
    }
    if (const auto entry = g_skills.find(archetype); entry != g_skills.end()) return entry->second;
    if (const auto entry = g_skills.find(fallback); entry != g_skills.end()) return entry->second;
    return skill;
}

neoai::WeaponProfile WeaponDefaults(WeaponKind kind) {
    const auto& v = g_weapons[static_cast<int>(kind)];
    neoai::WeaponProfile profile;
    profile.baseSpreadDegrees = v[0];
    profile.adsSpreadMultiplier = v[1];
    profile.movingSpreadMultiplier = v[2];
    profile.recoilDegrees = v[3];
    profile.settleSeconds = v[4];
    profile.lethal = kind != WeaponKind::LessLethal;
    return profile;
}

}  // namespace mod
