#pragma once

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace MatrixTest {

struct TestCase {
    const char* name;
    void (*fn)();
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

inline int registerTest(const char* name, void (*fn)()) {
    registry().push_back(TestCase{name, fn});
    return 0;
}

inline int runAll(const char* suiteName) {
    int failures = 0;
    std::printf("=== Running %s (%zu tests) ===\n", suiteName, registry().size());
    for (const auto& tc : registry()) {
        try {
            tc.fn();
            std::printf("  [PASS] %s\n", tc.name);
        } catch (const std::exception& ex) {
            std::fprintf(stderr, "  [FAIL] %s: %s\n", tc.name, ex.what());
            ++failures;
        } catch (...) {
            std::fprintf(stderr, "  [FAIL] %s: unknown exception\n", tc.name);
            ++failures;
        }
    }
    if (failures > 0) {
        std::fprintf(stderr, "=== %s FAILED (%d failures) ===\n", suiteName, failures);
        return 1;
    }
    std::printf("=== %s PASSED ===\n", suiteName);
    return 0;
}

} // namespace MatrixTest

#define MATRIX_TEST(name)                                                                          \
    static void test_fn_##name();                                                                  \
    static const int test_reg_##name = ::MatrixTest::registerTest(#name, &test_fn_##name);         \
    static void test_fn_##name()

#define MATRIX_EXPECT_TRUE(cond)                                                                   \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            throw std::runtime_error(std::string("Expected true: ") + #cond);                      \
        }                                                                                          \
    } while (false)

#define MATRIX_EXPECT_EQ(a, b)                                                                     \
    do {                                                                                           \
        if (!((a) == (b))) {                                                                       \
            throw std::runtime_error(std::string("Expected equal: ") + #a + " == " + #b);          \
        }                                                                                          \
    } while (false)
