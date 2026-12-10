#include "comm_process.h"
#include "test_framework.h"

#if defined(_WINDOWS_) || defined(_WINSOCK2API_) || defined(_WINSOCKAPI_)
#error Process must not expose Windows headers
#endif

#include "win/win_utf8.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <functional>
#include <thread>

#if defined(COMM_OS_POSIX)
#include <csignal>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using comm::ErrorCode;
using comm::Process;
using comm::ProcessOptions;

namespace
{
std::string child_path;
const char* const env_key = "SPARK_COMMON_TEST_PROCESS";

bool SetParentEnvironment()
{
#if defined(COMM_OS_WINDOWS)
    return SetEnvironmentVariableW(L"SPARK_COMMON_TEST_PROCESS", L"inherited") != FALSE;
#else
    return setenv(env_key, "inherited", 1) == 0;
#endif
}

bool SameDirectory(std::string lhs, std::string rhs)
{
#if defined(COMM_OS_WINDOWS)
    std::replace(lhs.begin(), lhs.end(), '/', '\\');
    std::replace(rhs.begin(), rhs.end(), '/', '\\');
    std::wstring wide_lhs;
    std::wstring wide_rhs;
    return comm::win_detail::Utf8ToWide(lhs, wide_lhs) &&
           comm::win_detail::Utf8ToWide(rhs, wide_rhs) &&
           CompareStringOrdinal(wide_lhs.c_str(), -1, wide_rhs.c_str(), -1, TRUE) == CSTR_EQUAL;
#else
    struct stat left;
    struct stat right;
    return stat(lhs.c_str(), &left) == 0 && stat(rhs.c_str(), &right) == 0 &&
           left.st_dev == right.st_dev && left.st_ino == right.st_ino;
#endif
}
}

COMM_TEST(exit_codes_and_launch_failures)
{
    Process process;
    int32 code = -1;
    ErrorCode error;
    COMM_EXPECT_FALSE(process.Launch({}, ProcessOptions(), &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    COMM_EXPECT_FALSE(process.Launch({""}, ProcessOptions(), &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);
    COMM_EXPECT_FALSE(process.Launch({child_path + ".missing"}, ProcessOptions(), &error));
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);
    COMM_EXPECT_EQ(process.Pid(), 0U);
    ProcessOptions options;
    options.working_dir = child_path + ".missing";
    COMM_EXPECT_FALSE(process.Launch({child_path}, options, &error));
#if defined(COMM_OS_POSIX)
    COMM_EXPECT_EQ(error, ErrorCode::kNotFound);
#endif
    options.working_dir.clear();
    options.env_overrides.emplace_back("invalid=key", "x");
    COMM_EXPECT_FALSE(process.Launch({child_path}, options, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kInvalidArg);

    COMM_ASSERT_TRUE(process.Launch({child_path}));
    COMM_ASSERT_TRUE(process.Wait(code));
    COMM_EXPECT_EQ(code, 0);
    COMM_EXPECT_EQ(process.Pid(), 0U);
    COMM_ASSERT_TRUE(process.Launch({child_path, "--exit", "42"}));
    bool exited = false;
    COMM_ASSERT_TRUE(process.WaitFor(5000, code, exited, &error));
    COMM_EXPECT_TRUE(exited);
    COMM_EXPECT_EQ(code, 42);
    COMM_EXPECT_EQ(error, ErrorCode::kOk);
    COMM_ASSERT_TRUE(process.Wait(code));
    COMM_EXPECT_EQ(code, 42);
}

COMM_TEST(pipes_and_flood)
{
    Process process;
    ProcessOptions options;
    options.capture_stdout = true;
    std::string out;
    std::string err;
    int32 code = -1;
    COMM_ASSERT_TRUE(process.Launch({child_path, "--stdout", "out"}, options));
    COMM_ASSERT_TRUE(process.ReadStdout(out));
    COMM_EXPECT_EQ(out, "out");
    COMM_EXPECT_FALSE(process.ReadStderr(err));
    COMM_ASSERT_TRUE(process.Wait(code));
    COMM_EXPECT_EQ(code, 0);

    options.capture_stdout = false;
    options.capture_stderr = true;
    COMM_ASSERT_TRUE(process.Launch({child_path, "--stderr", "err"}, options));
    COMM_ASSERT_TRUE(process.ReadStderr(err));
    COMM_EXPECT_EQ(err, "err");
    COMM_ASSERT_TRUE(process.Wait(code));
    COMM_EXPECT_EQ(code, 0);

    options.capture_stdout = true;
    COMM_ASSERT_TRUE(process.Launch({child_path, "--flood-both", "128"}, options));
    COMM_ASSERT_TRUE(process.WaitAndCapture(code, &out, &err, 5000));
    COMM_EXPECT_EQ(code, 0);
    COMM_EXPECT_EQ(out, std::string(128 * 1024, 'o'));
    COMM_EXPECT_EQ(err, std::string(128 * 1024, 'e'));
    COMM_ASSERT_TRUE(process.Launch({child_path, "--flood-both", "128"}, options));
    COMM_ASSERT_TRUE(process.WaitAndCapture(code, nullptr, &err, 5000));
    COMM_EXPECT_EQ(code, 0);
    COMM_EXPECT_EQ(err, std::string(128 * 1024, 'e'));
}

COMM_TEST(concurrent_launches_keep_capture_separate)
{
    const auto run = [](const char* text, bool& success)
    {
        Process process;
        ProcessOptions options;
        options.capture_stdout = true;
        options.capture_stderr = true;
        success = true;
        for (int i = 0; i < 4; ++i)
        {
            std::string out;
            std::string err;
            int32 code;
            if (!process.Launch({child_path, "--stdout", text, "--stderr", text}, options) ||
                !process.WaitAndCapture(code, &out, &err, 5000) ||
                code != 0 || out != text || err != text)
            {
                success = false;
                return;
            }
        }
    };
    bool first = false;
    bool second = false;
    std::thread a(run, "first", std::ref(first));
    std::thread b(run, "second", std::ref(second));
    a.join();
    b.join();
    COMM_EXPECT_TRUE(first);
    COMM_EXPECT_TRUE(second);
}

COMM_TEST(utf8_directory_and_arguments)
{
    Process process;
    ProcessOptions options;
    options.capture_stdout = true;
    int32 code = -1;
    std::string out;
    const std::string utf8 = u8"中文参数";
    COMM_ASSERT_TRUE(process.Launch({child_path, "--dump-args", "", "two words", "a\tb", "\"",
                                    R"(a\"b)", R"(a\\"b)", R"(path with a trailing slash\\)", utf8},
                                   options));
    COMM_ASSERT_TRUE(process.WaitAndCapture(code, &out, nullptr, 5000));
    COMM_EXPECT_EQ(code, 0);
    COMM_EXPECT_EQ(out, "\ntwo words\na\tb\n\"\na\\\"b\na\\\\\"b\npath with a trailing slash\\\\\n" +
                        utf8 + "\n");

    options.working_dir = child_path.substr(0, child_path.find_last_of("/\\")) + "/..";
    COMM_ASSERT_TRUE(process.Launch({child_path, "--cwd"}, options));
    COMM_ASSERT_TRUE(process.WaitAndCapture(code, &out, nullptr, 5000));
    COMM_EXPECT_EQ(code, 0);
#if defined(COMM_OS_WINDOWS)
    std::wstring directory;
    COMM_ASSERT_TRUE(comm::win_detail::Utf8ToWide(options.working_dir, directory));
    wchar_t full[MAX_PATH];
    const DWORD length = GetFullPathNameW(directory.c_str(), MAX_PATH, full, nullptr);
    COMM_ASSERT_TRUE(length != 0 && length < MAX_PATH);
    COMM_ASSERT_TRUE(comm::win_detail::WideToUtf8(full, options.working_dir));
#endif
    COMM_EXPECT_TRUE(SameDirectory(out, options.working_dir));
}

COMM_TEST(environment)
{
    COMM_ASSERT_TRUE(SetParentEnvironment());
    Process process;
    ProcessOptions options;
    options.capture_stdout = true;
    std::string out;
    int32 code = -1;
    COMM_ASSERT_TRUE(process.Launch({child_path, "--env", env_key}, options));
    COMM_ASSERT_TRUE(process.WaitAndCapture(code, &out, nullptr, 5000));
    COMM_EXPECT_EQ(code, 0);
    COMM_EXPECT_EQ(out, "inherited");

#if defined(COMM_OS_WINDOWS)
    options.env_overrides.emplace_back("spark_common_test_process", u8"覆盖=值");
#else
    options.env_overrides.emplace_back(env_key, u8"覆盖=值");
#endif
    COMM_ASSERT_TRUE(process.Launch({child_path, "--env", env_key}, options));
    COMM_ASSERT_TRUE(process.WaitAndCapture(code, &out, nullptr, 5000));
    COMM_EXPECT_EQ(code, 0);
    COMM_EXPECT_EQ(out, u8"覆盖=值");

    options.clear_env = true;
    options.env_overrides.clear();
    COMM_ASSERT_TRUE(process.Launch({child_path, "--env", env_key}, options));
    COMM_ASSERT_TRUE(process.WaitAndCapture(code, &out, nullptr, 5000));
    COMM_EXPECT_EQ(code, 0);
    COMM_EXPECT_TRUE(out.empty());
    options.env_overrides.emplace_back(env_key, "new");
    COMM_ASSERT_TRUE(process.Launch({child_path, "--env", env_key}, options));
    COMM_ASSERT_TRUE(process.WaitAndCapture(code, &out, nullptr, 5000));
    COMM_EXPECT_EQ(code, 0);
    COMM_EXPECT_EQ(out, "new");
}

COMM_TEST(timeout_kill_and_move)
{
    Process first;
    ProcessOptions options;
    options.capture_stdout = true;
    int32 code = -1;
    bool exited = true;
    ErrorCode error;
    std::string out;
    COMM_ASSERT_TRUE(first.Launch({child_path, "--stdout", "partial", "--sleep-ms", "10000"}, options));
    const uint64 pid = first.Pid();
    COMM_EXPECT_NE(pid, 0U);
    COMM_EXPECT_TRUE(first.IsRunning());
    COMM_EXPECT_FALSE(first.Launch({child_path}, options, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kBusy);
    COMM_EXPECT_FALSE(first.WaitFor(10, code, exited, &error));
    COMM_EXPECT_FALSE(exited);
    COMM_EXPECT_EQ(error, ErrorCode::kTimedOut);
    COMM_EXPECT_EQ(code, -1);
    COMM_EXPECT_FALSE(first.WaitAndCapture(code, &out, nullptr, 10, &error));
    COMM_EXPECT_EQ(error, ErrorCode::kTimedOut);

    Process second(std::move(first));
    COMM_EXPECT_EQ(first.Pid(), 0U);
    first = std::move(second);
    COMM_EXPECT_EQ(second.Pid(), 0U);
    COMM_EXPECT_EQ(first.Pid(), pid);
    COMM_ASSERT_TRUE(first.Kill());
    COMM_ASSERT_TRUE(first.WaitAndCapture(code, &out, nullptr, 5000));
#if defined(COMM_OS_POSIX)
    COMM_EXPECT_EQ(code, 128 + SIGKILL);
    int status;
    COMM_EXPECT_EQ(waitpid(static_cast<pid_t>(pid), &status, WNOHANG), -1);
    COMM_EXPECT_EQ(errno, ECHILD);
#else
    COMM_EXPECT_EQ(code, 1);
#endif
}

#if defined(COMM_OS_POSIX)
COMM_TEST(path_search_and_destructor_reap)
{
    const size_t split = child_path.find_last_of('/');
    COMM_ASSERT_TRUE(split != std::string::npos);
    ProcessOptions options;
    options.working_dir = child_path.substr(0, split);
    options.clear_env = true;
    options.env_overrides.emplace_back("PATH", "nonexistent:.");
    options.capture_stderr = true;
    uint64 pid;
    {
        Process process;
        COMM_ASSERT_TRUE(process.Launch({child_path.substr(split + 1), "--sleep-ms", "10000"}, options));
        pid = process.Pid();
    }
    int status;
    COMM_EXPECT_EQ(waitpid(static_cast<pid_t>(pid), &status, WNOHANG), -1);
    COMM_EXPECT_EQ(errno, ECHILD);
}

COMM_TEST(closed_standard_descriptor)
{
    const int saved = dup(STDOUT_FILENO);
    COMM_ASSERT_TRUE(saved >= 0);
    const int flagged = fcntl(saved, F_SETFD, FD_CLOEXEC);
    const int closed = close(STDOUT_FILENO);
    Process process;
    ProcessOptions options;
    options.capture_stdout = true;
    const bool launched = process.Launch({child_path, "--stdout", "restored"}, options);
    const int restored = dup2(saved, STDOUT_FILENO);
    close(saved);
    COMM_EXPECT_EQ(flagged, 0);
    COMM_EXPECT_EQ(closed, 0);
    COMM_EXPECT_EQ(restored, STDOUT_FILENO);
    COMM_ASSERT_TRUE(launched);
    int32 code;
    std::string out;
    COMM_ASSERT_TRUE(process.WaitAndCapture(code, &out, nullptr, 5000));
    COMM_EXPECT_EQ(code, 0);
    COMM_EXPECT_EQ(out, "restored");
}
#endif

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
    if (!comm::win_detail::WideToUtf8(argv[1], child_path))
    {
        return 1;
    }
#else
    const std::unique_ptr<char, decltype(&std::free)> absolute(realpath(argv[1], nullptr), &std::free);
    if (!absolute)
    {
        return 1;
    }
    child_path = absolute.get();
#endif
    return COMM_RUN_ALL_TESTS();
}
