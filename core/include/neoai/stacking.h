// Where an officer stands at a door others are already stacked on (docs/design.md, "SWAT
// officers"). The part that needs no engine.
#pragma once

#include <vector>

namespace neoai::stacking {

// The game's EStackUpStyle: what an order asks for. Anything else leaves the side open.
constexpr int kLeft = 2, kRight = 3;

// The game's EStackupGenArea for the left and right of a doorway, as whoever gave the order
// saw it: from the door's front (front left 1, front right 2) or from its back (3 and 4).
constexpr int LeftArea(bool front) { return front ? 2 : 3; }
constexpr int RightArea(bool front) { return front ? 1 : 4; }

// One of the door's places to stand.
struct Spot {
    int area;
    int place;   // 0: the front of the line
    bool taken;  // someone else has it
    float walk;  // cm from the officer
};

// The spot an officer takes: the front-most free one on the side they were sent to, or on the
// other side when that one is full. With the side left open, the side with fewer on it; `had`
// (the area they had, 0 for none) when both have as many, so that being seated again does not
// move them across, and else the nearer one. -1: none is free.
int Seat(const std::vector<Spot>& spots, bool front, int style, int had);

}  // namespace neoai::stacking
