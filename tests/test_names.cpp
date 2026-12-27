#include "harness.h"

#include <neoai/names.h>
#include <neoai/orders.h>
#include <neoai/wounds.h>

#include <map>
#include <string>

using namespace neoai;

TEST(names, a_name_is_the_same_in_either_case) {
    CHECK(names::Is("Door", "door"));
    CHECK(names::Is("multicast_playdoorsound", "Multicast_PlayDoorSound"));
    CHECK(!names::Is("Doors", "Door"));
    CHECK(!names::Is("Door", "Doors"));
}

TEST(names, parts_are_found_in_either_case) {
    CHECK(names::Has("BP_kickdoor_C", "KickDoor"));
    CHECK(names::Starts("selectelement2", "SelectElement"));
    CHECK(!names::Starts("Select", "SelectElement"));
    CHECK(!names::Has("BP_RamDoor_C", "KickDoor"));
    CHECK(names::Find("Primary_M249_c", "primary_") == 0);
    CHECK(names::FindLast("x_C_y_c", "_C") == 5);
    CHECK(names::FindLast("abc", "_C") == std::string::npos);
}

TEST(names, a_table_of_names_answers_to_either_case) {
    std::map<std::string, int, names::Less> table{{"Suspect_Tactical", 3}};
    CHECK(table.count("suspect_tactical") == 1);
    CHECK(table.count("Suspect_Tactica") == 0);
}

TEST(names, rounds_and_keys_are_known_in_either_case) {
    CHECK(wounds::RoundOfRow("762x51fmj") == wounds::Round::ArmourPiercing);
    CHECK(wounds::RoundOfRow("9x19jhp") == wounds::Round::HollowPoint);
    CHECK(orders::GameKeyCode("f") == orders::GameKeyCode("F"));
    CHECK(orders::GameKeyCode("leftshift") == orders::GameKeyCode("LeftShift"));
    CHECK(orders::GameKeyCode("leftshift") != 0);
    CHECK(orders::GameKeyCode("f5") == orders::GameKeyCode("F5"));
}
