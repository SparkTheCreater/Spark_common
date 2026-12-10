#include "comm_fs.h"

#if defined(_WINDOWS_) || defined(_WINSOCK2API_) || defined(_WINSOCKAPI_)
#error comm_fs.h must not include Windows or Winsock headers
#endif

#include "test_framework.h"

using comm::Path;

COMM_TEST(path_join_and_absolute)
{
    const std::string separator(1, Path::NativeSeparator());
    COMM_EXPECT_EQ(Path::Join("", "leaf"), "leaf");
    COMM_EXPECT_EQ(Path::Join("parent", ""), "parent");
    COMM_EXPECT_EQ(Path::Join("parent//", "leaf"), "parent" + separator + "leaf");
    COMM_EXPECT_EQ(Path::Join("parent", "leaf"), "parent" + separator + "leaf");
    COMM_EXPECT_FALSE(Path::IsAbsolute("C:leaf"));
    COMM_EXPECT_FALSE(Path::IsAbsolute(""));
    COMM_EXPECT_TRUE(Path::IsSeparator('/'));
    COMM_EXPECT_TRUE(Path::IsSeparator('\\'));
#if defined(COMM_OS_WINDOWS)
    COMM_EXPECT_TRUE(Path::IsAbsolute("C:\\leaf"));
    COMM_EXPECT_TRUE(Path::IsAbsolute("X:/leaf"));
    COMM_EXPECT_TRUE(Path::IsAbsolute("\\\\host\\share"));
    COMM_EXPECT_TRUE(Path::IsAbsolute("//host/share"));
    COMM_EXPECT_FALSE(Path::IsAbsolute("/leaf"));
    COMM_EXPECT_EQ(Path::Join("parent", "X:/leaf"), "X:/leaf");
#else
    COMM_EXPECT_TRUE(Path::IsAbsolute("/leaf"));
    COMM_EXPECT_FALSE(Path::IsAbsolute("C:\\leaf"));
    COMM_EXPECT_EQ(Path::Join("parent", "/leaf"), "/leaf");
#endif
}

COMM_TEST(path_normalize_and_split)
{
    const std::string separator(1, Path::NativeSeparator());
    COMM_EXPECT_EQ(Path::Normalize("a//b/./../c/"), "a" + separator + "c");
    COMM_EXPECT_EQ(Path::Normalize("..\\a/../../b"), ".." + separator + ".." + separator + "b");
    COMM_EXPECT_EQ(Path::Normalize("/../../a//"), "/a");
    COMM_EXPECT_EQ(Path::Normalize("////.."), "/");
    COMM_EXPECT_EQ(Path::Normalize("a/.."), ".");
    COMM_EXPECT_EQ(Path::Normalize(""), "");
    COMM_EXPECT_EQ(Path::Normalize("C:\\..\\a/./.."), "C:\\");
    COMM_EXPECT_EQ(Path::Normalize("\\\\host\\share\\..\\x"), "\\\\host\\share\\x");
    COMM_EXPECT_EQ(Path::DirName("/"), "/");
    COMM_EXPECT_EQ(Path::BaseName("/"), "/");
    COMM_EXPECT_EQ(Path::DirName("leaf///"), ".");
    COMM_EXPECT_EQ(Path::DirName("dir//leaf///"), "dir");
    COMM_EXPECT_EQ(Path::DirName("C:\\leaf"), "C:\\");
    COMM_EXPECT_EQ(Path::DirName("\\\\host\\share\\leaf"), "\\\\host\\share");
    COMM_EXPECT_EQ(Path::BaseName("dir\\leaf///"), "leaf");
    COMM_EXPECT_EQ(Path::Extension(".bashrc"), "");
    COMM_EXPECT_EQ(Path::Extension("dir.d/file"), "");
    COMM_EXPECT_EQ(Path::Extension("a.tar.gz"), ".gz");
    COMM_EXPECT_EQ(Path::Extension(".."), "");
}

int main()
{
    return COMM_RUN_ALL_TESTS();
}
