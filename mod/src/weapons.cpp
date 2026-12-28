#include "weapons.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>

#include "config.h"
#include "game.h"
#include "log.h"
#include "lowready.h"
#include <neoai/names.h>

namespace mod::weapons {
namespace {

constexpr double kReadAgainSeconds = 2.0;
// A wall distance this far beyond the gun itself is not its size: only the player's G3A3, with
// 200 cm, has one. (The Superbnova's 70 stands in for a muzzle it has no bone for.)

struct Entry {
    Info info;
    bool logged = false;
};
std::unordered_map<const SDK::UObject*, Entry> g_weapons;

// What a tuned weapon had before, to give back.
struct Original {
    int index = -1;
    std::vector<SDK::FRotator> pattern;
    float firstShot = 1, ads = 1, growthPitch = 0, growthYaw = 0, returnShare = 0, returnSpeed = 0;
};
std::unordered_map<SDK::ABaseMagazineWeapon*, Original> g_tuned;
// The game's spread per cm/s of guns it has been taken off: object slot and value.
std::unordered_map<SDK::ABaseMagazineWeapon*, std::pair<int, float>> g_steadied;

bool Chambered(const SDK::ABaseMagazineWeapon* weapon, std::initializer_list<const char*> calibres) {
    if (weapon->AmmunitionTypes.Num() <= 0) return false;
    const std::string round = weapon->AmmunitionTypes[0].ToString();  // a row name, "556x45FMJ"
    for (const char* calibre : calibres) {
        if (neoai::names::Starts(round, calibre)) return true;
    }
    return false;
}

const char* KindName(WeaponKind kind) {
    constexpr const char* kNames[] = {"Pistol", "Smg",        "Rifle", "Shotgun",    "Lmg",
                                      "Sniper", "LessLethal", "Pdw",   "BattleRifle"};
    return kNames[static_cast<int>(kind)];
}

std::string ShortName(const SDK::UObject* weapon) {
    std::string name = game::ClassName(weapon);
    auto drop = [&name](const char* part, bool fromStart) {
        const std::string text(part);
        const auto at = fromStart ? (neoai::names::Starts(name, text) ? 0 : std::string::npos)
                                  : neoai::names::FindLast(name, text);
        if (at != std::string::npos) name.erase(at, text.size());
    };
    drop("_C", false);
    drop("Primary_", true);
    drop("Secondary_", true);
    drop("_V2", false);
    return name;
}

float Or1(float value) {
    return value > 0 && std::isfinite(value) ? value : 1.0f;
}

// The eight things that can be fitted. Their multipliers stack; their weights add.
struct Fitted {
    const char* slot;
    SDK::UWeaponAttachment* part;
};

int Attachments(SDK::ABaseMagazineWeapon* weapon, Fitted (&out)[8]) {
    const Fitted all[8] = {
        {"scope", reinterpret_cast<SDK::UWeaponAttachment*>(weapon->ScopeAttachment)},
        {"muzzle", weapon->MuzzleAttachment},
        {"underbarrel", weapon->UnderbarrelAttachment},
        {"overbarrel", weapon->OverbarrelAttachment},
        {"stock", weapon->StockAttachment},
        {"grip", weapon->GripAttachment},
        {"illuminator", weapon->IlluminatorAttachment},
        {"ammunition", weapon->AmmunitionAttachment},
    };
    int count = 0;
    for (const Fitted& one : all) {
        if (game::IsAlive(one.part)) out[count++] = one;
    }
    return count;
}

neoai::WeaponData Data(SDK::ABaseMagazineWeapon* w) {
    neoai::WeaponData d;
    d.itemWeight = w->ItemWeight;
    d.movementSpeedMultiplier = w->MovementSpeedMultiplier;
    d.useLowReady = w->bUseLowReady;
    d.inertiaDragAimRotation = w->InertiaDragAimRotation;
    d.inertiaDragStrafeRotation = w->InertiaDragStrafeRotation;
    d.movementSpeedScale = game::ToCore(w->MovementSpeedScale);
    d.movementRotationScale = {static_cast<float>(w->MovementSpeedRotationScalePitchYawRoll.Pitch),
                               static_cast<float>(w->MovementSpeedRotationScalePitchYawRoll.Yaw),
                               static_cast<float>(w->MovementSpeedRotationScalePitchYawRoll.Roll)};
    d.freeAimLimit = w->FreeAimLimit;
    d.freeAimLimitAds = w->FreeAimLimitADS;
    d.freeAimInterpSpeed = w->FreeAimInterpSpeed * Or1(w->FreeAimInterpHipModifier);

    d.spreadPattern = {static_cast<float>(w->SpreadPattern.Yaw), static_cast<float>(w->SpreadPattern.Pitch)};
    d.firstShotSpread = w->FirstShotSpread;
    d.firstShotResetTime = w->FirstShotResetTime;
    d.velocitySpreadMultiplier = w->VelocitySpreadMultiplier;
    d.spreadRead = true;
    d.adsSpreadMultiplier = w->ADSSpreadMultiplier;
    d.spreadReturnRate = w->SpreadReturnRate;
    const int steps = std::clamp(w->RecoilPattern.Num(), 0, 64);
    for (int i = 0; i < steps; ++i) {
        const SDK::FRotator& kick = w->RecoilPattern[i];
        d.recoilPattern.push_back({static_cast<float>(kick.Yaw), static_cast<float>(kick.Pitch)});
    }
    d.recoilYawZeroed = w->ItemClass == SDK::EItemClass::IC_AssaultRifle;
    d.firstShotRecoil = w->FirstShotRecoil;
    d.adsRecoilMultiplier = w->ADSRecoilMultiplier;
    d.recoilMultiplierPitch = w->RecoilMultiplierPitch;
    d.recoilMultiplierYaw = w->RecoilMultiplierYaw;
    d.recoilReturnPercentage = w->RecoilReturnPercentage;
    d.recoilReturnInterpSpeed = w->RecoilReturnInterpSpeed;
    d.secondsPerShot = w->FireRate;
    d.refireDelay = w->RefireDelay;

    // An extended magazine shows in the magazines themselves. A shotgun's are its spare shells.
    if (game::IsA(w, SDK::AShotgun::StaticClass())) {
        d.magazineCapacity = static_cast<const SDK::AShotgun*>(w)->MaxShellsInWeapon;
    } else {
        d.magazineCapacity = static_cast<int>(w->AmmoMax);
        const int magazines = std::clamp(w->Magazines.Num(), 0, 32);
        for (int i = 0; i < magazines; ++i) d.magazineCapacity = std::max<int>(d.magazineCapacity, w->Magazines[i].Ammo);
    }

    d.projectiles = w->CurrentAmmoType.ProjectileCount ? w->CurrentAmmoType.ProjectileCount : w->SpawnProjectileCount;
    d.ammoSpread = {static_cast<float>(w->CurrentAmmoType.SpreadPattern.X),
                    static_cast<float>(w->CurrentAmmoType.SpreadPattern.Y)};
    d.ignoreAmmoSpread = w->bIgnoreAmmoTypeSpread;
    const int modes = std::clamp(w->AvailableFireModes.Num(), 0, 8);
    for (int i = 0; i < modes; ++i) {
        switch (w->AvailableFireModes[i]) {
            case SDK::EFireMode::FM_Single: d.fireModes |= neoai::kSingleFire; break;
            case SDK::EFireMode::FM_Burst: d.fireModes |= neoai::kBurstFire; break;
            case SDK::EFireMode::FM_Auto: d.fireModes |= neoai::kAutoFire; break;
            default: break;
        }
    }
    d.burstCount = static_cast<int>(w->BurstBulletCount);

    Fitted fitted[8];
    const int count = Attachments(w, fitted);
    float lowReadyOffset = 0;
    for (int i = 0; i < count; ++i) {
        const SDK::UWeaponAttachment* part = fitted[i].part;
        d.attachmentWeight += std::max(part->AttachmentWeight, 0.0f);
        d.verticalRecoilMultiplier *= Or1(part->VerticalRecoilMultiplier);
        d.horizontalRecoilMultiplier *= Or1(part->HorizontalRecoilMultiplier);
        // A suppressor can take the pattern to nothing, so a 0 here is meant.
        d.spreadMultiplier *= std::isfinite(part->SpreadMultiplier) ? std::max(part->SpreadMultiplier, 0.0f) : 1.0f;
        d.deadzoneMultiplier *= Or1(part->DeadzoneMultiplier);
        d.adsSpeedMultiplier *= Or1(part->ADS_Speed_Multiplier);
        lowReadyOffset = std::max(lowReadyOffset, part->LowReadyOffset);
    }

    d.lowReadyCm = w->GetLowReadyRange();
    const float reach = d.lowReadyCm - w->LowReadyRangeOffset - lowReadyOffset;
    d.reachCm = reach > 5.0f && reach < 200.0f ? reach : 0.0f;
    if (!Cfg().g3a3LowReady && w->LowReadyRangeOffset >= lowready::kLongOffsetCm) d.lowReadyCm -= w->LowReadyRangeOffset;
    return d;
}

void LogValues(SDK::ABaseMagazineWeapon* w, const Info& info) {
    const neoai::WeaponData& d = info.data;
    Log("weapon %s (%s, held by %s): class %d type %d, weight %.2f, move x%.2f, low ready %d at %.1f cm (the "
        "game's offset %.1f, reach %.1f)",
        info.name.c_str(), game::Name(w).c_str(), game::Name(w->GetOwner()).c_str(), static_cast<int>(w->ItemClass),
        static_cast<int>(w->WeaponType), d.itemWeight, d.movementSpeedMultiplier, d.useLowReady, d.lowReadyCm,
        w->LowReadyRangeOffset, d.reachCm);
    Log("  drag aim %.2f strafe %.2f, move scale %.2f %.2f %.2f, turn scale %.2f %.2f %.2f, free aim %.2f ads %.2f "
        "interp %.2f (hip x%.2f)",
        d.inertiaDragAimRotation, d.inertiaDragStrafeRotation, d.movementSpeedScale.x, d.movementSpeedScale.y,
        d.movementSpeedScale.z, d.movementRotationScale.x, d.movementRotationScale.y, d.movementRotationScale.z,
        d.freeAimLimit, d.freeAimLimitAds, w->FreeAimInterpSpeed, w->FreeAimInterpHipModifier);
    Log("  spread yaw %.3f pitch %.3f, first shot x%.2f reset %.2f, per speed %.4f, ads x%.2f, return %.2f, ammo "
        "%.3f %.3f%s, pellets %d (weapon says %d)",
        d.spreadPattern.yawDegrees, d.spreadPattern.pitchDegrees, d.firstShotSpread, d.firstShotResetTime,
        d.velocitySpreadMultiplier, d.adsSpreadMultiplier, d.spreadReturnRate, d.ammoSpread.yawDegrees,
        d.ammoSpread.pitchDegrees, d.ignoreAmmoSpread ? " (ignored)" : "", d.projectiles, w->SpawnProjectileCount);
    float up = 0, across = 0;
    for (const neoai::AimOffset& kick : d.recoilPattern) {
        up += kick.pitchDegrees;
        across += std::fabs(kick.yawDegrees);
    }
    const neoai::AimOffset first = d.recoilPattern.empty() ? neoai::AimOffset{} : d.recoilPattern.front();
    Log("  recoil %zu steps, first yaw %.2f pitch %.2f, total pitch %.2f |yaw| %.2f%s, first shot x%.2f, ads "
        "x%.2f, growth %.3f %.3f, return %.2f at %.2f",
        d.recoilPattern.size(), first.yawDegrees, first.pitchDegrees, up, across,
        d.recoilYawZeroed ? " (yaw dropped)" : "", d.firstShotRecoil, d.adsRecoilMultiplier,
        d.recoilMultiplierPitch, d.recoilMultiplierYaw, d.recoilReturnPercentage, d.recoilReturnInterpSpeed);

    std::string modes;
    for (int i = 0; i < std::clamp(w->AvailableFireModes.Num(), 0, 8); ++i) {
        modes += (i ? "," : "") + std::to_string(static_cast<int>(w->AvailableFireModes[i]));
    }
    std::string magazines;
    for (int i = 0; i < std::clamp(w->Magazines.Num(), 0, 32); ++i) {
        magazines += (i ? "," : "") + std::to_string(w->Magazines[i].Ammo);
    }
    Log("  seconds a round %.4f refire %.4f, fire modes [%s] now %d default %d, burst %.0f, AmmoMax %.0f, "
        "magazines [%s] magazine in use %d, hitscan %d, infinite %d",
        d.secondsPerShot, d.refireDelay, modes.c_str(), static_cast<int>(w->CurrentFireMode),
        static_cast<int>(w->DefaultFireMode), w->BurstBulletCount, w->AmmoMax, magazines.c_str(), w->MagIndex,
        static_cast<int>(w->bHitScan), static_cast<int>(w->bInfiniteAmmo));

    Log("  counts as %s: moving adds up to %.1f degrees of aim error", KindName(KindOf(w)),
        WeaponDefaults(KindOf(w)).movingDegrees);

    Fitted fitted[8];
    const int count = Attachments(w, fitted);
    for (int i = 0; i < count; ++i) {
        const SDK::UWeaponAttachment* part = fitted[i].part;
        Log("  %s %s: weight %.2f, recoil x%.2f/x%.2f, spread x%.2f, deadzone x%.2f, ads speed x%.2f, low ready "
            "+%.1f, magazine +%d",
            fitted[i].slot, game::ClassName(part).c_str(), part->AttachmentWeight, part->VerticalRecoilMultiplier,
            part->HorizontalRecoilMultiplier, part->SpreadMultiplier, part->DeadzoneMultiplier,
            part->ADS_Speed_Multiplier, part->LowReadyOffset, static_cast<int>(part->MagazineAmmoIncrease));
    }

    std::string note;
    const neoai::WeaponData filled = Filled(info, &note);
    if (!note.empty()) Log("  taken from NeoAI.ini: %s", note.c_str());
    const neoai::WeaponProfile p = neoai::BuildWeaponProfile(filled, neoai::WeaponProfile{});
    Log("  works out as: %.0f rounds a minute, %d round magazine, %d a shot, spread %.2f deg, reach %.0f cm, swing "
        "%.2f s, settle %.2f s, lag %.3f s, hold x%.2f, climb %.2f deg a round, free aim %.2f/%.2f deg, blocked "
        "within %.0f cm, modes %u, burst %d",
        p.roundsPerMinute, p.magazineCapacity, p.pelletsPerShot, p.baseSpreadDegrees, p.handling.reachCm,
        p.handling.swingSeconds, p.settleSeconds, p.handling.lagSeconds, p.handling.holdFactor,
        p.handling.climbDegrees, p.handling.freeAimDegrees, p.handling.freeAimAdsDegrees, p.handling.blockedCm,
        p.fireModes, p.burstCount);
}

}  // namespace

neoai::ammo::Count Ammo(const SDK::ABaseMagazineWeapon* weapon) {
    int rounds[32];
    const int count = std::clamp(weapon->Magazines.Num(), 0, 32);
    for (int i = 0; i < count; ++i) rounds[i] = weapon->Magazines[i].Ammo;
    if (!game::IsA(weapon, SDK::AShotgun::StaticClass())) {
        return neoai::ammo::Magazines(rounds, count, weapon->MagIndex);
    }
    return neoai::ammo::Shells(static_cast<const SDK::AShotgun*>(weapon)->Shells.Num(), rounds, count);
}

WeaponKind KindOf(const SDK::ABaseMagazineWeapon* weapon) {
    switch (weapon->ItemClass) {
        case SDK::EItemClass::IC_Pistol: return WeaponKind::Pistol;
        case SDK::EItemClass::IC_SMG:
            return Chambered(weapon, {"57x28", "4.6x30"}) ? WeaponKind::Pdw : WeaponKind::Smg;
        case SDK::EItemClass::IC_Shotgun: return WeaponKind::Shotgun;
        case SDK::EItemClass::IC_LMG: return WeaponKind::Lmg;
        case SDK::EItemClass::IC_Sniper: return WeaponKind::Sniper;
        case SDK::EItemClass::IC_LessLethal: return WeaponKind::LessLethal;
        default: return Chambered(weapon, {"762x51"}) ? WeaponKind::BattleRifle : WeaponKind::Rifle;
    }
}

const Info& Read(SDK::ABaseMagazineWeapon* weapon, double now) {
    Entry& entry = g_weapons[weapon];
    if (entry.info.index != weapon->Index) entry = {};  // a new weapon at an old address
    Info& info = entry.info;
    if (info.index < 0 || now - info.readAt >= kReadAgainSeconds || now < info.readAt) {
        info.index = weapon->Index;
        info.readAt = now;
        info.data = Data(weapon);
        if (info.name.empty()) info.name = ShortName(weapon);
        // Only once it is in somebody's hands: before that the attachments may be missing.
        if (!entry.logged && weapon->GetOwner()) {
            entry.logged = true;
            LogValues(weapon, info);
        }
    }
    return info;
}

neoai::WeaponData Filled(const Info& info, std::string* note) {
    neoai::WeaponData data = info.data;
    char text[96];
    if (data.itemWeight <= 0) {
        if (const float weight = WeightFor(info.name); weight > 0) {
            data.itemWeight = weight;
            std::snprintf(text, sizeof text, "weight %.2f kg", weight);
            if (note) *note += text;
        }
    }
    if (const Recoil* recoil = RecoilFor(info.name)) {
        if (data.recoilPattern.empty() || recoil->replace) {
            data.recoilPattern = recoil->pattern;
            data.recoilYawZeroed = recoil->dropYaw;
            data.firstShotRecoil = recoil->firstShot;
            data.adsRecoilMultiplier = recoil->ads;
            data.recoilMultiplierPitch = recoil->growthPitch;
            data.recoilMultiplierYaw = recoil->growthYaw;
            data.recoilReturnPercentage = recoil->returnShare;
            data.recoilReturnInterpSpeed = recoil->returnSpeed;
            std::snprintf(text, sizeof text, "recoil (%zu steps, first pitch %.2f yaw %.2f%s, first shot x%.2f, ads x%.2f)",
                          recoil->pattern.size(), recoil->pattern.front().pitchDegrees,
                          recoil->pattern.front().yawDegrees, recoil->dropYaw ? ", yaw dropped" : "",
                          recoil->firstShot, recoil->ads);
            if (note) *note += (note->empty() ? "" : ", ") + std::string(text);
        }
    }
    return data;
}

namespace {

float MeanPitch(SDK::ABaseMagazineWeapon* w) {
    float sum = 0;
    for (int i = 0; i < w->RecoilPattern.Num(); ++i) sum += static_cast<float>(w->RecoilPattern[i].Pitch);
    return w->RecoilPattern.Num() ? sum / static_cast<float>(w->RecoilPattern.Num()) : 0.0f;
}

void GiveBack(SDK::ABaseMagazineWeapon* w, const Original& was) {
    for (int i = 0; i < w->RecoilPattern.Num() && i < static_cast<int>(was.pattern.size()); ++i) {
        w->RecoilPattern[i] = was.pattern[i];
    }
    w->FirstShotRecoil = was.firstShot;
    w->ADSRecoilMultiplier = was.ads;
    w->RecoilMultiplierPitch = was.growthPitch;
    w->RecoilMultiplierYaw = was.growthYaw;
    w->RecoilReturnPercentage = was.returnShare;
    w->RecoilReturnInterpSpeed = was.returnSpeed;
}

}  // namespace

void Tune(SDK::ABaseMagazineWeapon* weapon) {
    const auto found = g_weapons.find(weapon);
    if (found == g_weapons.end() || found->second.info.index != weapon->Index) return;  // Read comes first
    const std::string& name = found->second.info.name;
    auto saved = g_tuned.find(weapon);
    if (saved != g_tuned.end() && saved->second.index != weapon->Index) {
        g_tuned.erase(saved);
        saved = g_tuned.end();
    }
    const Recoil* recoil = RecoilFor(name);
    // The pattern is written over the game's own, step for step: a gun with none, or with a
    // different number of steps, is left alone.
    if (!recoil || !recoil->replace || static_cast<int>(recoil->pattern.size()) != weapon->RecoilPattern.Num()) {
        if (saved != g_tuned.end()) {
            GiveBack(weapon, saved->second);
            g_tuned.erase(saved);
            Log("recoil of %s given back to the game's", name.c_str());
        }
        return;
    }
    const bool first = saved == g_tuned.end();
    if (first) {
        Original was;
        was.index = weapon->Index;
        for (int i = 0; i < weapon->RecoilPattern.Num(); ++i) was.pattern.push_back(weapon->RecoilPattern[i]);
        was.firstShot = weapon->FirstShotRecoil;
        was.ads = weapon->ADSRecoilMultiplier;
        was.growthPitch = weapon->RecoilMultiplierPitch;
        was.growthYaw = weapon->RecoilMultiplierYaw;
        was.returnShare = weapon->RecoilReturnPercentage;
        was.returnSpeed = weapon->RecoilReturnInterpSpeed;
        g_tuned.emplace(weapon, std::move(was));
    }
    const float meanBefore = MeanPitch(weapon), firstBefore = weapon->FirstShotRecoil,
                adsBefore = weapon->ADSRecoilMultiplier;
    for (int i = 0; i < weapon->RecoilPattern.Num(); ++i) {
        weapon->RecoilPattern[i].Pitch = recoil->pattern[i].pitchDegrees;
        weapon->RecoilPattern[i].Yaw = recoil->pattern[i].yawDegrees;
    }
    weapon->FirstShotRecoil = recoil->firstShot;
    weapon->ADSRecoilMultiplier = recoil->ads;
    weapon->RecoilMultiplierPitch = recoil->growthPitch;
    weapon->RecoilMultiplierYaw = recoil->growthYaw;
    weapon->RecoilReturnPercentage = recoil->returnShare;
    weapon->RecoilReturnInterpSpeed = recoil->returnSpeed;
    if (first) {
        Log("recoil of %s written into the weapon: mean pitch %.2f -> %.2f, first shot x%.2f -> x%.2f, "
            "ads x%.2f -> x%.2f",
            name.c_str(), meanBefore, MeanPitch(weapon), firstBefore, weapon->FirstShotRecoil, adsBefore,
            weapon->ADSRecoilMultiplier);
    }
}

void SteadyOnTheMove(SDK::ABaseMagazineWeapon* weapon, bool heldByAi) {
    auto saved = g_steadied.find(weapon);
    if (saved != g_steadied.end() && saved->second.first != weapon->Index) {
        g_steadied.erase(saved);
        saved = g_steadied.end();
    }
    if (!heldByAi) {
        if (saved != g_steadied.end()) {
            weapon->VelocitySpreadMultiplier = saved->second.second;
            g_steadied.erase(saved);
        }
        return;
    }
    if (weapon->VelocitySpreadMultiplier == 0) return;
    if (saved == g_steadied.end()) {
        g_steadied.emplace(weapon, std::pair{weapon->Index, weapon->VelocitySpreadMultiplier});
        Log("%s held by AI: the game's %.4f degrees of spread per cm/s taken off", ShortName(weapon).c_str(),
            weapon->VelocitySpreadMultiplier);
    }
    weapon->VelocitySpreadMultiplier = 0;
    const auto read = g_weapons.find(weapon);
    if (read != g_weapons.end() && read->second.info.index == weapon->Index) {
        read->second.info.data.velocitySpreadMultiplier = 0;
    }
}

void RestoreTuned() {
    for (const auto& [weapon, was] : g_steadied) {
        if (game::IsAlive(weapon, was.first)) weapon->VelocitySpreadMultiplier = was.second;
    }
    g_steadied.clear();
    for (const auto& [weapon, was] : g_tuned) {
        if (game::IsAlive(weapon, was.index)) {
            GiveBack(weapon, was);
            Log("recoil of %s given back to the game's", ShortName(weapon).c_str());
        }
    }
    g_tuned.clear();
}

void Clear() {
    g_weapons.clear();
    g_tuned.clear();
    g_steadied.clear();
}

}  // namespace mod::weapons
