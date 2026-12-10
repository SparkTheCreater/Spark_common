#include "comm_dylib.h"
#include "test_framework.h"

#if defined(_WINDOWS_) || defined(_WINSOCK2API_) || defined(_WINSOCKAPI_)
#error DynamicLibrary must not expose Windows headers
#endif

#include "win/win_utf8.h"

#include <utility>

namespace
{
std::string plugin_path;
}

COMM_TEST(load_and_resolve)
{
    comm::DynamicLibrary library;
    comm::ErrorCode error;
    COMM_EXPECT_EQ(library.GetSymbol("comm_plugin_add", &error), nullptr);
    COMM_EXPECT_EQ(error, comm::ErrorCode::kInvalidArg);
    COMM_EXPECT_FALSE(library.Open("", &error));
    COMM_EXPECT_EQ(error, comm::ErrorCode::kInvalidArg);
    COMM_ASSERT_TRUE(library.Open(plugin_path, &error));
    COMM_EXPECT_EQ(error, comm::ErrorCode::kOk);
    COMM_EXPECT_TRUE(library.IsOpen());
    COMM_EXPECT_NE(library.GetSymbol("comm_plugin_add"), nullptr);

    typedef int (*Add)(int, int);
    typedef const char* (*Name)();
    const Add add = library.GetSymbolAs<Add>("comm_plugin_add", &error);
    const Name name = library.GetSymbolAs<Name>("comm_plugin_name");
    COMM_ASSERT_TRUE(add != nullptr && name != nullptr);
    COMM_EXPECT_EQ(add(17, 25), 42);
    COMM_EXPECT_STREQ(name(), "comm_test_plugin");
    COMM_EXPECT_EQ(library.GetSymbol("missing_symbol", &error), nullptr);
    COMM_EXPECT_EQ(error, comm::ErrorCode::kNotFound);
    COMM_EXPECT_FALSE(library.LastError().empty());
#if defined(__linux__) && defined(__ELF__)
    COMM_EXPECT_EQ(library.GetSymbol("comm_plugin_null", &error), nullptr);
    COMM_EXPECT_EQ(error, comm::ErrorCode::kOk);
#endif

    COMM_EXPECT_FALSE(library.Open(plugin_path + ".missing", &error));
    COMM_EXPECT_FALSE(library.IsOpen());
    COMM_EXPECT_FALSE(library.LastError().empty());
}

COMM_TEST(move_and_close)
{
    comm::DynamicLibrary first;
    COMM_ASSERT_TRUE(first.Open(plugin_path));
    comm::DynamicLibrary second(std::move(first));
    COMM_EXPECT_FALSE(first.IsOpen());
    COMM_EXPECT_TRUE(second.IsOpen());
    COMM_ASSERT_TRUE(first.Open(plugin_path));
    first = std::move(second);
    COMM_EXPECT_FALSE(second.IsOpen());
    COMM_EXPECT_TRUE(first.IsOpen());
    comm::DynamicLibrary& alias = first;
    first = std::move(alias);
    COMM_EXPECT_TRUE(first.IsOpen());
    first.Close();
    first.Close();
    COMM_EXPECT_FALSE(first.IsOpen());

#if defined(COMM_OS_WINDOWS)
    COMM_EXPECT_STREQ(comm::DynamicLibrary::DefaultSuffix(), ".dll");
#elif defined(COMM_OS_APPLE)
    COMM_EXPECT_STREQ(comm::DynamicLibrary::DefaultSuffix(), ".dylib");
#else
    COMM_EXPECT_STREQ(comm::DynamicLibrary::DefaultSuffix(), ".so");
#endif
}

#if defined(COMM_OS_WINDOWS)
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
    if (argc != 2)
    {
        return 1;
    }
#if defined(COMM_OS_WINDOWS)
    if (!comm::win_detail::WideToUtf8(argv[1], plugin_path))
    {
        return 1;
    }
#else
    plugin_path = argv[1];
#endif
    return COMM_RUN_ALL_TESTS();
}
