#include "comm_log.h"
#include "test_framework.h"

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include <dirent.h>
#include <unistd.h>

namespace
{
void ReadAndRemoveLogs(const char* directory, std::string& contents, unsigned& log_count)
{
    DIR* entries = opendir(directory);
    if (entries != nullptr)
    {
        for (;;)
        {
            errno = 0;
            const dirent* entry = readdir(entries);
            if (entry == nullptr)
            {
                COMM_EXPECT_EQ(errno, 0);
                break;
            }
            const std::string name(entry->d_name);
            if (name == "." || name == "..")
            {
                continue;
            }
            const std::string path = std::string(directory) + "/" + name;
            if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".log") == 0)
            {
                ++log_count;
                std::ifstream input(path.c_str(), std::ios::binary);
                COMM_EXPECT_TRUE(input.is_open());
                if (input.is_open())
                {
                    contents.append(std::istreambuf_iterator<char>(input),
                                    std::istreambuf_iterator<char>());
                }
            }
            COMM_EXPECT_EQ(unlink(path.c_str()), 0);
        }
        COMM_EXPECT_EQ(closedir(entries), 0);
    }
    else
    {
        COMM_EXPECT_TRUE(entries != nullptr);
    }
    COMM_EXPECT_EQ(rmdir(directory), 0);
}
}

COMM_TEST(legacy_log_macros_write_to_disk)
{
    char directory[] = "comm-log-XXXXXX";
    COMM_ASSERT_TRUE(mkdtemp(directory) != nullptr);

    CommLogConfig config = {};
    config.log_dir = directory;
    config.queue_capacity = 32;
    config.flush_interval_ms = 25;
    config.console_level = LOG_LEVEL_NONE;
    config.file_level = LOG_LEVEL_INFO;
    config.level = LOG_LEVEL_INFO;
    const int32 init_result = comm_log_init(&config);
    COMM_EXPECT_EQ(init_result, RET_OK);
    if (init_result == RET_OK)
    {
        LOG_INFO("wave-one compatibility %s", "info");
        LOG_WARN("wave-one compatibility %s", "warning");
        LOG_ERROR("wave-one compatibility %s", "error");
        comm_log_flush();
        COMM_EXPECT_EQ(comm_log_get_last_io_error(), 0);
        comm_log_fini();
        COMM_EXPECT_EQ(comm_log_get_last_io_error(), 0);
    }

    std::string contents;
    unsigned log_count = 0;
    ReadAndRemoveLogs(directory, contents, log_count);
    COMM_EXPECT_GT(log_count, 0U);
    COMM_EXPECT_NE(contents.find("wave-one compatibility info"), std::string::npos);
    COMM_EXPECT_NE(contents.find("wave-one compatibility warning"), std::string::npos);
    COMM_EXPECT_NE(contents.find("wave-one compatibility error"), std::string::npos);
}

int main()
{
    return COMM_RUN_ALL_TESTS();
}
