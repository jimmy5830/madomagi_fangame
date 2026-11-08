#pragma once

// Minimal self-contained test harness (no third-party framework).

#include <cmath>
#include <cstdio>

namespace test
{

inline int g_failures = 0;

struct TestCase
{
    const char* name;
    void (*fn)();
};

template <std::size_t N>
int RunAll(const TestCase (&tests)[N])
{
    for (const TestCase& t : tests)
    {
        const int before = g_failures;
        t.fn();
        std::printf("[%s] %s\n", g_failures == before ? "PASS" : "FAIL", t.name);
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}

inline bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

} // namespace test

#define CHECK(expr)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(expr))                                                                                                   \
        {                                                                                                              \
            std::printf("  FAILED: %s (%s:%d)\n", #expr, __FILE__, __LINE__);                                          \
            ++::test::g_failures;                                                                                      \
        }                                                                                                              \
    } while (false)
