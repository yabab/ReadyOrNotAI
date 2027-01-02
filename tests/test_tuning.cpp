#include <fstream>
#include <sstream>
#include <string>

#include "harness.h"

using namespace neoai;

TEST(tuning, parses_sections_comments_and_lists) {
    Tuning t;
    std::vector<std::string> errors;
    const bool ok = ParseTuning(
        "\xEF\xBB\xBF; a comment\r\n"
        "[accuracy]\r\n"
        "  hand_error_degrees = 2.5   # trailing comment\r\n"
        "\r\n"
        "[ stress ]\r\n"
        "shouted_at = 0.5, 100, 200\r\n"
        "[perception]\r\n"
        "band=0.5,0.4,0.3,0.2,0.1",
        t, &errors);
    CHECK(ok);
    CHECK(errors.empty());
    CHECK_OP(t.accuracy.handErrorDegrees, ==, 2.5f);
    CHECK_OP(t.stress.shoutedAt[0], ==, 0.5f);
    CHECK_OP(t.stress.shoutedAt[2], ==, 200.0f);
    CHECK_OP(t.perception.band[4], ==, 0.1f);
    CHECK_OP(t.accuracy.fullSpeed, ==, Tuning{}.accuracy.fullSpeed);
}

TEST(tuning, reports_bad_lines_and_applies_the_rest) {
    Tuning t;
    std::vector<std::string> errors;
    const bool ok = ParseTuning(
        "[accuracy]\n"
        "nonsense = 1\n"
        "full_speed = fast\n"
        "stress_factor = nan\n"
        "crouch_multiplier\n"
        "injury_factor = -4\n"
        "[stress]\n"
        "shouted_at = 1, 2\n"
        "[accuracy]\n"
        "hand_error_degrees = 3\n",
        t, &errors);
    CHECK(!ok);
    CHECK_OP(errors.size(), ==, std::size_t{6});
    CHECK(!errors.empty() && errors[0].find("line 2") != std::string::npos);
    CHECK_OP(t.accuracy.fullSpeed, ==, Tuning{}.accuracy.fullSpeed);
    CHECK_OP(t.accuracy.injuryFactor, ==, 0.0f);       // clamped
    CHECK_OP(t.accuracy.handErrorDegrees, ==, 3.0f);
}

TEST(tuning, a_file_from_before_the_stances_raises_no_complaint) {
    Tuning t;
    std::vector<std::string> errors;
    CHECK(ParseTuning("[brace]\nrun_speed_cm = 295\nhear_cm = 1200\nhold_seconds = 9\n", t, &errors));
    CHECK(errors.empty());
    CHECK_OP(t.brace.holdSeconds, ==, 9.0f);
    CHECK(!ParseTuning("[brace]\nrun_speed = 295\n", t, &errors));
}

TEST(tuning, can_share_a_file_with_other_settings) {
    const char* shared =
        "[General]\nOverlayKey=F8\n"
        "[Tuning]\nSpreadScale=1.0\n"
        "[peek]\nmargin = 0.5\ntypo = 1\n";
    Tuning t;
    std::vector<std::string> errors;
    CHECK(!ParseTuning(shared, t, &errors, true));
    CHECK_OP(errors.size(), ==, std::size_t{1});      // only the typo in a core section
    CHECK_OP(t.peek.margin, ==, 0.5f);

    errors.clear();
    ParseTuning(shared, t, &errors);
    CHECK_OP(errors.size(), ==, std::size_t{3});
}

TEST(tuning, written_defaults_read_back_unchanged) {
    Tuning changed;
    changed.accuracy.targetWidth = 33.3f;
    changed.reaction.low = {5, 4, 3, 2, 1};
    changed.peek.margin = 0.123f;
    const std::string text = FormatTuning(changed);

    Tuning loaded;
    std::vector<std::string> errors;
    CHECK(ParseTuning(text, loaded, &errors));
    CHECK(errors.empty());
    CHECK(FormatTuning(loaded) == text);
    CHECK_OP(loaded.accuracy.targetWidth, ==, 33.3f);
    CHECK_OP(loaded.reaction.low[0], ==, 5.0f);

    // The defaults are valid under their own limits.
    Tuning defaults;
    CHECK(ParseTuning(FormatTuning(Tuning{}), defaults));
}

// "Delete a line to return it to its default", the file says.
TEST(tuning, the_settings_as_shipped_are_the_defaults) {
    std::ifstream file(NEOAI_INI, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    CHECK(!text.str().empty());
    Tuning shipped;
    std::vector<std::string> errors;
    CHECK(ParseTuning(text.str(), shipped, &errors, true));
    for (const std::string& error : errors) harness::Fail(__FILE__, __LINE__, error);

    std::istringstream ours(FormatTuning(shipped)), defaults(FormatTuning(Tuning{}));
    std::string a, b;
    while (std::getline(ours, a) && std::getline(defaults, b)) {
        if (a != b) harness::Fail(__FILE__, __LINE__, "shipped: " + a + "   default: " + b);
    }
}

TEST(tuning, reloading_changes_behaviour_at_once) {
    const harness::DefaultTuningAfter restore;
    ShooterState s;
    TargetView target;
    target.distance = 1000;
    const float before = TrueHitChance(s, target);

    Tuning t;
    CHECK(ParseTuning("[accuracy]\nhand_error_degrees = 8", t));
    SetTuning(t);
    CHECK_OP(TrueHitChance(s, target), <, before);

    SetTuning(Tuning{});
    CHECK_OP(TrueHitChance(s, target), ==, before);
}
