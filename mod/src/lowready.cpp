#include "lowready.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <string>
#include <unordered_map>

#include <neoai/core.h>

#include "game.h"
#include "log.h"
#include "weapons.h"

namespace mod::lowready {
namespace {

// Past a muzzle the game gives every gun this much before lowering it. A pistol is held out
// at arm's length and needs more: with this, what the player's own pistols have by hand.
constexpr float kTipCm = 5.0f;
constexpr float kArmCm = 20.0f;

// Cooked with a box twice the mesh across and along (checked against their vertices; the
// other weapon and part meshes have true boxes).
constexpr const char* kDoubled[] = {
    "Pistol_SuppressorSmall", "Pistol_FlashHider", "SMG_Compensator", "Pistol_SightMount",
    "Foregrip_AFG", "Foregrip_Stubby", "SK_Grip_VFG", "sk_light_PEQ15",
    "SK_Rifle_M14_Attachment_ShortBarrel", "SK_Shotgun_M1014_Attachment_Barrel",
    "SK_Launcher_M320", "sk_pepperspray",
};

struct Changed {
    int index;                 // tells a recycled pointer from the original
    float lowReady, pushback;  // the game's own
};
std::unordered_map<SDK::ABaseMagazineWeapon*, Changed> g_changed;

struct Point {
    double x, y, z;
};

Point Turn(const SDK::FQuat& r, double x, double y, double z) {
    const neoai::Quat q{r.X, r.Y, r.Z, r.W};
    const neoai::Quat v = q * neoai::Quat{x, y, z, 0} * neoai::Conjugate(q);
    return {v.x, v.y, v.z};
}

// The mesh a component shows, or null.
SDK::USkeletalMesh* MeshOf(SDK::USkeletalMeshComponent* part) {
    SDK::USkinnedAsset* asset = part->SkinnedAsset;
    if (!game::IsAlive(asset) || !game::IsA(asset, SDK::USkeletalMesh::StaticClass())) return nullptr;
    return static_cast<SDK::USkeletalMesh*>(asset);
}

// How far the furthest corner of a mesh's box lies from `grip` along `forward`, or 0.
double Front(SDK::USkeletalMeshComponent* part, const SDK::FVector& grip, const Point& forward) {
    SDK::USkeletalMesh* mesh = MeshOf(part);
    if (!mesh) return 0;
    const SDK::FBoxSphereBounds box = mesh->GetBounds();
    const std::string name = game::Name(mesh);
    const bool doubled = std::any_of(std::begin(kDoubled), std::end(kDoubled),
                                     [&](const char* one) { return name == one; });
    const double halfX = box.BoxExtent.X * (doubled ? 0.5 : 1), halfY = box.BoxExtent.Y * (doubled ? 0.5 : 1);
    const SDK::FTransform at = part->K2_GetComponentToWorld();
    double furthest = 0;
    for (int corner = 0; corner < 8; ++corner) {
        const double x = (box.Origin.X + (corner & 1 ? halfX : -halfX)) * at.Scale3D.X;
        const double y = (box.Origin.Y + (corner & 2 ? halfY : -halfY)) * at.Scale3D.Y;
        const double z = (box.Origin.Z + (corner & 4 ? 1 : -1) * box.BoxExtent.Z) * at.Scale3D.Z;
        const Point off = Turn(at.Rotation, x, y, z);
        furthest = std::max(furthest, (at.Translation.X + off.x - grip.X) * forward.x +
                                          (at.Translation.Y + off.y - grip.Y) * forward.y +
                                          (at.Translation.Z + off.z - grip.Z) * forward.z);
    }
    return furthest;
}

// A part that is the gun's barrel, longer or shorter, and not something put on the end.
bool IsBarrel(SDK::USkeletalMeshComponent* part) {
    SDK::USkeletalMesh* mesh = MeshOf(part);
    if (!mesh) return false;
    std::string name = game::Name(mesh);
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return name.find("barrel") != std::string::npos || name.find("snubnose") != std::string::npos;
}

// How far the weapon as fitted reaches ahead of its grip, in cm; 0 when it cannot be told.
float Length(SDK::ABaseMagazineWeapon* weapon) {
    SDK::USkeletalMeshComponent* mesh = weapon->ItemMesh;
    if (!game::IsAlive(mesh)) return 0;
    const SDK::FTransform grip = mesh->K2_GetComponentToWorld();
    // Every weapon mesh points down its own Y.
    const Point forward = Turn(grip.Rotation, 0, 1, 0);
    static const SDK::FName muzzle = game::MakeName(L"tag_muzzle");

    double length, along;  // to the muzzle as the game measures it, and along the barrel
    if (mesh->DoesSocketExist(muzzle)) {
        const SDK::FVector tip = mesh->GetSocketLocation(muzzle);
        const double x = tip.X - grip.Translation.X, y = tip.Y - grip.Translation.Y, z = tip.Z - grip.Translation.Z;
        length = std::sqrt(x * x + y * y + z * z);
        along = x * forward.x + y * forward.y + z * forward.z;
    } else {
        length = along = Front(mesh, grip.Translation, forward);  // a shotgun with no muzzle bone, say
    }
    // Barrels, silencers and whatever else is fitted out in front.
    for (SDK::UWeaponAttachment* part : {weapon->MuzzleAttachment, weapon->OverbarrelAttachment,
                                         weapon->UnderbarrelAttachment, weapon->IlluminatorAttachment}) {
        if (!game::IsAlive(part) || part->bNullAttachmentOnly) continue;
        const double front = Front(part, grip.Translation, forward);
        if (IsBarrel(part) && front > along / 2) {
            length = along = front;
        } else if (front > along) {
            length += front - along;
            along = front;
        }
    }
    // Nothing a hand holds is shorter or longer than this: anything else was not measured.
    return length > 3 && length < 160 ? static_cast<float>(length) : 0.0f;
}

}  // namespace

void Fit(SDK::ABaseMagazineWeapon* weapon) {
    const float length = Length(weapon);
    if (!(length > 0)) return;
    const bool pistol = weapons::KindOf(weapon) == WeaponKind::Pistol;
    const float want = length + (pistol ? kArmCm : kTipCm);
    const float now = weapon->GetLowReadyRange();
    if (!std::isfinite(now) || std::fabs(now - want) < 2.0f) return;

    auto saved = g_changed.find(weapon);
    if (saved != g_changed.end() && saved->second.index != weapon->Index) {
        g_changed.erase(saved);
        saved = g_changed.end();
    }
    if (saved == g_changed.end()) {
        saved = g_changed.emplace(weapon, Changed{weapon->Index, weapon->LowReadyRangeOffset,
                                                  weapon->PushbackRangeOffset}).first;
    }
    weapon->LowReadyRangeOffset += want - now;
    // Where the gun starts to slide back is set by hand the same way.
    if (!pistol && weapon->PushbackRangeOffset > 0) weapon->PushbackRangeOffset = 0;
    Log("low ready: %s is lowered within %.0f cm, its own length as fitted%s (the game had %.0f)",
        game::ClassName(weapon).c_str(), want, pistol ? " and an arm" : "", now);
}

void Restore() {
    for (const auto& [weapon, was] : g_changed) {
        if (!game::IsAlive(weapon, was.index)) continue;
        weapon->LowReadyRangeOffset = was.lowReady;
        weapon->PushbackRangeOffset = was.pushback;
    }
    g_changed.clear();
}

void Clear() {
    g_changed.clear();
}

}  // namespace mod::lowready
