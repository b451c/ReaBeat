#pragma once
// Minimal test helpers: no framework, no dependencies.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

struct TestCase
{
    const char* name;
    std::function<void()> body;
};

inline std::vector<TestCase>& allTests()
{
    static std::vector<TestCase> tests;
    return tests;
}

inline int& failedChecks()
{
    static int count = 0;
    return count;
}

struct RegisterTest
{
    RegisterTest(const char* name, std::function<void()> body) { allTests().push_back({name, std::move(body)}); }
};

#define TEST(id, description)                              \
    static void id();                                      \
    static const RegisterTest id##_registered(description, id); \
    static void id()

inline void reportFailure(const char* file, int line, const std::string& what)
{
    ++failedChecks();
    std::printf("      %s:%d: %s\n", file, line, what.c_str());
}

#define CHECK(condition) \
    do { if (!(condition)) reportFailure(__FILE__, __LINE__, #condition); } while (false)

#define CHECK_NEAR(actual, expected, tolerance)                                                  \
    do {                                                                                         \
        const double a_ = (actual), e_ = (expected);                                             \
        if (!(std::abs(a_ - e_) <= (tolerance)))                                                 \
            reportFailure(__FILE__, __LINE__, std::string(#actual) + " = " + std::to_string(a_)  \
                          + ", expected " + std::to_string(e_) + " +/- " + #tolerance);          \
    } while (false)
