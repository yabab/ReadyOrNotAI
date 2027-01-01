#include "config.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

#include <neoai/orders.h>

#include "log.h"
#include <neoai/names.h>

namespace mod {
namespace {

constexpr int kKinds = 9;
const wchar_t* const kKindNames[kKinds] = {L"Pistol", L"Smg",        L"Rifle", L"Shotgun",    L"Lmg",
                                          L"Sniper", L"LessLethal", L"Pdw",   L"BattleRifle"};

// What the game's weapon numbers leave open: degrees of aim error that moving adds at a full
// run, seconds for the sights to settle (for a carbine-sized weapon; size scales it),
// degrees of spread a round adds where the weapon has no recoil pattern. The first figure
// keeps the order pistol, PDW, SMG, shotgun, rifle, battle rifle, machine gun.
constexpr std::array<std::array<float, 3>, kKinds> kWeapons{{
    {1.2f, 0.25f, 0.9f},   // pistol and revolver
    {2.4f, 0.35f, 0.45f},  // submachine gun
    {4.2f, 0.45f, 0.7f},   // assault rifle
    {3.2f, 0.40f, 1.5f},   // shotgun
    {7.0f, 0.70f, 0.6f},   // machine gun
    {7.0f, 0.80f, 2.0f},   // marksman rifle
    {2.4f, 0.30f, 0.9f},   // less lethal
    {1.8f, 0.35f, 0.45f},  // personal defence weapon
    {5.4f, 0.45f, 0.7f},   // battle rifle
}};

Config g_config;
int g_reads = 0;
std::map<std::string, float, neoai::names::Less> g_weights;
std::map<std::string, Recoil, neoai::names::Less> g_recoils;
std::wstring g_path;
std::wstring g_folder;
FILETIME g_written{};
std::map<std::string, neoai::Skill, neoai::names::Less> g_skills;
std::array<std::array<float, 3>, kKinds> g_weapons = kWeapons;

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

std::string Narrow(const std::wstring& text) {
    std::string out;
    for (const wchar_t c : text) out += c < 128 ? static_cast<char>(c) : '?';
    return out;
}

// A key by name ("F8", "Insert", "Home") or virtual key number.
void ReadKey(const wchar_t* section, const wchar_t* key, int& out) {
    const std::wstring text = Text(section, key);
    if (text.empty()) return;
    const int code = neoai::orders::KeyCode(Narrow(text));
    if (code) out = code;
    else LogAlways("NeoAI.ini: \"%s\" is not a key, keeping %s", Narrow(text).c_str(), neoai::orders::KeyName(out).c_str());
}

// A colour as "FFF455", or 0 for none.
void ReadColour(const wchar_t* section, const wchar_t* key, std::optional<std::array<float, 3>>& out) {
    const std::string text = Narrow(Text(section, key));
    if (text.empty()) return;
    std::array<float, 3> colour{};
    if (text == "0") out.reset();
    else if (neoai::orders::ParseColour(text, colour)) out = colour;
    else LogAlways("NeoAI.ini: \"%s\" is not a colour (RRGGBB, or 0)", text.c_str());
}

// Two of NeoAI's own keys on one key would both act.
void CheckKeys(const Config& c) {
    const std::array<std::pair<const char*, int>, 6> keys{{{"OverlayKey", c.overlayKey},
                                                           {"MasterKey", c.masterKey},
                                                           {"AlphaKey", c.memberKeys[0]},
                                                           {"BravoKey", c.memberKeys[1]},
                                                           {"CharlieKey", c.memberKeys[2]},
                                                           {"DeltaKey", c.memberKeys[3]}}};
    for (std::size_t i = 0; i < keys.size(); ++i) {
        for (std::size_t j = i + 1; j < keys.size(); ++j) {
            if (keys[i].second != keys[j].second) continue;
            LogAlways("NeoAI.ini: %s and %s are both %s", keys[i].first, keys[j].first,
                      neoai::orders::KeyName(keys[i].second).c_str());
        }
    }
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
            LogAlways("NeoAI.ini [Skills]: cannot read \"%s\"", Narrow(entry).c_str());
        }
    }
}

void LoadWeapons() {
    g_weapons = kWeapons;
    for (int kind = 0; kind < kKinds; ++kind) {
        const std::wstring text = Text(L"WeaponClass", kKindNames[kind]);
        if (text.empty()) continue;
        std::array<float, 3> v{};
        if (swscanf(text.c_str(), L"%f , %f , %f", &v[0], &v[1], &v[2]) == 3) {
            g_weapons[kind] = v;
        } else {
            LogAlways("NeoAI.ini [WeaponClass] %s needs three numbers", Narrow(kKindNames[kind]).c_str());
        }
    }
}

// Weights for weapons the game gives none. The AK103 is the player's own; the machine
// guns, which no player can carry, have their real weights.
void LoadWeights() {
    g_weights = {{"S_AK103", 2.8f}, {"M249", 7.5f}, {"RPD", 7.4f}};
    std::vector<wchar_t> block(4096);
    GetPrivateProfileSectionW(L"WeaponWeight", block.data(), static_cast<DWORD>(block.size()), g_path.c_str());
    for (const wchar_t* line = block.data(); *line; line += wcslen(line) + 1) {
        const std::wstring entry(line);
        const auto equals = entry.find(L'=');
        if (entry[0] == L';' || equals == std::wstring::npos) continue;
        g_weights[Narrow(Trimmed(entry.substr(0, equals)))] =
            static_cast<float>(_wtof(Trimmed(entry.substr(equals + 1)).c_str()));
    }
}

// The machine guns have no recoil in the game's data: the M249 is given the M4A1's block.
// The AK family is made realistic, each gun its own. The SLR47, the player's, is the game's
// (2.5 degrees a round) and the yardstick; guns for the same cartridge sit around it by
// weight and muzzle, the 5.45 ones around the M4A1's 1.5 by barrel length. In the game's
// data the suspects' AKs kick 0.45 degrees, the AK103 0.8 and the AK102 as much as the SLR47.
std::map<std::string, Recoil, neoai::names::Less> BuiltInRecoil() {
    Recoil m249;
    m249.pattern = {{-0.4f, 1.5f}, {0.4f, 1.5f}};
    m249.ads = 1.2f;

    Recoil rifle;  // what the AK family shares
    rifle.ads = 1.2f;  // as the M4A1
    rifle.returnShare = 0.9f;
    rifle.returnSpeed = 2.5f;
    rifle.replace = true;
    const auto with = [&rifle](std::vector<neoai::AimOffset> pattern) {  // {yaw, pitch}
        Recoil recoil = rifle;
        recoil.pattern = std::move(pattern);
        return recoil;
    };
    // 7.62x39
    const Recoil akm = with({{-0.4f, 2.9f}, {0.6f, 2.3f}, {1.0f, 2.7f}});    // 2.63: old stock and brake
    const Recoil ak103 = with({{0.2f, 2.3f}, {-0.5f, 1.7f}, {0.3f, 2.0f}});  // 2.00: AK-100 muzzle brake
    Recoil rpd = with({{-0.4f, 2.2f}, {0.6f, 2.1f}, {1.0f, 2.3f}});          // 2.20: 7.4 kg
    rpd.replace = false;  // the game has none to write over
    // 5.45x39
    const Recoil aks74u = with({{-0.6f, 2.0f}, {0.8f, 1.5f}, {0.9f, 1.75f}});  // 1.75: short and light
    const Recoil ak104 = with({{-0.4f, 1.7f}, {0.6f, 1.4f}, {0.8f, 1.55f}});   // 1.55: carbine
    const Recoil sak103 = with({{-0.3f, 1.5f}, {0.5f, 1.25f}, {0.7f, 1.3f}});  // 1.35: full length
    // 5.56
    Recoil ak102 = with({{-0.35f, 1.34f}, {0.35f, 1.4f}, {-0.35f, 1.63f}, {0.35f, 1.63f}});  // 1.50
    ak102.growthPitch = -0.03f;
    ak102.returnShare = 0.7f;
    ak102.returnSpeed = 1.5f;

    return {{"AK102", ak102}, {"AK103", ak103}, {"AK104", ak104}, {"AKM", akm},       {"AKS74U", aks74u},
            {"M249", m249},   {"RPD", rpd},     {"S_AK103", sak103}};
}

// "pitch/yaw, pitch/yaw, ..."; "none" empties it.
void ReadPattern(const wchar_t* section, std::vector<neoai::AimOffset>& out) {
    const std::wstring text = Text(section, L"Pattern");
    if (text.empty()) return;
    std::vector<neoai::AimOffset> pattern;
    if (_wcsicmp(text.c_str(), L"none") != 0) {
        for (size_t start = 0; start < text.size();) {
            size_t end = text.find(L',', start);
            if (end == std::wstring::npos) end = text.size();
            float pitch = 0, yaw = 0;
            if (swscanf(text.substr(start, end - start).c_str(), L"%f / %f", &pitch, &yaw) < 1) {
                LogAlways("NeoAI.ini [%s] Pattern: cannot read it, kept the built-in one", Narrow(section).c_str());
                return;
            }
            pattern.push_back({yaw, pitch});
            start = end + 1;
        }
    }
    out = std::move(pattern);
}

void LoadRecoil() {
    g_recoils = BuiltInRecoil();
    std::vector<wchar_t> names(8192);
    GetPrivateProfileSectionNamesW(names.data(), static_cast<DWORD>(names.size()), g_path.c_str());
    constexpr wchar_t kPrefix[] = L"WeaponRecoil.";
    constexpr size_t kLength = 13;
    for (const wchar_t* name = names.data(); *name; name += wcslen(name) + 1) {
        if (_wcsnicmp(name, kPrefix, kLength) != 0) continue;
        Recoil& recoil = g_recoils[Narrow(name + kLength)];
        ReadPattern(name, recoil.pattern);
        Read(name, L"FirstShot", recoil.firstShot);
        Read(name, L"Ads", recoil.ads);
        Read(name, L"GrowthPitch", recoil.growthPitch);
        Read(name, L"GrowthYaw", recoil.growthYaw);
        Read(name, L"Return", recoil.returnShare);
        Read(name, L"ReturnSpeed", recoil.returnSpeed);
        Read(name, L"DropYaw", recoil.dropYaw);
        Read(name, L"Replace", recoil.replace);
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
    for (const std::string& error : errors) LogAlways("NeoAI.ini %s", error.c_str());
    neoai::SetTuning(tuning);
}

// [Grenades]. The list of who is longer than the other settings' lines.
// A list of names under `section`: the mission roster entries (or archetypes) something is
// for. Left out or empty: the built-in one; "none": nobody.
void ReadRows(const wchar_t* section, std::vector<std::string>& out, const wchar_t* key = L"Who") {
    wchar_t buffer[4096];
    GetPrivateProfileStringW(section, key, L"", buffer, 4096, g_path.c_str());
    std::wstring who = Trimmed(buffer);
    if (who.empty()) return;
    out.clear();
    if (who == L"none") return;
    for (std::size_t at = 0; at <= who.size();) {
        const std::size_t comma = std::min(who.find(L',', at), who.size());
        const std::wstring entry = Trimmed(who.substr(at, comma - at));
        if (!entry.empty()) out.push_back(Narrow(entry));
        at = comma + 1;
    }
}

void ReadKit(Config& c) {
    Read(L"Grenades", L"Chance", c.grenadeChance);
    const std::wstring grenade = Text(L"Grenades", L"Item");
    if (!grenade.empty()) c.grenadeItem = Narrow(grenade);
    ReadRows(L"Grenades", c.grenadeRows);

    Read(L"Launchers", L"Chance", c.launcherChance);
    Read(L"Launchers", L"Max", c.launcherMax);
    Read(L"Launchers", L"KeepLongGun", c.launcherKeepsLongGun);
    const std::wstring launcher = Text(L"Launchers", L"Item");
    if (!launcher.empty()) c.launcherItem = Narrow(launcher);
    const std::wstring sidearm = Text(L"Launchers", L"Sidearm");
    if (!sidearm.empty()) c.sidearmItem = Narrow(sidearm);
    ReadRows(L"Launchers", c.launcherRows);
}

void Load() {
    Config c;
    Read(L"General", L"Enabled", c.enabled);
    Read(L"General", L"Overlay", c.overlay);
    ReadKey(L"General", L"OverlayKey", c.overlayKey);
    ReadKey(L"General", L"MasterKey", c.masterKey);
    Read(L"Features", L"Stress", c.stress);
    Read(L"Features", L"ShareStress", c.shareStress);
    Read(L"Features", L"FireDiscipline", c.fireDiscipline);
    Read(L"Features", L"AimModel", c.aimModel);
    Read(L"Features", L"FireModes", c.fireModes);
    Read(L"Features", L"OwnTrigger", c.ownTrigger);
    Read(L"Features", L"Lean", c.lean);
    Read(L"Features", L"Placement", c.placement);
    Read(L"Features", L"Senses", c.senses);
    Read(L"Features", L"Melee", c.melee);
    Read(L"Features", L"Orders", c.orders);
    Read(L"Features", L"Movement", c.movement);
    Read(L"Features", L"Yield", c.yield);
    Read(L"Features", L"CrouchUnderFire", c.crouchUnderFire);
    Read(L"Features", L"Dodge", c.dodge);
    Read(L"Features", L"Drugged", c.drugged);
    Read(L"Features", L"Civilians", c.civilians);
    Read(L"Features", L"Company", c.company);
    Read(L"Features", L"Defiance", c.defiance);
    Read(L"Features", L"Hiding", c.hiding);
    Read(L"Features", L"Ambush", c.ambush);
    Read(L"Features", L"Brace", c.brace);
    Read(L"Features", L"OfficerAmmo", c.officerAmmo);
    Read(L"Features", L"AmmoTypes", c.ammoTypes);
    Read(L"Features", L"OfficerHealth", c.officerHealth);
    Read(L"Features", L"OfficerStuns", c.officerStuns);
    Read(L"Features", L"OfficerLasers", c.officerLasers);
    Read(L"Features", L"VipHunt", c.vipHunt);
    Read(L"Features", L"EscortSpeed", c.escortSpeed);
    ReadRows(L"RandomFire", c.randomFireLevels, L"Levels");
    ReadRows(L"Breach", c.kickers, L"Kick");
    ReadRows(L"Breach", c.shooters, L"Shotgun");
    ReadRows(L"Breach", c.civilianKickers, L"Civilians");
    Read(L"Features", L"DoorPull", c.doorPull);
    Read(L"Features", L"AiDoorPull", c.aiDoorPull);
    Read(L"Features", L"BlockedDoors", c.blockedDoors);
    Read(L"Features", L"KickStun", c.kickStun);
    Read(L"Features", L"OwnTraps", c.ownTraps);
    Read(L"Doors", L"HoldSeconds", c.doorHoldSeconds);
    Read(L"Doors", L"DoubleTapSeconds", c.doorTapSeconds);
    c.doorTapSeconds = std::clamp(c.doorTapSeconds, 0.1f, 1.0f);
    Read(L"Doors", L"StepBack", c.doorStepBack);
    ReadKey(L"Orders", L"AlphaKey", c.memberKeys[0]);
    ReadKey(L"Orders", L"BravoKey", c.memberKeys[1]);
    ReadKey(L"Orders", L"CharlieKey", c.memberKeys[2]);
    ReadKey(L"Orders", L"DeltaKey", c.memberKeys[3]);
    Read(L"Orders", L"CodenameVoice", c.codenameVoice);
    ReadColour(L"Orders", L"IndividualColour", c.individualColour);
    CheckKeys(c);
    ReadKit(c);
    Read(L"Features", L"PlayerPenalties", c.playerPenalties);
    Read(L"Features", L"PlayerLeanFix", c.playerLeanFix);
    Read(L"Features", L"ThreatChoice", c.threatChoice);
    Read(L"Features", L"LoudMusic", c.loudMusic);
    Read(L"Features", L"Search", c.search);
    Read(L"Features", L"G3A3LowReady", c.g3a3LowReady);
    Read(L"Features", L"LowReadyByLength", c.lowReadyByLength);
    Read(L"Features", L"CoverFire", c.coverFire);
    Read(L"Features", L"Tactics", c.tactics);
    Read(L"Features", L"Throwables", c.throwables);
    Read(L"Features", L"Wounds", c.wounds);
    Read(L"Features", L"BattleRifleLimbs", c.battleRifleLimbs);
    Read(L"Features", L"IncapArrest", c.incapArrest);
    Read(L"Features", L"ChargeHits", c.chargeHits);
    Read(L"Features", L"ChargeHitsCivilians", c.chargeHitsCivilians);
    Read(L"Wounds", L"ApRoundsToKill", c.woundRules.apRoundsToKill);
    Read(L"Wounds", L"ApFirstLimbDown", c.woundRules.apFirstLimbDown);
    Read(L"Wounds", L"ApSecondLimbDown", c.woundRules.apSecondLimbDown);
    Read(L"Wounds", L"ApLimbSurvives", c.woundRules.apLimbSurvives);
    Read(L"Wounds", L"ApArteryShare", c.woundRules.apArteryShare);
    Read(L"Wounds", L"HollowPointKillShare", c.woundRules.hpKillShare);
    Read(L"Wounds", L"HollowPointRoundsToKill", c.woundRules.hpRoundsToKill);
    Read(L"Wounds", L"SparedHealth", c.woundRules.sparedShare);
    Read(L"Wounds", L"ArrestNeedsCuffs", c.incapArrestNeedsCuffs);
    Read(L"Wounds", L"BattleRifleArm", c.limbs.arm);
    Read(L"Wounds", L"BattleRifleLeg", c.limbs.leg);
    Read(L"Wounds", L"BattleRifleHand", c.limbs.hand);
    Read(L"Wounds", L"BattleRifleFoot", c.limbs.foot);
    Read(L"Officers", L"FallInSecures", c.fallInSecures);
    Read(L"Officers", L"CoverFire", c.officerCoverFire);
    Read(L"Officers", L"FollowAmmo", c.followAmmo);
    Read(L"Officers", L"FollowUps", c.followUps);
    Read(L"Officers", L"WaitForTeam", c.waitForTeam);
    Read(L"Officers", L"StackBehind", c.stackBehind);
    Read(L"Officers", L"MoveThroughDoorways", c.moveThroughDoorways);
    Read(L"Officers", L"SearchPassesOver", c.searchPassesOver);
    Read(L"Officers", L"GrenadesDeeper", c.grenadesDeeper);
    Read(L"Suspects", L"SuspectCoverCap", c.suspectCoverCap);
    Read(L"Suspects", L"UseActivities", c.useActivities);
    Read(L"Suspects", L"VetoStockMoves", c.vetoStockMoves);
    Read(L"Suspects", L"KickActivity", c.kickActivity);
    Read(L"Suspects", L"Launchers", c.launchers);
    Read(L"Suspects", L"RoomMoves", c.roomMoves);
    Read(L"Lean", L"SideDegrees", c.leanSideDegrees);
    Read(L"Lean", L"SideShift", c.leanSideShift);
    Read(L"Lean", L"SideStep", c.leanSideStep);
    Read(L"Lean", L"SideDrop", c.leanSideDrop);
    Read(L"Lean", L"HeadLevel", c.leanHeadLevel);
    Read(L"Lean", L"DownDrop", c.leanDownDrop);
    Read(L"Lean", L"DownHunch", c.leanDownHunch);
    Read(L"Lean", L"UpRise", c.leanUpRise);
    Read(L"Lean", L"UpStretch", c.leanUpStretch);
    Read(L"Lean", L"CrouchAnimation", c.crouchAnimation);
    Read(L"Lean", L"CrouchDrop", c.crouchDrop);
    Read(L"Lean", L"CrouchHunch", c.crouchHunch);
    Read(L"Lean", L"CrouchSeconds", c.crouchSeconds);
    Read(L"Lean", L"Speed", c.leanSpeed);
    Read(L"Placement", L"Range", c.peekRange);
    Read(L"Placement", L"SearchRadius", c.peekSearch);
    Read(L"Placement", L"CivilianRadius", c.civilianSearch);
    Read(L"Placement", L"SwatStep", c.swatStep);
    Read(L"Placement", L"Traces", c.peekTraces);
    Read(L"Placement", L"BeforeContact", c.beforeContact);
    c.leanTest = Narrow(Text(L"Debug", L"LeanTest"));
    c.leanTestRole = Narrow(Text(L"Debug", L"LeanTestRole"));
    Read(L"Mod", L"OverlayRange", c.overlayRange);
    Read(L"Mod", L"OverlayMaxAgents", c.overlayMaxAgents);
    Read(L"Mod", L"SightRange", c.sightRange);
    Read(L"Mod", L"SightHalfAngle", c.sightHalfAngle);
    Read(L"Mod", L"LostSightSeconds", c.lostSightSeconds);
    if (const std::wstring level = Text(L"Mod", L"DefianceLevel"); !level.empty()) c.defianceLevel = Narrow(level);
    Read(L"Mod", L"TraceBudget", c.traceBudget);
    Read(L"Mod", L"DecisionsPerFrame", c.decisionsPerFrame);
    Read(L"Debug", L"Log", c.log);
    Read(L"Debug", L"Trace", c.trace);
    Read(L"Debug", L"Survey", c.survey);
    Read(L"Debug", L"ShotLog", c.shotLog);
    Read(L"Debug", L"Stage", c.stage);
    Read(L"Debug", L"SensesLog", c.sensesLog);
    g_config = c;
    LogEverything(c.log);
    LoadSkills();
    LoadWeapons();
    LoadWeights();
    LoadRecoil();
    LoadTuning();
    ++g_reads;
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
    g_folder = path.substr(0, path.find_last_of(L'\\') + 1);
    if (WriteTime(g_written)) {
        Load();
    } else {
        LoadWeights();
        LoadRecoil();
        LogAlways("No NeoAI.ini found, using defaults");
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

int ConfigReads() {
    return g_reads;
}

const Config& Cfg() {
    return g_config;
}

const std::wstring& ConfigFolder() {
    return g_folder;
}

bool Listed(const std::vector<std::string>& list, const std::string& archetype) {
    return std::any_of(list.begin(), list.end(),
                       [&](const std::string& entry) { return neoai::names::Is(entry, archetype); });
}

neoai::Skill SkillFor(const std::string& archetype, neoai::Role role) {
    const char* fallback = "DefaultSuspect";
    neoai::Skill skill = neoai::Skill::Amateur;
    if (role == neoai::Role::Swat) return neoai::Skill::Professional;  // see identity.h
    if (role == neoai::Role::Player) {
        fallback = "Player";
        skill = neoai::Skill::Professional;
    } else if (role == neoai::Role::Civilian) {
        fallback = "DefaultCivilian";
        skill = neoai::Skill::Untrained;
    }
    if (const auto entry = g_skills.find(archetype); entry != g_skills.end()) return entry->second;
    // The common suspect is a ganger with no training, whatever the default for the others.
    if (role == neoai::Role::Suspect && neoai::names::Is(archetype, "Suspect_Common")) return neoai::Skill::Untrained;
    if (const auto entry = g_skills.find(fallback); entry != g_skills.end()) return entry->second;
    return skill;
}

float WeightFor(const std::string& weapon) {
    const auto entry = g_weights.find(weapon);
    return entry != g_weights.end() ? entry->second : 0.0f;
}

const Recoil* RecoilFor(const std::string& weapon) {
    const auto entry = g_recoils.find(weapon);
    return entry != g_recoils.end() && !entry->second.pattern.empty() ? &entry->second : nullptr;
}

neoai::WeaponProfile WeaponDefaults(WeaponKind kind) {
    const auto& v = g_weapons[static_cast<int>(kind)];
    neoai::WeaponProfile profile;
    profile.movingDegrees = v[0];
    profile.settleSeconds = v[1];
    profile.recoilDegrees = v[2];
    profile.lethal = kind != WeaponKind::LessLethal;
    return profile;
}

}  // namespace mod
