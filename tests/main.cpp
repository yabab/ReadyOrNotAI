// Runs every test, or only the group named on the command line.
#include <cstring>

#include "harness.h"

int main(int argc, char** argv) {
    int ran = 0, failed = 0;
    for (const auto& test : harness::Tests()) {
        if (argc > 1 && std::strcmp(argv[1], test.group) != 0) continue;
        ++ran;
        neoai::SetTuning(neoai::Tuning{});
        const int before = harness::Failures();
        test.run();
        if (harness::Failures() != before) {
            ++failed;
            std::printf("FAIL %s.%s\n", test.group, test.name);
        }
    }
    std::printf("%d test(s), %d failed\n", ran, failed);
    return ran == 0 || failed != 0;
}
