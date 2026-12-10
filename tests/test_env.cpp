#include "comm_env.h"

#if defined(_WINDOWS_) || defined(_WINSOCK2API_) || defined(_WINSOCKAPI_)
#error comm_env.h must not include Windows or Winsock headers
#endif

#include "test_framework.h"

using comm::Env;
using comm::ErrorCode;

namespace
{
class TempVariable
{
public:
    TempVariable() : name("SPARK_COMM_ENV_TEST_" + std::to_string(Env::Pid()))
    {
        had_original_ = Env::Get(name, original_);
    }

    ~TempVariable()
    {
        COMM_EXPECT_TRUE(had_original_ ? Env::Set(name, original_) : Env::Unset(name));
    }

    TempVariable(const TempVariable&) = delete;
    TempVariable& operator=(const TempVariable&) = delete;

    const std::string name;

private:
    std::string original_;
    bool had_original_;
};
}

COMM_TEST(env_round_trip_and_missing)
{
    TempVariable variable;
    ErrorCode error = ErrorCode::kError;
    std::string value = "unchanged";
    COMM_ASSERT_TRUE(Env::Unset(variable.name, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_EXPECT_FALSE(Env::Get(variable.name, value, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);
    COMM_EXPECT_EQ(value, "unchanged");

    const std::string utf8 = u8"测试变量的值";
    COMM_ASSERT_TRUE(Env::Set(variable.name, utf8, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_ASSERT_TRUE(Env::Get(variable.name, value, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_EXPECT_EQ(value, utf8);

    const std::string long_value = std::string(4096, 'x') + utf8;
    COMM_ASSERT_TRUE(Env::Set(variable.name, long_value, &error));
    COMM_ASSERT_TRUE(Env::Get(variable.name, value, &error));
    COMM_EXPECT_EQ(value, long_value);

    COMM_ASSERT_TRUE(Env::Set(variable.name, "", &error));
    COMM_ASSERT_TRUE(Env::Get(variable.name, value, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_EXPECT_TRUE(value.empty());
    COMM_ASSERT_TRUE(Env::Unset(variable.name, &error));
    COMM_EXPECT_FALSE(Env::Get(variable.name, value, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);
    COMM_EXPECT_TRUE(Env::Unset(variable.name, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
}

COMM_TEST(env_invalid_names_and_values)
{
    const std::string names[] = {"", "A=B", std::string("A\0B", 3)};
    std::string value;
    ErrorCode error = ErrorCode::kOk;
    for (const std::string& name : names)
    {
        COMM_EXPECT_FALSE(Env::Get(name, value, &error));
        COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
        COMM_EXPECT_FALSE(Env::Set(name, "value", &error));
        COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
        COMM_EXPECT_FALSE(Env::Unset(name, &error));
        COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    }
    TempVariable variable;
    COMM_EXPECT_FALSE(Env::Set(variable.name, std::string("a\0b", 3), &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
}

COMM_TEST(env_operating_system)
{
#if defined(COMM_OS_WINDOWS)
    COMM_EXPECT_EQ(Env::OsName(), "Windows");
#elif defined(COMM_OS_MACOS)
    COMM_EXPECT_EQ(Env::OsName(), "macOS");
#elif defined(COMM_OS_IOS)
    COMM_EXPECT_EQ(Env::OsName(), "iOS");
#elif defined(COMM_OS_ANDROID)
    COMM_EXPECT_EQ(Env::OsName(), "Android");
#else
    COMM_EXPECT_EQ(Env::OsName(), "Linux");
#endif
    COMM_EXPECT_FALSE(Env::OsVersion().empty());
    COMM_EXPECT_FALSE(Env::ArchName().empty());
    std::string hostname;
    ErrorCode error = ErrorCode::kError;
    COMM_ASSERT_TRUE(Env::HostName(hostname, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_EXPECT_FALSE(hostname.empty());
    COMM_EXPECT_TRUE(Env::Pid() > 0);
#if defined(COMM_OS_POSIX)
    COMM_EXPECT_TRUE(Env::Ppid() > 0);
#endif
    COMM_EXPECT_TRUE(Env::ProcessorCount() >= 1);
}

COMM_TEST(env_physical_memory)
{
    uint64 total = 0;
    uint64 available = 0;
    ErrorCode error = ErrorCode::kError;
    COMM_ASSERT_TRUE(Env::TotalMemoryBytes(total, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_ASSERT_TRUE(Env::AvailableMemoryBytes(available, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_EXPECT_TRUE(total > 0);
    COMM_EXPECT_LE(available, total);
}

int main()
{
    return COMM_RUN_ALL_TESTS();
}
