#include <cmath>
#include <functional>
#include <vector>

#include "harness.h"
#include "neoai/walls.h"

using namespace neoai;

namespace {

// Something on the line, by where its near and far faces cross it, cm from the listener.
struct Thing {
    float near = 0, far = 0;
    Vec3 normal{-1, 0, 0};
    float height = 300, length = 400, width = 20;
    bool building = true;
    bool shutDoor = false;
    bool ground = false;
};

Thing Wall(float at, float thick) {
    Thing it;
    it.near = at;
    it.far = at + thick;
    return it;
}

Thing Slab(float at, float thick) {
    Thing it = Wall(at, thick);
    it.normal = {0, 0, -1};
    it.height = 20;
    it.length = it.width = 600;
    return it;
}

Thing Furniture(float at, float thick) {
    Thing it = Wall(at, thick);
    it.height = 90;
    return it;
}

// Follows the line as the mod does: every face it meets, one after another.
WallCount Count(const std::vector<Thing>& things, const Vec3& to, int* looks = nullptr) {
    WallCount count({0, 0, 0}, to);
    for (int i = 0; i < 100 && !count.Done(); ++i) {
        if (looks) ++*looks;
        const Thing* next = nullptr;
        float at = 0;
        for (const Thing& thing : things) {
            for (const float face : {thing.near, thing.far}) {
                if (face >= count.Along() && face < count.Length() && (!next || face < at)) {
                    next = &thing;
                    at = face;
                }
            }
        }
        if (!next) {
            count.Free();
            break;
        }
        Obstacle met;
        met.along = at;
        met.normal = next->normal;
        met.height = next->height;
        met.length = next->length;
        met.width = next->width;
        met.building = next->building;
        met.shutDoor = next->shutDoor;
        met.ground = next->ground;
        count.Meet(met);
    }
    CHECK(count.Done());
    return count;
}

WallCount Along(const std::vector<Thing>& things, float length = 2000) { return Count(things, {length, 0, 0}); }

}  // namespace

TEST(walls, a_wall_is_one_however_thick_and_however_many_faces_it_has) {
    CHECK_OP(Along({}).Walls(), ==, 0);
    CHECK_OP(Along({Wall(300, 0)}).Walls(), ==, 1);    // a single sheet
    CHECK_OP(Along({Wall(300, 8)}).Walls(), ==, 1);    // a partition
    CHECK_OP(Along({Wall(300, 55)}).Walls(), ==, 1);   // an outer wall
    // Panelling, the wall behind it, and the outside of the house, each a mesh of its own.
    CHECK_OP(Along({Wall(300, 5), Wall(306, 20), Wall(335, 25)}).Walls(), ==, 1);
}

TEST(walls, each_room_further_is_one_more) {
    CHECK_OP(Along({Wall(300, 12), Wall(700, 12)}).Walls(), ==, 2);
    CHECK_OP(Along({Wall(300, 12), Wall(420, 12)}).Walls(), ==, 2);  // a passage a metre wide
    std::vector<Thing> house;
    for (int i = 1; i <= 6; ++i) {
        house.push_back(Wall(300.0f * i, 20));
        CHECK_OP(Along(house).Walls(), ==, i);
    }
}

TEST(walls, a_ceiling_and_the_floor_on_it_are_one) {
    const Vec3 up{0, 0, 900};
    CHECK_OP(Count({Slab(120, 5), Slab(180, 20)}, up).Floors(), ==, 1);
    CHECK_OP(Count({Slab(120, 5), Slab(180, 20)}, up).Walls(), ==, 0);
    CHECK_OP(Count({Slab(120, 30), Slab(420, 30), Slab(720, 30)}, up).Floors(), ==, 3);
    // The ground itself, whatever size it is said to have.
    Thing ground = Slab(300, 0);
    ground.length = ground.width = 0;
    ground.building = false;
    ground.ground = true;
    CHECK_OP(Count({ground}, up).Floors(), ==, 1);
}

TEST(walls, walls_and_floors_are_counted_apart) {
    const WallCount both = Along({Wall(300, 12), Slab(600, 30), Wall(900, 12)});
    CHECK_OP(both.Walls(), ==, 2);
    CHECK_OP(both.Floors(), ==, 1);
}

TEST(walls, furniture_trim_glass_and_people_are_none) {
    CHECK_OP(Along({Furniture(300, 60), Furniture(500, 60)}).Walls(), ==, 0);
    Thing post = Wall(300, 20);
    post.length = 25;
    CHECK_OP(Along({post}).Walls(), ==, 0);
    Thing table = Slab(300, 5);
    table.width = 90;
    CHECK_OP(Along({table}).Floors(), ==, 0);
    Thing pane = Wall(300, 2);
    pane.building = false;
    CHECK_OP(Along({pane}).Walls(), ==, 0);
    // The wall behind a cupboard is still found.
    CHECK_OP(Along({Furniture(300, 50), Wall(360, 12)}).Walls(), ==, 1);
}

TEST(walls, a_shut_door_is_counted_as_a_door_and_not_also_as_a_wall) {
    Thing leaf = Wall(300, 5);
    leaf.shutDoor = true;
    WallCount count = Along({leaf});
    CHECK_OP(count.Doors(), ==, 1);
    CHECK_OP(count.Walls(), ==, 0);
    // With its frame met before it they are one all the same...
    count = Along({Wall(290, 25), leaf});
    CHECK_OP(count.Doors() + count.Walls(), ==, 1);
    // ...and with the frame after it.
    count = Along({leaf, Wall(303, 20), Wall(800, 12)});
    CHECK_OP(count.Doors(), ==, 1);
    CHECK_OP(count.Walls(), ==, 1);
}

TEST(walls, a_wall_met_at_a_slant_is_one_and_what_is_behind_it_is_not_lost) {
    // 45 degrees: 40 cm of wall are 57 cm of the line.
    const float slant = std::sqrt(0.5f);
    Thing wall = Wall(300, 40 / slant);
    wall.normal = {-slant, slant, 0};
    CHECK_OP(Along({wall}).Walls(), ==, 1);
    CHECK_OP(Along({wall, Wall(600, 12)}).Walls(), ==, 2);
    // Close to a corner the line meets both of its walls at once.
    Thing side = Wall(315, 10);
    side.normal = {0, -1, 0};
    CHECK_OP(Along({Wall(300, 10), side}).Walls(), ==, 1);
}

TEST(walls, it_takes_few_looks) {
    int looks = 0;
    Count({Wall(300, 30), Wall(800, 30), Wall(1300, 30)}, {2000, 0, 0}, &looks);
    CHECK_OP(looks, <=, 4);
}

TEST(walls, sizes_are_taken_however_a_thing_is_turned) {
    Obstacle it;
    it.Measure({200, 0, 0}, {0, 10, 0}, {0, 0, 150});
    CHECK_NEAR(it.height, 300, 0.01);
    CHECK_NEAR(it.length, 400, 0.01);
    CHECK_NEAR(it.width, 20, 0.01);
    // Turned by 45 degrees on its foot, and stood on its side.
    const float s = std::sqrt(0.5f);
    it.Measure({200 * s, 200 * s, 0}, {-10 * s, 10 * s, 0}, {0, 0, 150});
    CHECK_NEAR(it.height, 300, 0.01);
    CHECK_NEAR(it.length, 400, 0.01);
    CHECK_NEAR(it.width, 20, 0.01);
    it.Measure({0, 0, 200}, {0, 10, 0}, {150, 0, 0});
    CHECK_NEAR(it.height, 400, 0.01);
    CHECK_NEAR(it.length, 300, 0.01);
}

TEST(walls, a_guess_is_never_none_and_grows_with_distance) {
    int last = 1;
    for (float distance = 0; distance < 6000; distance += 100) {
        const int now = WallsExpected(distance);
        CHECK_OP(now, >=, last);
        last = now;
    }
    CHECK_OP(WallsExpected(100), ==, 1);
    CHECK_OP(WallsExpected(3000), >=, 4);
}

TEST(walls, no_line_at_all_is_done_at_once) {
    WallCount none({5, 5, 5}, {5, 5, 5});
    CHECK(none.Done());
    CHECK(WallCount().Done());
}
