// What a gun holds and what there is to reload it with, counted from the magazines the game
// keeps. The part that needs no engine.
#pragma once

namespace neoai::ammo {

struct Count {
    int loaded = 0;  // rounds in the gun
    int total = 0;   // those and all it can be reloaded with
    int spares = 0;  // other magazines, or a shotgun's slots of shells, that still hold some
};

// A magazine weapon: `rounds` has every magazine carried, `current` says which is in the gun.
inline Count Magazines(const int* rounds, int count, int current) {
    Count c;
    for (int i = 0; i < count; ++i) {
        c.total += rounds[i];
        if (i == current) c.loaded = rounds[i];
        else if (rounds[i] > 0) ++c.spares;
    }
    return c;
}

// A shotgun keeps the shells in the gun apart from the ones carried, which are in slots that
// feed it a shell at a time: none of the slots is in the gun.
inline Count Shells(int loaded, const int* slots, int count) {
    Count c = Magazines(slots, count, -1);
    c.loaded = loaded;
    c.total += loaded;
    return c;
}

}  // namespace neoai::ammo
