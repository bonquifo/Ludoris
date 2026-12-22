// Own main() so every test binary uses the same (shared) gtest instance that the tests register into.
#include <gtest/gtest.h>

#include <windows.h>

#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    // Helper mode: tests that need a harmless, self-owned process to watch spawn a copy of the test executable with
    // `--ludoris-helper-sleep-ms <n>`; it does nothing but wait and exit (never a game, never anything third-party).
    if (argc >= 3 && std::strcmp(argv[1], "--ludoris-helper-sleep-ms") == 0) {
        Sleep(static_cast<DWORD>(std::atoi(argv[2])));
        return 0;
    }
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
