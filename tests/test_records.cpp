#include "harness.h"

#include <neoai/records.h>

#include <array>
#include <cstring>

using namespace neoai::records;

namespace {

constexpr std::size_t kDoor = 0x50;  // where a stack up record says which door

struct List {
    const int* data;
    std::int32_t count, capacity;
};
static_assert(sizeof(List) == kListBytes);

// A record as the game would hold it: a door and the lists it owns.
void Fill(const Kind& kind, Bytes& record, int door, const int* first, const int* second) {
    record = {};
    std::memcpy(record.data() + kDoor, &door, sizeof(door));
    const int* data[] = {first, second};
    for (std::size_t i = 0; i < kind.lists.size(); ++i) {
        const List list{data[i], 1, 4};
        if (kind.lists[i]) std::memcpy(record.data() + kind.lists[i], &list, sizeof(list));
    }
}

int DoorOf(const Bytes& record) {
    int door = 0;
    std::memcpy(&door, record.data() + kDoor, sizeof(door));
    return door;
}

List ListAt(const Bytes& record, std::size_t at) {
    List list{};
    std::memcpy(&list, record.data() + at, sizeof(list));
    return list;
}

}  // namespace

// The offsets the game's own code reads the entry counts at.
TEST(records, counts_follow_the_three_entries) {
    CHECK(CountAt(kKinds[0]) == 0x8C0);
    CHECK(CountAt(kKinds[1]) == 0x668);
    CHECK(CountAt(kKinds[2]) == 0xA28);
    CHECK(RecordAt(kKinds[0], 0) == 0x6A0);
    CHECK(RecordAt(kKinds[0], 1) == 0x758);
    for (const Kind& kind : kKinds) CHECK(kind.size <= kLargest);
}

TEST(records, those_on_an_order_keep_it_when_another_order_writes_over_it) {
    static constexpr int kOld = 1, kNew = 2;
    for (const Kind& kind : kKinds) {
        Bytes live, saved, written{}, before;
        Fill(kind, live, 103, &kOld, &kOld);
        before = live;
        SetAside(kind, live.data(), saved);
        for (const std::size_t list : kind.lists) {
            if (list) CHECK(ListAt(live, list).data == nullptr);  // nothing of theirs to empty
        }
        Bytes order;
        Fill(kind, order, 44, &kNew, &kNew);
        live = order;
        CHECK(PutBack(kind, live.data(), saved, written));
        CHECK(live == before);
        CHECK(DoorOf(written) == 44);
        for (const std::size_t list : kind.lists) {
            if (list) CHECK(ListAt(written, list).data == &kNew);
        }
    }
}

TEST(records, an_order_that_leaves_the_record_alone_gets_no_copy) {
    static constexpr int kOld = 1;
    for (const Kind& kind : kKinds) {
        Bytes live, saved, written, before;
        Fill(kind, live, 103, &kOld, &kOld);
        before = live;
        written = {};
        SetAside(kind, live.data(), saved);
        CHECK(!PutBack(kind, live.data(), saved, written));
        CHECK(live == before);
        CHECK(written == Bytes{});
    }
}

// Alpha's stack up is in the team's place, Bravo's in their own buffer. An order to Bravo must
// find Bravo's door there, and leave Alpha's where it was.
TEST(records, an_officers_own_record_is_in_the_teams_place_for_their_order) {
    static constexpr int kAlpha = 1, kBravo = 2;
    for (const Kind& kind : kKinds) {
        Bytes live, own, saved, written{}, before;
        Fill(kind, live, 103, &kAlpha, &kAlpha);
        Fill(kind, own, 44, &kBravo, &kBravo);
        before = live;
        SetAside(kind, live.data(), saved);
        Exchange(kind, live.data(), own);
        CHECK(DoorOf(live) == 44);
        for (const std::size_t list : kind.lists) {
            if (list) CHECK(ListAt(live, list).data == &kBravo);
        }
        // The order changes nothing there: it is still theirs, to be kept.
        CHECK(PutBack(kind, live.data(), saved, written));
        CHECK(live == before);
        CHECK(DoorOf(written) == 44);
    }
}

// With nobody else on the team's record, it stays theirs: what was there goes to their buffer,
// lists and all.
TEST(records, exchanging_leaves_every_list_with_one_owner) {
    static constexpr int kStale = 1, kOwn = 2;
    for (const Kind& kind : kKinds) {
        Bytes live, own;
        Fill(kind, live, 103, &kStale, &kStale);
        Fill(kind, own, 44, &kOwn, &kOwn);
        Exchange(kind, live.data(), own);
        CHECK(DoorOf(live) == 44);
        CHECK(DoorOf(own) == 103);
        for (const std::size_t list : kind.lists) {
            if (!list) continue;
            CHECK(ListAt(live, list).data == &kOwn);
            CHECK(ListAt(own, list).data == &kStale);
        }
    }
}
