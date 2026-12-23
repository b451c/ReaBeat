#include "check.h"
#include <cstring>

// Runs every test, or only those whose name contains the first argument.
int main(int argc, char** argv)
{
    int run = 0, failed = 0;
    for (const auto& test : allTests())
    {
        if (argc > 1 && !std::strstr(test.name, argv[1]))
            continue;
        const int before = failedChecks();
        test.body();
        const bool ok = failedChecks() == before;
        std::printf("%s  %s\n", ok ? "ok  " : "FAIL", test.name);
        ++run;
        failed += ok ? 0 : 1;
    }
    std::printf("%d tests, %d failed\n", run, failed);
    return failed == 0 && run > 0 ? 0 : 1;
}
