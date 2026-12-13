// Tests of the Bunker Wars computer player (games/bunker-wars/native/bw-ai), outside the engine test suite.
#define AIVERSE_TEST_PART 0
#include "tests/UnitTests.h"

int g_failed = 0, g_checks = 0;
TestList& testRegistry(int part) { static std::vector<TestList> lists(kTestParts); return lists[size_t(part)]; }

#include "BwAITests.inc"

int main(int argc, char** argv) {
    for (int part = 0; part < kTestParts; ++part) for (auto& [name, fn] : testRegistry(part)) {
        if (argc > 1 && std::string(name).find(argv[1]) == std::string::npos) continue;
        const int before = g_failed;
        try { fn(); } catch (const std::exception& e) { ++g_failed; std::printf("  EXCEPTION %s: %s\n", name, e.what()); }
        std::printf("%s %s\n", g_failed == before ? "[ OK ]" : "[FAIL]", name);
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
