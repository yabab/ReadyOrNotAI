#include "harness.h"

#include <neoai/orders.h>

using namespace neoai;
using orders::Entry;

namespace {

Entry Leaf(int type, const char* label) {
    Entry entry;
    entry.type = type;
    entry.label = label;
    return entry;
}

Entry Page(const char* label, std::vector<Entry> subs) {
    Entry entry;
    entry.label = label;
    entry.subs = std::move(subs);
    return entry;
}

std::string Labels(const std::vector<Entry>& page) {
    std::string out;
    for (const Entry& entry : page) out += (out.empty() ? "" : "|") + entry.label;
    return out;
}

std::vector<Entry> Team() {
    return {Leaf(orders::command::kMoveTo, "Move To"), Leaf(2, "Fall In"), Leaf(7, "Cover"), Leaf(8, "Hold"),
            Page("Deploy...", {Leaf(0xA, "Flashbang"), Leaf(0x68, "Shield")}),
            Page("Search", {Leaf(orders::command::kSearchAndSecure, "Search And Secure")})};
}

std::vector<Entry> Own() {
    return {Page("Move...", {Leaf(orders::command::kMoveHereIndividual, "Here"), Leaf(0x5C, "My Position")}),
            Page("Focus...", {Leaf(0x5F, "Here")}),
            Page("Deploy...", {Leaf(0x6A, "Taser"), Leaf(0x68, "Shield")}),
            Leaf(orders::command::kSearchIndividual, "Search Room"),
            Leaf(0x92, "Turn Around")};
}

}  // namespace

TEST(orders, key_names_go_both_ways) {
    CHECK_OP(orders::KeyCode("F1"), ==, 0x70);
    CHECK_OP(orders::KeyCode("f8"), ==, 0x77);
    CHECK_OP(orders::KeyCode("F24"), ==, 0x87);
    CHECK_OP(orders::KeyCode("Insert"), ==, 0x2D);
    CHECK_OP(orders::KeyCode("home"), ==, 0x24);
    CHECK_OP(orders::KeyCode("NumPad3"), ==, 0x63);
    CHECK_OP(orders::KeyCode("0x77"), ==, 0x77);
    CHECK_OP(orders::KeyCode("45"), ==, 45);
    CHECK_OP(orders::KeyCode("F25"), ==, 0);
    CHECK_OP(orders::KeyCode("Enter the dragon"), ==, 0);

    // The game's own names, as its controls screen saves them.
    CHECK_OP(orders::GameKeyCode("F8"), ==, 0x77);
    CHECK_OP(orders::GameKeyCode("F"), ==, 'F');
    CHECK_OP(orders::GameKeyCode("Four"), ==, '4');
    CHECK_OP(orders::GameKeyCode("ThumbMouseButton"), ==, 0x05);
    CHECK_OP(orders::GameKeyCode("None"), ==, 0);
    CHECK_OP(orders::GameKeyCode("Gamepad_FaceButton_Bottom"), ==, 0);
    CHECK_OP(orders::GameKeyCode("MouseScrollUp"), ==, 0);
    CHECK_OP(orders::GameKeyCode("F13"), ==, 0);
    for (int code = 1; code < 256; ++code) {
        const std::string name = orders::GameKeyName(code);
        if (!name.empty()) CHECK_OP(orders::GameKeyCode(name), ==, code);
    }
    CHECK(orders::GameKeyName(0x78) == std::string("F9"));
    CHECK_OP(orders::KeyCode(""), ==, 0);
    CHECK_OP(orders::KeyCode("999"), ==, 0);
    for (const char* name : {"F1", "F11", "Insert", "Home", "PageUp", "NumPad0", "ScrollLock"}) {
        CHECK(orders::KeyName(orders::KeyCode(name)) == name);
    }
    CHECK(orders::KeyName(0x41) == "key 65");
}

TEST(orders, queue_places_name_who_holds_them) {
    orders::Place place;
    CHECK(orders::PlaceOfCommand(0x4F, place));
    CHECK_OP(place.position, ==, 0);
    CHECK(!place.mirrored);
    CHECK(orders::PlaceOfCommand(0x54, place));
    CHECK_OP(place.position, ==, 1);
    CHECK(place.mirrored);
    CHECK(orders::PlaceOfCommand(0x5A, place));
    CHECK_OP(place.position, ==, 3);
    CHECK(place.mirrored);
    CHECK(!orders::PlaceOfCommand(0x4E, place));
    CHECK(!orders::PlaceOfCommand(0x5B, place));

    CHECK(orders::NameThePlace("Swap With Alpha", 0, 2) == "Swap With 1. Charlie");
    CHECK(orders::NameThePlace("Bravo", 1, 3) == "2. Delta");
    CHECK(orders::NameThePlace("Alpha  (Other Side)", 0, 1) == "1. Bravo  (Other Side)");
    CHECK(orders::NameThePlace("MOVE TO CHARLIE", 2, 0) == "MOVE TO 3. Alpha");
    CHECK(orders::NameThePlace("Move To Delta", 3, -1) == "Move To 4. Open");
    CHECK(orders::NameThePlace("Positionstausch", 1, 0) == "Positionstausch 2. Alpha");
    CHECK(orders::NameThePlace("Alpha", 7, 0) == "Alpha");
}

// The game's own words for a place, number, parentheses and all.
TEST(orders, queue_places_lose_the_games_parentheses) {
    CHECK(orders::NameThePlace("1. (Alpha)", 0, 2) == "1. Charlie");
    CHECK(orders::NameThePlace("(Alpha)", 0, 3) == "1. Delta");
    CHECK(orders::NameThePlace("2. (Open)", 1, 0) == "2. Alpha");
    CHECK(orders::NameThePlace("3. (Open)", 2, -1) == "3. Open");
    CHECK(orders::NameThePlace("Swap With 4. (OPEN)", 3, 1) == "Swap With 4. Bravo");
    CHECK(orders::NameThePlace("Alpha (Other Side)", 0, 1) == "1. Bravo (Other Side)");
}

TEST(orders, an_ini_colour_is_read_as_the_games_linear_one) {
    std::array<float, 3> colour{};
    CHECK(orders::ParseColour("#FFF455", colour));
    CHECK(colour[0] == 1.0f);
    CHECK(colour[1] > 0.89f && colour[1] < 0.92f);
    CHECK(colour[2] > 0.085f && colour[2] < 0.095f);
    CHECK(orders::ParseColour("000000", colour));
    CHECK(colour[0] == 0.0f && colour[2] == 0.0f);
    CHECK(!orders::ParseColour("0", colour));
    CHECK(!orders::ParseColour("FFF45", colour));
    CHECK(!orders::ParseColour("yellow", colour));
}

TEST(orders, a_member_menu_is_headed_with_codename_and_name) {
    CHECK(orders::MemberTitle(2, "Tan") == "Charlie: Tan");
    CHECK(orders::MemberTitle(0, "") == "Alpha");
    CHECK(orders::MemberTitle(-1, "Tan") == "Tan");
}

TEST(orders, the_codename_is_cut_from_its_own_recordings) {
    CHECK(orders::CodenameLine(3) == "[CALL]SwapPositionDelta");
    CHECK(orders::CodenameLine(4).empty());
    CHECK(orders::NamesTeam("[CALL]PrefixGoldTeam"));
    CHECK(!orders::NamesTeam("[CALL]SwapPositionAlpha"));

    const std::string folder = "../../../ReadyOrNot/Content/VO_PC/SWATJudge/";
    CHECK_OP(orders::CodenameStart(folder + "[CALL]SwapPositionAlpha_1.ogg", 0), ==, 400);
    CHECK_OP(orders::CodenameStart(folder + "[CALL]SwapPositionBravo_2.ogg", 1), ==, 910);
    CHECK_OP(orders::CodenameStart(folder + "[CALL]SwapPositionDeltaS_0.ogg", 3), ==, 440);
    CHECK_OP(orders::CodenameStart("C:/x/vo_pc/swatjudge/[call]swappositioncharlie_0.ogg", 2), ==, 470);
    // Somebody else's codename, another voice, another line.
    CHECK_OP(orders::CodenameStart(folder + "[CALL]SwapPositionAlpha_1.ogg", 1), ==, -1);
    CHECK_OP(orders::CodenameStart("VO_PC/Other/[CALL]SwapPositionAlpha_1.ogg", 0), ==, -1);
    CHECK_OP(orders::CodenameStart(folder + "[CALL]PrefixRedTeam_1.ogg", 0), ==, -1);
    CHECK_OP(orders::CodenameStart(folder + "[CALL]SwapPositionAlpha_7.ogg", 0), ==, -1);
}

TEST(orders, a_recording_is_cut_and_faded_in) {
    // 1000 Hz mono: a sample a millisecond, all of them 1000.
    std::vector<std::uint8_t> pcm;
    for (int i = 0; i < 100; ++i) pcm.insert(pcm.end(), {0xE8, 0x03});
    const auto wav = orders::WavFrom(pcm.data(), pcm.size(), 1000, 1, 40, 10);
    CHECK_OP(wav.size(), ==, 44u + 60u * 2u);
    CHECK(std::string(wav.begin(), wav.begin() + 4) == "RIFF");
    CHECK_OP(wav[40] | wav[41] << 8, ==, 120);  // the data's length
    const auto sample = [&](int i) { return static_cast<std::int16_t>(wav[44 + 2 * i] | wav[45 + 2 * i] << 8); };
    CHECK_OP(sample(0), ==, 0);
    CHECK_OP(sample(5), ==, 500);
    CHECK_OP(sample(10), ==, 1000);
    CHECK_OP(sample(59), ==, 1000);
    CHECK(orders::WavFrom(pcm.data(), pcm.size(), 1000, 1, 100, 10).empty());
    CHECK(orders::WavFrom(pcm.data(), pcm.size(), 0, 1, 0, 0).empty());
}

TEST(orders, a_member_gets_the_team_commands_their_own_and_equip) {
    const Entry equip = Page("Equip...", {Leaf(0, "M4A1"), Leaf(0, "G19")});
    const auto page = orders::MemberMenu(Team(), Own(), &equip);
    // Team order first; "Move..." stands where "Move To" was; their search and shield
    // lines are already said by the team's.
    CHECK(Labels(page) == "Move...|Fall In|Cover|Hold|Deploy...|Search|Focus...|Turn Around|Equip...");
    CHECK(Labels(page[0].subs) == "Here|My Position");
    CHECK(Labels(page[4].subs) == "Flashbang|Shield|Taser");
    CHECK(Labels(page[8].subs) == "M4A1|G19");
}

TEST(orders, a_member_menu_without_extras_is_the_team_menu) {
    const auto page = orders::MemberMenu(Team(), {}, nullptr);
    CHECK(Labels(page) == Labels(Team()));
    const Entry empty = Page("Equip...", {});
    CHECK(Labels(orders::MemberMenu(Team(), {}, &empty)) == Labels(Team()));
}

TEST(orders, a_move_menu_without_a_move_to_is_simply_added) {
    const std::vector<Entry> team = {Leaf(2, "Fall In")};
    const auto page = orders::MemberMenu(team, Own(), nullptr);
    CHECK(Labels(page) == "Fall In|Move...|Focus...|Deploy...|Search Room|Turn Around");
}

TEST(orders, no_page_is_longer_than_the_keys) {
    std::vector<Entry> long_page;
    for (int i = 0; i < 20; ++i) long_page.push_back(Leaf(100 + i, "x"));
    Entry more;
    more.label = "More...";
    const auto page = orders::Paginate({Page("Deploy...", long_page)}, more);
    CHECK_OP(page.size(), ==, 1u);
    const auto& first = page[0].subs;
    CHECK_OP(first.size(), ==, 9u);
    CHECK(first.back().label == "More...");
    CHECK_OP(first.back().subs.size(), ==, 9u);
    CHECK_OP(first.back().subs.back().subs.size(), ==, 4u);
    CHECK_OP(first.back().subs.back().subs.back().type, ==, 119);

    const auto fits = orders::Paginate(std::vector<Entry>(9, Leaf(5, "y")), more);
    CHECK_OP(fits.size(), ==, 9u);
    CHECK(!fits.back().Menu());
}

TEST(orders, back_switches_pages_only_where_there_is_a_context) {
    orders::PageSwitch pages;
    CHECK(!pages.Show(false));
    CHECK(pages.Label() == nullptr);
    CHECK(!pages.Back());

    CHECK(!pages.Show(true));
    CHECK(std::string(pages.Label()) == "TO GENERIC");
    CHECK(pages.Back());
    CHECK(pages.Show(true));
    CHECK(std::string(pages.Label()) == "TO CONTEXTUAL");

    // Looking away and back keeps the choice; with nothing in view there is no choice.
    CHECK(!pages.Show(false));
    CHECK(pages.Label() == nullptr);
    CHECK(pages.Show(true));
    CHECK(pages.Back());
    CHECK(!pages.Show(true));

    CHECK(pages.Back());
    pages.Reset();
    CHECK(!pages.Show(true));
}

TEST(orders, a_codename_stays_with_its_officer_when_another_falls) {
    const int a = 0, b = 0, c = 0, d = 0;
    orders::Codenames names;
    // They come in one at a time: the first in is not Alpha for that.
    names.Look({{&b, 0, true}});
    names.Look({{&a, 2, true}, {&b, 3, true}});
    names.Look({{&a, 2, true}, {&b, 3, true}, {&c, 0, false}, {&d, 1, false}});
    CHECK(names.Of(&a) == 0 && names.Of(&b) == 1 && names.Of(&c) == 2 && names.Of(&d) == 3);
    // Alpha falls and the game numbers the others from the head of the line again.
    names.Look({{&c, 0, false}, {&d, 1, false}, {&b, 2, true}});
    names.Look({{&b, 0, true}, {&c, 1, false}, {&d, 2, false}});
    CHECK(names.Of(&b) == 1 && names.Of(&c) == 2 && names.Of(&d) == 3);
    CHECK(names.Of(&a) == 0);  // the fallen keep theirs: the squad list still shows them
    names.Forget(&a);
    CHECK(names.Of(&a) == -1);
}

TEST(orders, the_squad_list_names_each_member_once) {
    // Red (the game's third and fourth squad positions) is Alpha and Bravo, blue Charlie and Delta.
    CHECK(orders::CodenameIndex(2, true) == 0);
    CHECK(orders::CodenameIndex(3, true) == 1);
    CHECK(orders::CodenameIndex(0, false) == 2);
    CHECK(orders::CodenameIndex(1, false) == 3);
    CHECK(orders::CodenameIndex(0, true) == 0);
    CHECK(orders::CodenameIndex(3, false) == 3);
    CHECK(orders::CodenameIndex(8, true) == -1);
    CHECK(orders::WithCodename("Djz", 0) == std::string("ALPHA: Djz"));
    CHECK(orders::WithCodename("ALPHA: DJZ", 0) == std::string("ALPHA: DJZ"));
    CHECK(orders::WithCodename("ALPHA: DJZ", 3) == std::string("DELTA: DJZ"));
    // The squad list hands a name back in capitals, however it was written.
    CHECK(orders::WithCodename("Alpha: DJZ", 0) == std::string("ALPHA: DJZ"));
    CHECK(orders::WithCodename("CHARLIE: CHARLIE: KING", 2) == std::string("CHARLIE: KING"));
    CHECK(orders::WithCodename("CHARLIE: DJZ", -1) == std::string("DJZ"));
    CHECK(orders::WithCodename("Old Man (retired)", 1) == std::string("BRAVO: Old Man (retired)"));
    CHECK(orders::WithCodename("", 1) == std::string(""));
}
