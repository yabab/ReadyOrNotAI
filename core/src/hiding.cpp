// When somebody comes out of a hiding spot (neoai/hiding.h).
#include "neoai/hiding.h"

#include <algorithm>
#include <array>

#include "math.h"
#include "neoai/tuning.h"

namespace neoai {
namespace {

float Between(const std::array<float, 2>& range, float share) { return range[0] + (range[1] - range[0]) * share; }

}  // namespace

HidingTimes DrawHiding(std::uint64_t seed) {
    const auto& h = GetTuning().hiding;
    return {Between(h.staySeconds, detail::Uniform(seed, 31)), Between(h.quietSeconds, detail::Uniform(seed, 32))};
}

const char* ComesOutName(ComesOut why) {
    switch (why) {
        case ComesOut::No: return "stays in";
        case ComesOut::Found: return "found";
        case ComesOut::HadEnough: return "has had enough of it";
        case ComesOut::Quiet: return "hears nobody about";
    }
    return "stays in";
}

ComesOut Leaves(const HidingInput& input) {
    // Behind a door it takes the door open and somebody looking in. Elsewhere a gun on where
    // they are does as well.
    if (input.seen || (input.gunOnThem && !input.door)) return ComesOut::Found;
    if (input.hidden >= input.times.stay) return ComesOut::HadEnough;
    if (input.sinceNoise >= input.times.quiet) return ComesOut::Quiet;
    return ComesOut::No;
}

float SpotWorth(const SpotInput& input) {
    const float radius = GetTuning().hiding.radiusCm;
    if (input.walk < 0 || input.walk > radius || input.inSight) return -1;
    // Not past them, nor at them.
    if (input.closest < std::min(input.toDanger - 100.0f, 500.0f)) return -1;
    return 1.0f - input.walk / std::max(radius, 1.0f);
}

}  // namespace neoai
