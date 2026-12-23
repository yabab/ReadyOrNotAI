// Small helpers shared by the core's translation units.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "neoai/core.h"

namespace neoai::detail {

constexpr float kDegreesPerRadian = 57.29577951308232f;

// NaN becomes `low`, so garbage from the game never propagates.
inline float Clamp(float value, float low, float high) {
    if (!(value >= low)) return low;
    return value > high ? high : value;
}

inline float Clamp01(float value) { return Clamp(value, 0.0f, 1.0f); }

inline float Logistic(float x) { return 1.0f / (1.0f + std::exp(-x)); }

inline std::size_t Index(Skill skill) {
    return static_cast<std::size_t>(std::clamp(static_cast<int>(skill), 0, 4));
}

inline std::uint64_t SplitMix64(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

// Uniform in (0, 1); `stream` separates independent draws from one seed.
inline float Uniform(std::uint64_t seed, std::uint64_t stream) {
    const std::uint64_t bits = SplitMix64(SplitMix64(seed) + stream);
    return (static_cast<float>(bits >> 41) + 0.5f) / 8388608.0f;  // 23 bits
}

// Multiplier that halves the distance to the resting value every `halfLife` seconds.
inline float Remaining(float seconds, float halfLife) {
    if (!(seconds > 0)) return 1.0f;
    return std::exp2(-seconds / std::max(halfLife, 0.001f));
}

}  // namespace neoai::detail
