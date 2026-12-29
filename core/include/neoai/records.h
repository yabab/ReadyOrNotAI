// The game keeps what an order is about in one record per team and kind of order, in the squad
// manager, and an officer's activity reads it there for as long as they follow the order
// (docs/design.md, "SWAT orders"): an order to one officer writes over what the rest of the team
// are working from. A team's own orders are left to work that way. For an order to one officer the
// team's records are set aside and put back after it, and what it wrote is moved into a record of
// NeoAI's that only they read. The part that needs no engine.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace neoai::records {

constexpr int kTeams = 3;  // entries in each of USWATManager's maps: gold, red and blue
constexpr std::size_t kLargest = 0x120;
constexpr std::size_t kListBytes = 16;  // a TArray: data, count, capacity

struct Kind {
    const char* name;
    std::size_t at;                    // the map in USWATManager
    std::size_t stride;                // of its entries
    std::size_t size;                  // of a record
    std::array<std::size_t, 2> lists;  // the TArrays of officers a record owns; 0: none
    std::size_t checker;               // one officer it names, the door checker; 0: none
};

constexpr std::array<Kind, 4> kKinds{{
    {"team", 0xA58, 0x60, 0x50, {0, 0}, 0},               // FSharedTeamData
    {"stack up", 0x698, 0xB8, 0xA8, {0x68, 0}, 0x60},     // FSharedStackUpData
    {"breach", 0x2D8, 0x130, 0x120, {0x68, 0xF8}, 0x60},  // FSharedBreachData
    {"fall in", 0x8F0, 0x68, 0x58, {0, 0}, 0},            // FSharedFallInData
}};

// The map of each team's current order: a pointer to one of the records above, or null.
constexpr Kind kCurrent{"current order", 0xBA8, 0x18, 8, {0, 0}, 0};

// Where a map says how many entries it has, and where one entry's record is.
constexpr std::size_t CountAt(const Kind& kind) { return kind.at + kTeams * kind.stride; }
constexpr std::size_t RecordAt(const Kind& kind, int entry) { return kind.at + entry * kind.stride + 8; }

// Which entry of the map is `team`'s (ETeamType), or -1. All three are made as a level starts.
inline int EntryOf(const Kind& kind, const std::uint8_t* manager, std::uint8_t team) {
    std::int32_t count = 0;
    std::memcpy(&count, manager + CountAt(kind), sizeof count);
    if (count != kTeams) return -1;
    for (int entry = 0; entry < kTeams; ++entry) {
        if (manager[kind.at + entry * kind.stride] == team) return entry;
    }
    return -1;
}

using Bytes = std::array<std::uint8_t, kLargest>;

struct List {  // a TArray of officers
    const void** data;
    std::int32_t count, capacity;
};
static_assert(sizeof(List) == kListBytes);

inline List ListOf(const std::uint8_t* record, std::size_t at) {
    List list;
    std::memcpy(&list, record + at, sizeof list);
    return list;
}

inline void EmptyLists(const Kind& kind, std::uint8_t* record) {
    for (const std::size_t list : kind.lists) {
        if (list) std::memset(record + list, 0, kListBytes);
    }
}

// Moves a record, its lists with it: `from` is left with empty ones.
inline void Move(const Kind& kind, std::uint8_t* from, std::uint8_t* to) {
    std::memcpy(to, from, kind.size);
    EmptyLists(kind, from);
}

// Frees a record's lists and leaves them empty.
template <class Release>
void Drop(const Kind& kind, std::uint8_t* record, Release&& release) {
    for (const std::size_t at : kind.lists) {
        if (!at) continue;
        if (const List list = ListOf(record, at); list.data) release(list.data);
    }
    EmptyLists(kind, record);
}

// A copy of `from` in `to`, with lists of its own (`to` must own none) that name only the
// officers `keep` says, and no door checker but one of them.
template <class Keep, class Allocate>
void Copy(const Kind& kind, const std::uint8_t* from, std::uint8_t* to, Keep&& keep, Allocate&& allocate) {
    std::memcpy(to, from, kind.size);
    EmptyLists(kind, to);
    for (const std::size_t at : kind.lists) {
        if (!at) continue;
        const List all = ListOf(from, at);
        if (all.count <= 0) continue;
        List own{static_cast<const void**>(allocate(all.count * sizeof(void*))), 0, all.count};
        if (!own.data) continue;
        for (int i = 0; i < all.count; ++i) {
            if (keep(all.data[i])) own.data[own.count++] = all.data[i];
        }
        std::memcpy(to + at, &own, sizeof own);
    }
    if (kind.checker) {
        const void* checker = nullptr;
        std::memcpy(&checker, to + kind.checker, sizeof checker);
        if (checker && !keep(checker)) std::memset(to + kind.checker, 0, sizeof checker);
    }
}

// Whether `record` says anything else than Copy(from, keep) would put there.
template <class Keep>
bool Changed(const Kind& kind, const std::uint8_t* record, const std::uint8_t* from, Keep&& keep) {
    Bytes now{}, then{};
    std::memcpy(now.data(), record, kind.size);
    std::memcpy(then.data(), from, kind.size);
    EmptyLists(kind, now.data());
    EmptyLists(kind, then.data());
    if (kind.checker) {
        const void* checker = nullptr;
        std::memcpy(&checker, then.data() + kind.checker, sizeof checker);
        if (checker && !keep(checker)) std::memset(then.data() + kind.checker, 0, sizeof checker);
    }
    if (now != then) return true;
    for (const std::size_t at : kind.lists) {
        if (!at) continue;
        const List a = ListOf(record, at), b = ListOf(from, at);
        int i = 0;
        for (int j = 0; j < b.count; ++j) {
            if (!keep(b.data[j])) continue;
            if (i >= a.count || a.data[i] != b.data[j]) return true;
            ++i;
        }
        if (i != a.count) return true;
    }
    return false;
}

// One team's places in the manager, as they were when set aside: byte for byte, so its lists are
// still those very lists.
struct Aside {
    std::array<std::uint8_t*, kKinds.size()> places;  // where the records lie
    std::array<Bytes, kKinds.size()> records;
    std::uint8_t* currentAt;  // where the team's current order is noted
    std::uint8_t* current;
};

// False, with nothing to put back, while the manager has no entry for the team.
inline bool SetAside(std::uint8_t* manager, std::uint8_t team, Aside& out) {
    const int noted = EntryOf(kCurrent, manager, team);
    if (noted < 0) return false;
    for (std::size_t k = 0; k < kKinds.size(); ++k) {
        const int entry = EntryOf(kKinds[k], manager, team);
        if (entry < 0) return false;
        out.places[k] = manager + RecordAt(kKinds[k], entry);
        std::memcpy(out.records[k].data(), out.places[k], kKinds[k].size);
    }
    out.currentAt = manager + RecordAt(kCurrent, noted);
    std::memcpy(&out.current, out.currentAt, sizeof out.current);
    return true;
}

// Whatever the places hold by then must own no lists.
inline void PutBack(const Aside& aside) {
    for (std::size_t k = 0; k < kKinds.size(); ++k) {
        std::memcpy(aside.places[k], aside.records[k].data(), kKinds[k].size);
    }
    std::memcpy(aside.currentAt, &aside.current, sizeof aside.current);
}

}  // namespace neoai::records
