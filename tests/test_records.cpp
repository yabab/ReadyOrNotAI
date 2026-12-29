#include "harness.h"

#include <neoai/records.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <set>
#include <vector>

using namespace neoai::records;

namespace {

constexpr std::size_t kDoor = 0x20;  // a field every kind has, standing for what an order is about

const int kAlpha = 0, kBravo = 1, kCharlie = 2;

// The engine's allocator, as far as records need one: what is held, to see that each list has
// one owner and is freed once.
struct Heap {
    std::set<const void*> held;
    int wrong = 0;  // frees of what was not held

    void* Allocate(std::size_t size) {
        void* memory = std::malloc(size);
        held.insert(memory);
        return memory;
    }
    void Release(const void* memory) {
        if (held.erase(memory)) {
            std::free(const_cast<void*>(memory));
        } else {
            ++wrong;
        }
    }
};

auto Allocating(Heap& heap) {
    return [&heap](std::size_t size) { return heap.Allocate(size); };
}
auto Releasing(Heap& heap) {
    return [&heap](const void* memory) { heap.Release(memory); };
}

// A record as the game would hold it: a door, the lists it owns and the door checker.
Bytes Make(const Kind& kind, Heap& heap, int door, std::vector<const int*> officers, const int* checker = nullptr) {
    Bytes record{};
    std::memcpy(record.data() + kDoor, &door, sizeof(door));
    for (const std::size_t at : kind.lists) {
        if (!at) continue;
        const int count = static_cast<int>(officers.size());
        List list{static_cast<const void**>(heap.Allocate(count * sizeof(void*))), count, count};
        for (int i = 0; i < count; ++i) list.data[i] = officers[i];
        std::memcpy(record.data() + at, &list, sizeof(list));
    }
    if (kind.checker) std::memcpy(record.data() + kind.checker, &checker, sizeof(checker));
    return record;
}

int DoorOf(const Bytes& record) {
    int door = 0;
    std::memcpy(&door, record.data() + kDoor, sizeof(door));
    return door;
}

std::vector<const void*> Named(const Bytes& record, std::size_t at) {
    const List list = ListOf(record.data(), at);
    return std::vector<const void*>(list.data, list.data + list.count);
}

const void* CheckerOf(const Kind& kind, const Bytes& record) {
    const void* checker = nullptr;
    std::memcpy(&checker, record.data() + kind.checker, sizeof(checker));
    return checker;
}

}  // namespace

// The offsets the game's own code reads the entry counts at, and writes their limits after.
TEST(records, counts_follow_the_three_entries) {
    CHECK(CountAt(kKinds[0]) == 0xB78);
    CHECK(CountAt(kKinds[1]) == 0x8C0);
    CHECK(CountAt(kKinds[2]) == 0x668);
    CHECK(CountAt(kKinds[3]) == 0xA28);
    CHECK(CountAt(kCurrent) == 0xBF0);
    CHECK(RecordAt(kKinds[1], 0) == 0x6A0);
    CHECK(RecordAt(kKinds[1], 1) == 0x758);
    for (const Kind& kind : kKinds) CHECK(kind.size <= kLargest);
}

TEST(records, a_teams_entry_is_found_by_its_key) {
    std::vector<std::uint8_t> manager(0xC60, 0);
    const Kind& kind = kKinds[1];
    const std::uint8_t keys[kTeams] = {5, 1, 2};  // gold, red, blue
    for (int entry = 0; entry < kTeams; ++entry) manager[kind.at + entry * kind.stride] = keys[entry];
    CHECK(EntryOf(kind, manager.data(), 1) == -1);  // the map is not filled yet
    const std::int32_t count = kTeams;
    std::memcpy(manager.data() + CountAt(kind), &count, sizeof count);
    CHECK(EntryOf(kind, manager.data(), 5) == 0);
    CHECK(EntryOf(kind, manager.data(), 1) == 1);
    CHECK(EntryOf(kind, manager.data(), 2) == 2);
    CHECK(EntryOf(kind, manager.data(), 7) == -1);
}

TEST(records, moving_takes_the_lists_along) {
    Heap heap;
    for (const Kind& kind : kKinds) {
        Bytes live = Make(kind, heap, 103, {&kAlpha, &kBravo});
        const Bytes before = live;
        Bytes own{};
        Move(kind, live.data(), own.data());
        CHECK(std::memcmp(own.data(), before.data(), kind.size) == 0);
        CHECK(DoorOf(live) == 103);
        for (const std::size_t at : kind.lists) {
            if (at) CHECK(ListOf(live.data(), at).data == nullptr);
        }
        Drop(kind, own.data(), Releasing(heap));
    }
    CHECK(heap.held.empty());
    CHECK(heap.wrong == 0);
}

// What the game is shown names only those it is shown for, in lists of its own.
TEST(records, a_copy_names_only_those_it_is_for) {
    Heap heap;
    for (const Kind& kind : kKinds) {
        const Bytes theirs = Make(kind, heap, 44, {&kAlpha, &kBravo, &kCharlie}, &kAlpha);
        const Bytes before = theirs;
        Bytes live{};
        const auto bravoAndCharlie = [](const void* officer) { return officer != &kAlpha; };
        Copy(kind, theirs.data(), live.data(), bravoAndCharlie, Allocating(heap));
        CHECK(DoorOf(live) == 44);
        CHECK(theirs == before);
        for (const std::size_t at : kind.lists) {
            if (!at) continue;
            CHECK(Named(live, at) == (std::vector<const void*>{&kBravo, &kCharlie}));
            CHECK(ListOf(live.data(), at).data != ListOf(theirs.data(), at).data);
        }
        if (kind.checker) CHECK(CheckerOf(kind, live) == nullptr);  // Alpha is not of them
        Bytes mine = theirs;
        Drop(kind, live.data(), Releasing(heap));
        Drop(kind, mine.data(), Releasing(heap));
    }
    CHECK(heap.held.empty());
    CHECK(heap.wrong == 0);
}

TEST(records, a_change_is_told_from_the_copy_it_was_made_from) {
    Heap heap;
    for (const Kind& kind : kKinds) {
        Bytes theirs = Make(kind, heap, 44, {&kAlpha, &kBravo}, &kBravo);
        const auto bravo = [](const void* officer) { return officer == &kBravo; };
        Bytes live{};
        Copy(kind, theirs.data(), live.data(), bravo, Allocating(heap));
        CHECK(!Changed(kind, live.data(), theirs.data(), bravo));
        for (const std::size_t at : kind.lists) {
            if (!at) continue;
            const List list = ListOf(live.data(), at);
            list.data[0] = &kCharlie;  // another name in the same list
            CHECK(Changed(kind, live.data(), theirs.data(), bravo));
            list.data[0] = &kBravo;
        }
        CHECK(!Changed(kind, live.data(), theirs.data(), bravo));
        live[kDoor] = 45;
        CHECK(Changed(kind, live.data(), theirs.data(), bravo));
        Drop(kind, live.data(), Releasing(heap));
        Drop(kind, theirs.data(), Releasing(heap));
    }
    CHECK(heap.held.empty());
    CHECK(heap.wrong == 0);
}

namespace {

// A squad manager as far as records need one: the maps filled for gold, red and blue, with a door
// of its own in every record and the lists a record owns.
struct Manager {
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(0xC60, 0);

    explicit Manager(Heap& heap) {
        const std::uint8_t keys[kTeams] = {5, 1, 2};
        const std::int32_t count = kTeams;
        const auto fill = [&](const Kind& kind) {
            for (int entry = 0; entry < kTeams; ++entry) bytes[kind.at + entry * kind.stride] = keys[entry];
            std::memcpy(bytes.data() + CountAt(kind), &count, sizeof count);
        };
        int door = 1;
        for (const Kind& kind : kKinds) {
            fill(kind);
            for (int entry = 0; entry < kTeams; ++entry) {
                const Bytes record = Make(kind, heap, door++, {&kAlpha, &kBravo, &kCharlie}, &kAlpha);
                std::memcpy(bytes.data() + RecordAt(kind, entry), record.data(), kind.size);
            }
        }
        fill(kCurrent);
    }
    std::uint8_t* Place(std::size_t k, std::uint8_t team) {
        return bytes.data() + RecordAt(kKinds[k], EntryOf(kKinds[k], bytes.data(), team));
    }
    void Free(Heap& heap) {
        for (std::size_t k = 0; k < kKinds.size(); ++k) {
            for (int entry = 0; entry < kTeams; ++entry) {
                Drop(kKinds[k], bytes.data() + RecordAt(kKinds[k], entry), Releasing(heap));
            }
        }
    }
};

}  // namespace

// The rest of the team go on working from their records while one of them is told something else:
// every byte, and every list, is what it was.
TEST(records, an_order_to_one_leaves_the_teams_as_they_were) {
    Heap heap;
    Manager manager(heap);
    std::uint8_t* const stack = manager.Place(1, 1);
    std::memcpy(manager.bytes.data() + RecordAt(kCurrent, 1), &stack, sizeof stack);
    const std::vector<std::uint8_t> before = manager.bytes;
    const std::set<const void*> held = heap.held;

    // Alpha and Bravo, both red, are each sent to a door of their own.
    const auto order = [&](int door, const int* officer) {
        const auto told = [&](const void* one) { return one == officer; };
        Aside aside{};
        CHECK(SetAside(manager.bytes.data(), 1, aside));
        CHECK(aside.current == stack);
        for (std::size_t k = 0; k < kKinds.size(); ++k) {
            Copy(kKinds[k], aside.records[k].data(), aside.places[k], told, Allocating(heap));
            CHECK(!Changed(kKinds[k], aside.places[k], aside.records[k].data(), told));
        }
        std::memcpy(aside.places[1] + kDoor, &door, sizeof door);  // what the order writes
        std::uint8_t* const breach = aside.places[2];
        std::memcpy(aside.currentAt, &breach, sizeof breach);
        CHECK(Changed(kKinds[1], aside.places[1], aside.records[1].data(), told));
        Bytes own{};
        Move(kKinds[1], aside.places[1], own.data());
        for (std::size_t k = 0; k < kKinds.size(); ++k) Drop(kKinds[k], aside.places[k], Releasing(heap));
        PutBack(aside);
        return own;
    };
    Bytes alpha = order(103, &kAlpha);
    CHECK(manager.bytes == before);
    Bytes bravo = order(44, &kBravo);
    CHECK(manager.bytes == before);

    CHECK(DoorOf(alpha) == 103);
    CHECK(DoorOf(bravo) == 44);
    CHECK(Named(alpha, kKinds[1].lists[0]) == (std::vector<const void*>{&kAlpha}));
    CHECK(Named(bravo, kKinds[1].lists[0]) == (std::vector<const void*>{&kBravo}));
    Drop(kKinds[1], alpha.data(), Releasing(heap));
    Drop(kKinds[1], bravo.data(), Releasing(heap));
    CHECK(heap.held == held);
    manager.Free(heap);
    CHECK(heap.held.empty());
    CHECK(heap.wrong == 0);
}

// Red's order leaves gold's and blue's places alone.
TEST(records, only_that_teams_places_are_set_aside) {
    Heap heap;
    Manager manager(heap);
    Aside aside{};
    CHECK(SetAside(manager.bytes.data(), 1, aside));
    for (std::size_t k = 0; k < kKinds.size(); ++k) CHECK(aside.places[k] == manager.Place(k, 1));
    CHECK(aside.currentAt == manager.bytes.data() + RecordAt(kCurrent, 1));
    // What an order writes for another team stays.
    const int door = 77;
    std::memcpy(manager.Place(1, 5) + kDoor, &door, sizeof door);
    PutBack(aside);
    int gold = 0;
    std::memcpy(&gold, manager.Place(1, 5) + kDoor, sizeof gold);
    CHECK(gold == 77);
    CHECK(!SetAside(manager.bytes.data(), 7, aside));  // no such team
    manager.Free(heap);
    CHECK(heap.held.empty());
    CHECK(heap.wrong == 0);
}
