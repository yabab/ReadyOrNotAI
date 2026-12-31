// Stress, morale, suppression, reaction time and ammunition.
#include <numeric>

#include "math.h"

namespace neoai {
namespace {

using detail::Clamp;
using detail::Clamp01;

const StressSpec& Spec(const Tuning::Stress& s, StressEvent event) {
    switch (event) {
        case StressEvent::ShoutedAt: return s.shoutedAt;
        case StressEvent::ScreamNearby: return s.screamNearby;
        case StressEvent::GunshotNearby: return s.gunshotNearby;
        case StressEvent::ShotAt: return s.shotAt;
        case StressEvent::Wounded: return s.wounded;
        case StressEvent::FlashbangNearby: return s.flashbangNearby;
        case StressEvent::StingerOrGas: return s.stingerOrGas;
        case StressEvent::NineBang: return s.nineBang;
        case StressEvent::DoorBreached: return s.doorBreached;
        case StressEvent::AllyDown: return s.allyDown;
        case StressEvent::Surprised: return s.surprised;
        case StressEvent::Stunned: return s.stunned;
    }
    return s.shoutedAt;
}

}  // namespace

float ApplyStress(float current, StressEvent event, float distance, Skill skill) {
    const auto& s = GetTuning().stress;
    const auto& [gain, full, zero] = Spec(s, event);
    const float away = Clamp(distance, 0, 10000000);
    float reach = 1.0f;
    if (away > full) reach = away >= zero ? 0.0f : (zero - away) / (zero - full);

    // Each event takes a share of the calm that is left: it accumulates and saturates.
    const float level = Clamp01(current);
    const float share = Clamp01(gain * reach * s.susceptibility[detail::Index(skill)]);
    return Clamp01(level + (1.0f - level) * share);
}

float DecayStress(float current, float seconds, Skill skill) {
    const float halfLife = GetTuning().stress.halfLifeSeconds[detail::Index(skill)];
    return Clamp01(current) * detail::Remaining(seconds, halfLife);
}

float AimedAtStress(float current, float seconds, Skill skill) {
    const auto& s = GetTuning().stress;
    const float level = Clamp01(current);
    if (!(seconds > 0)) return level;
    // The same however the time is cut up.
    const float rate = s.aimedAtPerSecond * s.susceptibility[detail::Index(skill)];
    return Clamp01(1.0f - (1.0f - level) * std::exp(-rate * seconds));
}

float ApplyMorale(float current, MoraleEvent event, Skill skill) {
    const auto& m = GetTuning().morale;
    float change = 0;
    switch (event) {
        case MoraleEvent::AllyDown: change = m.allyDown; break;
        case MoraleEvent::AllySurrendered: change = m.allySurrendered; break;
        case MoraleEvent::Wounded: change = m.wounded; break;
        case MoraleEvent::Flashed: change = m.flashed; break;
        case MoraleEvent::OutOfAmmo: change = m.outOfAmmo; break;
        case MoraleEvent::EnemyDown: change = m.enemyDown; break;
        case MoraleEvent::AllyArrived: change = m.allyArrived; break;
    }
    // Training softens blows; it does not dampen good news.
    if (change < 0) change *= GetTuning().stress.susceptibility[detail::Index(skill)];
    return Clamp01(Clamp01(current) + change);
}

float RecoverMorale(float current, float seconds) {
    const float halfLife = GetTuning().morale.recoveryHalfLifeSeconds;
    return 1.0f - (1.0f - Clamp01(current)) * detail::Remaining(seconds, halfLife);
}

bool InCompany(float distanceCm, bool clearLine, float secondsSinceSeen) {
    const auto& c = GetTuning().company;
    if (!(distanceCm >= 0)) return false;
    if (clearLine && distanceCm <= c.nearCm) return true;
    return secondsSinceSeen >= 0 && secondsSinceSeen <= c.seenSeconds && distanceCm <= c.awareCm;
}

int CompanyCounted(int companions) {
    return std::clamp(companions, 0, static_cast<int>(GetTuning().company.most));
}

float ArrivalStress(float stress) {
    return Clamp01(stress) * (1.0f - Clamp01(GetTuning().company.arrivalRelief));
}

float CompanyStress(float stress, int companions, float seconds) {
    const float level = Clamp01(stress);
    const int count = CompanyCounted(companions);
    if (count == 0) return level;
    return level * detail::Remaining(seconds, GetTuning().company.stressHalfLifeSeconds / static_cast<float>(count));
}

float CompanyMorale(float morale, int companions, float seconds) {
    const float level = Clamp01(morale);
    const int count = CompanyCounted(companions);
    if (count == 0) return level;
    const float halfLife = GetTuning().company.moraleHalfLifeSeconds / static_cast<float>(count);
    return 1.0f - (1.0f - level) * detail::Remaining(seconds, halfLife);
}

float ApplySuppression(float current, float missDistance, const Composure& composure) {
    const float level = Clamp01(current);
    const float reach = std::max(composure.reachCm, 1.0f);
    if (!(missDistance >= 0) || missDistance >= reach) return level;
    const float gain = Clamp01(GetTuning().suppression.gain * Clamp(composure.build, 0, 100));
    return Clamp01(level + (1.0f - level) * gain * (1.0f - missDistance / reach));
}

float DecaySuppression(float current, float seconds, const Composure& composure) {
    return Clamp01(current) * detail::Remaining(seconds, composure.halfLife);
}

Ammo::Ammo(int capacity, int spareMagazines, int loaded)
    : capacity_(std::max(capacity, 0)),
      loaded_(loaded < 0 ? capacity_ : std::min(loaded, capacity_)),
      spares_(static_cast<std::size_t>(std::max(spareMagazines, 0)), capacity_) {}

bool Ammo::Fire() {
    if (loaded_ <= 0) return false;
    --loaded_;
    return true;
}

bool Ammo::CanReload() const {
    return std::any_of(spares_.begin(), spares_.end(),
                       [this](int rounds) { return rounds > loaded_; });
}

bool Ammo::Reload() {
    if (!CanReload()) return false;
    // The partial magazine goes back in the pouch.
    std::swap(loaded_, *std::max_element(spares_.begin(), spares_.end()));
    return true;
}

int Ammo::SpareMagazines() const {
    return static_cast<int>(
        std::count_if(spares_.begin(), spares_.end(), [](int rounds) { return rounds > 0; }));
}

int Ammo::Total() const { return std::accumulate(spares_.begin(), spares_.end(), loaded_); }

}  // namespace neoai
