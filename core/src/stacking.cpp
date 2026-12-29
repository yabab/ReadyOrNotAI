#include <neoai/stacking.h>

namespace neoai::stacking {
namespace {

// The front-most free spot of an area, or -1.
int Free(const std::vector<Spot>& spots, int area) {
    int best = -1;
    for (int i = 0; i < static_cast<int>(spots.size()); ++i) {
        if (spots[i].area != area || spots[i].taken) continue;
        if (best < 0 || spots[i].place < spots[best].place) best = i;
    }
    return best;
}

int Taken(const std::vector<Spot>& spots, int area) {
    int count = 0;
    for (const Spot& spot : spots) count += spot.area == area && spot.taken ? 1 : 0;
    return count;
}

}  // namespace

int Seat(const std::vector<Spot>& spots, bool front, int style, int had) {
    const int left = LeftArea(front), right = RightArea(front);
    const int onLeft = Free(spots, left), onRight = Free(spots, right);
    if (onLeft < 0) return onRight;
    if (onRight < 0) return onLeft;
    if (style == kLeft) return onLeft;
    if (style == kRight) return onRight;
    const int lefts = Taken(spots, left), rights = Taken(spots, right);
    if (lefts != rights) return lefts < rights ? onLeft : onRight;
    if (had == left) return onLeft;
    if (had == right) return onRight;
    return spots[onLeft].walk <= spots[onRight].walk ? onLeft : onRight;
}

}  // namespace neoai::stacking
