#ifndef COMM_TEST_FRAMEWORK_H
#define COMM_TEST_FRAMEWORK_H

#include <cstdio>
#include <cstring>

namespace comm_test
{
struct Test;

struct Suite
{
    Test* first;
    Test* last;
    unsigned failures;
};

inline Suite& Tests()
{
    static Suite suite = {};
    return suite;
}

struct Test
{
    Test(const char* test_name, void (*test_run)())
        : name(test_name), run(test_run), next(nullptr)
    {
        Suite& suite = Tests();
        if (suite.last == nullptr)
        {
            suite.first = this;
        }
        else
        {
            suite.last->next = this;
        }
        suite.last = this;
    }

    const char* name;
    void (*run)();
    Test* next;
};

inline bool Expect(bool passed, const char* expression, const char* file, int line)
{
    if (!passed)
    {
        ++Tests().failures;
        std::printf("%s:%d: expectation failed: %s\n", file, line, expression);
    }
    return passed;
}

inline bool StringsEqual(const char* lhs, const char* rhs)
{
    return lhs == rhs || (lhs != nullptr && rhs != nullptr && std::strcmp(lhs, rhs) == 0);
}

inline int RunAllTests()
{
    Suite& suite = Tests();
    if (suite.first == nullptr)
    {
        std::puts("No tests registered");
        return 1;
    }

    suite.failures = 0;
    unsigned total = 0;
    unsigned failed = 0;
    for (const Test* test = suite.first; test != nullptr; test = test->next)
    {
        const unsigned prior_failures = suite.failures;
        test->run();
        const bool passed = suite.failures == prior_failures;
        std::printf("[%s] %s\n", passed ? "PASS" : "FAIL", test->name);
        ++total;
        if (!passed)
        {
            ++failed;
        }
    }
    std::printf("%u/%u tests passed\n", total - failed, total);
    return failed == 0 ? 0 : 1;
}
}

#define COMM_TEST(name) \
    static void name(); \
    static ::comm_test::Test comm_test_registration_##name(#name, &name); \
    static void name()

#define COMM_TEST_EXPECT(condition, text) \
    ::comm_test::Expect(static_cast<bool>(condition), text, __FILE__, __LINE__)
#define COMM_TEST_COMPARE(lhs, op, rhs) \
    COMM_TEST_EXPECT((lhs) op (rhs), #lhs " " #op " " #rhs)

#define COMM_EXPECT_TRUE(expr) COMM_TEST_EXPECT(expr, #expr)
#define COMM_EXPECT_FALSE(expr) COMM_TEST_EXPECT(!static_cast<bool>(expr), "!(" #expr ")")
#define COMM_EXPECT_EQ(lhs, rhs) COMM_TEST_COMPARE(lhs, ==, rhs)
#define COMM_EXPECT_NE(lhs, rhs) COMM_TEST_COMPARE(lhs, !=, rhs)
#define COMM_EXPECT_LT(lhs, rhs) COMM_TEST_COMPARE(lhs, <, rhs)
#define COMM_EXPECT_LE(lhs, rhs) COMM_TEST_COMPARE(lhs, <=, rhs)
#define COMM_EXPECT_GT(lhs, rhs) COMM_TEST_COMPARE(lhs, >, rhs)
#define COMM_EXPECT_GE(lhs, rhs) COMM_TEST_COMPARE(lhs, >=, rhs)
#define COMM_EXPECT_STREQ(lhs, rhs) \
    COMM_TEST_EXPECT(::comm_test::StringsEqual(lhs, rhs), #lhs " equals " #rhs)

#define COMM_TEST_ASSERT(expect) \
    do \
    { \
        if (!(expect)) \
        { \
            return; \
        } \
    } \
    while (false)

#define COMM_ASSERT_TRUE(expr) COMM_TEST_ASSERT(COMM_EXPECT_TRUE(expr))
#define COMM_ASSERT_EQ(lhs, rhs) COMM_TEST_ASSERT(COMM_EXPECT_EQ(lhs, rhs))

#define COMM_RUN_ALL_TESTS() ::comm_test::RunAllTests()

#endif
