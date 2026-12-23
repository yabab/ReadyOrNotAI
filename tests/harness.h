// A minimal assert harness. TEST(group, name) registers a test; CHECK* record failures.
#pragma once

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "neoai/core.h"

namespace harness {

struct Test {
    const char* group;
    const char* name;
    void (*run)();
};

inline std::vector<Test>& Tests() {
    static std::vector<Test> tests;
    return tests;
}

inline int& Failures() {
    static int failures = 0;
    return failures;
}

struct Register {
    Register(const char* group, const char* name, void (*run)()) {
        Tests().push_back({group, name, run});
    }
};

inline void Fail(const char* file, int line, const std::string& what) {
    ++Failures();
    std::printf("    %s(%d): %s\n", file, line, what.c_str());
}

// Restores the default tuning when a test that changed it ends.
struct DefaultTuningAfter {
    ~DefaultTuningAfter() { neoai::SetTuning(neoai::Tuning{}); }
};

}  // namespace harness

#define TEST(group, name)                                                                   \
    static void group##_##name();                                                           \
    static const harness::Register register_##group##_##name{#group, #name, group##_##name}; \
    static void group##_##name()

#define CHECK(expression)                                                                   \
    do {                                                                                    \
        if (!(expression)) harness::Fail(__FILE__, __LINE__, "CHECK(" #expression ")");     \
    } while (0)

#define CHECK_OP(a, op, b)                                                                  \
    do {                                                                                    \
        const auto left = (a);                                                              \
        const auto right = (b);                                                             \
        if (!(left op right))                                                               \
            harness::Fail(__FILE__, __LINE__, std::string(#a " " #op " " #b "  (") +        \
                          std::to_string(left) + " vs " + std::to_string(right) + ")");     \
    } while (0)

#define CHECK_NEAR(a, b, tolerance)                                                         \
    do {                                                                                    \
        const double left = (a);                                                            \
        const double right = (b);                                                           \
        if (!(std::fabs(left - right) <= (tolerance)))                                      \
            harness::Fail(__FILE__, __LINE__, std::string(#a " ~= " #b "  (") +             \
                          std::to_string(left) + " vs " + std::to_string(right) + ")");     \
    } while (0)
