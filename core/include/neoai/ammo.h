// What a gun holds, what there is to reload it with and of which type, from the magazines the
// game keeps. The part that needs no engine.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include <neoai/names.h>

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

// --- Types of ammunition ----------------------------------------------------------------
// What a round is for, from its row in the game's ammunition table ("556x45FMJ", "12gaSlug").
enum class Variety {
    Other,      // beanbags, pepperballs, breaching rounds...: like nothing but themselves
    Piercing,   // the game's AP, and slugs
    Expanding,  // hollow points, and buckshot
};

inline Variety VarietyOf(std::string_view row) {
    const auto has = [&](std::string_view part) { return names::Has(row, part); };
    const bool endsAp = row.size() >= 2 && names::Is(row.substr(row.size() - 2), "AP");
    if (has("FMJ") || has("Slug") || endsAp) return Variety::Piercing;
    if (has("JHP") || has("Buck")) return Variety::Expanding;
    return Variety::Other;
}

// A type a gun takes, and how many rounds of it are carried for the gun, those in it included.
struct Carried {
    std::string row;
    int rounds = 0;
};

// Which of a gun's `types` answers to `lead`, the row somebody else has changed to: the same
// one, or else the same variety in the gun's own calibre, the one there is most of. Only one that
// is carried; -1 when none does.
inline int Answer(std::string_view lead, const std::vector<Carried>& types) {
    int best = -1;
    const Variety wanted = VarietyOf(lead);
    for (int i = 0; i < static_cast<int>(types.size()); ++i) {
        const Carried& type = types[i];
        if (type.rounds <= 0) continue;
        if (names::Is(type.row, lead)) return i;
        if (wanted == Variety::Other || VarietyOf(type.row) != wanted) continue;
        if (best < 0 || type.rounds > types[best].rounds) best = i;
    }
    return best;
}

// The type last put into a shotgun: `shells` has the one to be fired next at the end, and a new
// one goes in before it. -1 when it is empty.
inline int LastLoaded(const int* shells, int count) {
    return count >= 2 ? shells[count - 2] : count == 1 ? shells[0] : -1;
}

}  // namespace neoai::ammo
