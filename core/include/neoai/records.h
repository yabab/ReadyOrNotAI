// The game keeps the data of a team's order in one record per team and kind of order, and an
// officer's activity reads it for as long as they follow that order (docs/design.md, "SWAT
// orders"). An order to one officer writes the same record, so whoever of the team was still on
// it would follow the new one: the record is set aside for the length of the order and put back
// after it. The part that needs no engine.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace neoai::records {

constexpr int kTeams = 3;  // entries in each of USWATManager's maps
constexpr std::size_t kLargest = 0x120;
constexpr std::size_t kListBytes = 16;  // a TArray: data, count, capacity

struct Kind {
    const char* name;
    std::size_t at;                    // the map in USWATManager
    std::size_t stride;                // of its entries
    std::size_t size;                  // of a record
    std::array<std::size_t, 2> lists;  // the TArrays a record owns; 0: none
};

constexpr std::array<Kind, 3> kKinds{{
    {"stack up", 0x698, 0xB8, 0xA8, {0x68, 0}},     // FSharedStackUpData
    {"breach", 0x2D8, 0x130, 0x120, {0x68, 0xF8}},  // FSharedBreachData
    {"fall in", 0x8F0, 0x68, 0x58, {0, 0}},         // FSharedFallInData
}};

// Where the map says how many entries it has, and where one entry's record is.
constexpr std::size_t CountAt(const Kind& kind) { return kind.at + kTeams * kind.stride; }
constexpr std::size_t RecordAt(const Kind& kind, int team) { return kind.at + team * kind.stride + 8; }

using Bytes = std::array<std::uint8_t, kLargest>;

inline void EmptyLists(const Kind& kind, std::uint8_t* record) {
    for (const std::size_t list : kind.lists) {
        if (list) std::memset(record + list, 0, kListBytes);
    }
}

// Before the order. The game empties and refills a record's lists where they are, so they are
// taken out of it: the order makes new ones and `saved` keeps the old.
inline void SetAside(const Kind& kind, std::uint8_t* live, Bytes& saved) {
    std::memcpy(saved.data(), live, kind.size);
    EmptyLists(kind, live);
}

// After the order: `saved` goes back. What the order wrote goes to `written` first, and true is
// returned; false when the order left the record alone.
inline bool PutBack(const Kind& kind, std::uint8_t* live, const Bytes& saved, Bytes& written) {
    Bytes untouched = saved;
    EmptyLists(kind, untouched.data());
    const bool wrote = std::memcmp(live, untouched.data(), kind.size) != 0;
    if (wrote) std::memcpy(written.data(), live, kind.size);
    std::memcpy(live, saved.data(), kind.size);
    return wrote;
}

// What an officer was told on their own goes back to the team's place for their next order: the
// game looks there to see, for one, whether those told are already stacked at its door. What was
// there goes to their buffer. Swapped, so that each list keeps one owner.
inline void Exchange(const Kind& kind, std::uint8_t* live, Bytes& own) {
    std::swap_ranges(live, live + kind.size, own.data());
}

}  // namespace neoai::records
