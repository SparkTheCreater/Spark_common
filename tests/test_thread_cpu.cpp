#include "comm_thread.h"
#include "comm_cpuInfo.h"
#include "comm_lock.h"
#include "test_framework.h"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace
{

struct ThreadRun
{
    uint64 id = 0;
    bool valid_self = false;
    bool named = false;
};

void* CALLBACK RunThread(void* data)
{
    ThreadRun& state = *static_cast<ThreadRun*>(data);
    state.id = Thread::GetCurrentThreadId();
    state.valid_self = Thread::GetSelfId() != COMM_INVALID_THREAD;
    state.named = Thread::SetName("comm-test-thread-name");
#if defined(COMM_OS_LINUX)
    char name[16] = {};
    state.named = state.named && pthread_getname_np(pthread_self(), name, sizeof(name)) == 0 &&
        std::strcmp(name, "comm-test-threa") == 0;
#endif
    Thread::YieldThread();
    return data;
}

void* CALLBACK RunDetached(void* data)
{
    static_cast<comm::Event*>(data)->Set();
    return nullptr;
}

COMM_TEST(thread_creation_and_identity)
{
    const uint64 self_id = Thread::GetCurrentThreadId();
    COMM_EXPECT_NE(self_id, 0U);
    COMM_EXPECT_NE(Thread::GetSelfId(), COMM_INVALID_THREAD);
    COMM_EXPECT_GE(Thread::HardwareConcurrency(), 1U);
    COMM_EXPECT_FALSE(Thread::SetName(nullptr));
    COMM_EXPECT_EQ(Thread::Wait(COMM_INVALID_THREAD), RET_ERROR);
    COMM_EXPECT_EQ(Thread::Wait(Thread::GetSelfId()), RET_ERROR);
    COMM_EXPECT_EQ(Thread::Create(nullptr, nullptr), COMM_INVALID_THREAD);
    COMM_EXPECT_FALSE(Thread::CreateDetached(nullptr, nullptr));

    ThreadRun state;
    const auto child = Thread::Create(&RunThread, &state);
    COMM_ASSERT_TRUE(child != COMM_INVALID_THREAD);
    COMM_ASSERT_EQ(Thread::Wait(child), RET_OK);
    COMM_EXPECT_TRUE(state.valid_self);
    COMM_EXPECT_TRUE(state.named);
    COMM_EXPECT_NE(state.id, 0U);
    COMM_EXPECT_NE(state.id, self_id);

    static comm::Event detached_done;
    COMM_ASSERT_TRUE(Thread::CreateDetached(&RunDetached, &detached_done));
    COMM_EXPECT_TRUE(detached_done.WaitFor(2000));
}

COMM_TEST(thread_platform_scheduling)
{
    COMM_EXPECT_EQ(comm::SetThreadPriority(COMM_INVALID_THREAD, comm::ThreadPriority::kNormal), RET_ERROR);
#if defined(COMM_OS_POSIX)
    COMM_EXPECT_EQ(Thread::Suspend(Thread::GetSelfId()), COMM_NOSUPPORT);
    COMM_EXPECT_EQ(Thread::Resume(Thread::GetSelfId()), COMM_NOSUPPORT);
    ThreadRun state;
    for (const bool suspended : {true, false})
    {
        const auto invalid = Thread::Create(&RunThread, &state, suspended ? 0U : 1U, suspended);
        if (!COMM_EXPECT_EQ(invalid, COMM_INVALID_THREAD))
        {
            COMM_EXPECT_EQ(Thread::Wait(invalid), RET_OK);
        }
    }
    COMM_EXPECT_EQ(Thread::SetPriority(COMM_INVALID_THREAD, 0), RET_ERROR);
    COMM_EXPECT_EQ(Thread::SetSchedPolicy(COMM_INVALID_THREAD, SCHED_OTHER), RET_ERROR);
    int policy = 0;
    sched_param param = {};
    if (pthread_getschedparam(pthread_self(), &policy, &param) == 0 &&
        sched_get_priority_min(policy) == 0 && sched_get_priority_max(policy) == 0)
    {
        COMM_EXPECT_EQ(comm::SetThreadPriority(Thread::GetSelfId(), comm::ThreadPriority::kHighest), COMM_NOSUPPORT);
    }
#else
    // The Windows callback must not execute until a suspended thread is resumed.
    ThreadRun state;
    const auto child = Thread::Create(&RunThread, &state, 0, true);
    COMM_ASSERT_TRUE(child != COMM_INVALID_THREAD);
    COMM_EXPECT_EQ(state.id, 0U);
    COMM_ASSERT_EQ(Thread::Resume(child), RET_OK);
    COMM_ASSERT_EQ(Thread::Wait(child), RET_OK);
    COMM_EXPECT_NE(state.id, 0U);
#endif
}

COMM_TEST(legacy_tls_isolation)
{
    const uint32 key = ThreadTls::Create();
    COMM_ASSERT_TRUE(key != COMM_INVALID_TLS);
    int parent = 2;
    COMM_EXPECT_EQ(ThreadTls::SetValue(key, &parent), RET_OK);
    bool isolated = false;
    {
        comm::ScopedThread thread;
        COMM_EXPECT_TRUE(thread.Start([&]
        {
            int child = 3;
            isolated = ThreadTls::GetValue(key) == nullptr &&
                ThreadTls::SetValue(key, &child) == RET_OK &&
                ThreadTls::GetValue(key) == &child;
        }
        ));
    }
    COMM_EXPECT_TRUE(isolated);
    COMM_EXPECT_EQ(ThreadTls::GetValue(key), &parent);
    COMM_EXPECT_EQ(ThreadTls::Destroy(key), RET_OK);
    COMM_EXPECT_EQ(ThreadTls::SetValue(COMM_INVALID_TLS, nullptr), RET_ERROR);
    COMM_EXPECT_EQ(ThreadTls::GetValue(COMM_INVALID_TLS), nullptr);
    COMM_EXPECT_EQ(ThreadTls::Destroy(COMM_INVALID_TLS), RET_ERROR);
}

struct CountedValue
{
    CountedValue(int n, std::atomic<unsigned>& count) : value(n), destroyed(count)
    {
    }

    ~CountedValue()
    {
        ++destroyed;
    }

    int value;
    std::atomic<unsigned>& destroyed;
};

void CALLBACK CountTlsDestruction(void* data)
{
    ++*static_cast<std::atomic<unsigned>*>(data);
}

COMM_TEST(typed_and_raw_tls_cleanup)
{
    std::atomic<unsigned> destroyed(0);
    {
        comm::ThreadLocal<CountedValue> storage;
        COMM_ASSERT_TRUE(storage.IsValid());
        COMM_ASSERT_TRUE(storage.Emplace(1, destroyed));
        COMM_ASSERT_TRUE(storage.Emplace(2, destroyed));
        COMM_EXPECT_EQ(destroyed.load(), 1U);

        comm::ThreadLocalKey original(&CountTlsDestruction);
        COMM_ASSERT_TRUE(original.IsValid());
        comm::ThreadLocalKey moved(std::move(original));
        COMM_EXPECT_FALSE(original.IsValid());
        original = std::move(moved);
        COMM_EXPECT_FALSE(moved.IsValid());

        bool isolated = false;
        {
            comm::ScopedThread child;
            COMM_ASSERT_TRUE(child.Start([&]
            {
                isolated = storage.Get() == nullptr && storage.Emplace(3, destroyed) &&
                    storage.Get()->value == 3 && original.GetValue() == nullptr &&
                    original.SetValue(&destroyed);
            }
            ));
        }
        COMM_EXPECT_TRUE(isolated);
        COMM_EXPECT_EQ(destroyed.load(), 3U);
        COMM_ASSERT_TRUE(storage.Get() != nullptr);
        COMM_EXPECT_EQ(storage.Get()->value, 2);
        COMM_EXPECT_EQ(original.GetValue(), nullptr);
    }
    COMM_EXPECT_EQ(destroyed.load(), 4U);

    comm::ThreadLocal<int> value;
    COMM_ASSERT_TRUE(value.Set(5));
    COMM_EXPECT_TRUE(value.Reset());
    COMM_EXPECT_EQ(value.Get(), nullptr);
}

void SaveOwnedInt(std::unique_ptr<int> input, int& output)
{
    output = *input;
}

COMM_TEST(scoped_thread_join_and_move)
{
    int output = 0;
    int replaced = 0;
    {
        comm::ScopedThread unused;
        comm::ScopedThread thread;
        COMM_EXPECT_FALSE(unused.Joinable());
        COMM_EXPECT_FALSE(unused.Join());
        COMM_ASSERT_TRUE(thread.Start(SaveOwnedInt, std::unique_ptr<int>(new int(42)), std::ref(output)));
        COMM_EXPECT_FALSE(thread.Start(SaveOwnedInt, std::unique_ptr<int>(), std::ref(output)));
        comm::ScopedThread moved(std::move(thread));
        COMM_EXPECT_FALSE(thread.Joinable());
        COMM_EXPECT_TRUE(moved.Joinable());
        COMM_ASSERT_TRUE(unused.Start(SaveOwnedInt, std::unique_ptr<int>(new int(7)), std::ref(replaced)));
        unused = std::move(moved);
        COMM_EXPECT_EQ(replaced, 7);
        COMM_EXPECT_FALSE(moved.Joinable());
        COMM_EXPECT_TRUE(unused.Joinable());
    }
    COMM_EXPECT_EQ(output, 42);
}

COMM_TEST(cpu_usage_and_snapshot)
{
    double usage = -1.0;
    COMM_ASSERT_TRUE(comm::GetCpuUsagePercent(usage));
    COMM_EXPECT_EQ(usage, 0.0);
    COMM_ASSERT_TRUE(comm::GetCpuUsagePercentInstant(usage, 0));
    COMM_EXPECT_GE(usage, 0.0);
    COMM_EXPECT_LE(usage, 100.0);
    COMM_ASSERT_TRUE(comm::GetCpuUsagePercentAbsolute(usage));
    COMM_EXPECT_GE(usage, 0.0);
    COMM_EXPECT_LE(usage, 100.0);
    COMM_ASSERT_TRUE(comm::GetCpuUsagePercentDelta1s(usage));
    COMM_EXPECT_GE(usage, 0.0);
    COMM_EXPECT_LE(usage, 100.0);

    comm::CpuInfoSnapshot child = {};
    comm::ScopedThread reader;
    COMM_ASSERT_TRUE(reader.Start([&]
    {
        child = comm::GetCpuInfo();
    }
    ));
    const comm::CpuInfoSnapshot self = comm::GetCpuInfo();
    COMM_ASSERT_TRUE(reader.Join());
    const comm::CpuInfoSnapshot* const snapshots[] = {&self, &child};
    for (const auto* snapshot : snapshots)
    {
        COMM_EXPECT_TRUE(snapshot->has_usage);
        COMM_EXPECT_GE(snapshot->usage_percent, 0.0);
        COMM_EXPECT_LE(snapshot->usage_percent, 100.0);
        if (!snapshot->has_temp)
        {
            COMM_EXPECT_EQ(snapshot->temp_celsius, 0.0);
        }
    }
}

COMM_TEST(cpu_usage_counter_discontinuities)
{
    using comm::detail::CpuTimes;
    using comm::detail::CpuUsageDelta;
    const CpuTimes baseline = {100, 120, 10};
    COMM_EXPECT_EQ(CpuUsageDelta(baseline, CpuTimes{110, 125, 25}), 50.0);
    COMM_EXPECT_EQ(CpuUsageDelta(baseline, baseline), 0.0);
    COMM_EXPECT_EQ(CpuUsageDelta(baseline, CpuTimes{120, 125, 10}), 0.0);
    COMM_EXPECT_EQ(CpuUsageDelta(baseline, CpuTimes{99, 125, 30}), 0.0);
    COMM_EXPECT_EQ(CpuUsageDelta(baseline, CpuTimes{101, 2, 200}), 0.0);
    COMM_EXPECT_EQ(CpuUsageDelta(baseline, CpuTimes{101, 140, 2}), 0.0);
    COMM_EXPECT_EQ(CpuUsageDelta(CpuTimes{}, CpuTimes{1, UINT64_MAX, 1}), 0.0);
}

COMM_TEST(cpu_count_memory_and_cache)
{
    COMM_EXPECT_GE(comm::GetLogicalCpuCount(), 1U);
    comm::MemoryInfo memory = {};
    COMM_ASSERT_TRUE(comm::GetMemoryInfo(memory));
    COMM_EXPECT_GT(memory.total_bytes, 0U);
    COMM_EXPECT_LE(memory.available_bytes, memory.total_bytes);
    const uint32 line_size = comm::GetCacheLineSize();
    COMM_EXPECT_GE(line_size, 32U);
    COMM_EXPECT_EQ(line_size & (line_size - 1), 0U);
}

#if defined(COMM_OS_LINUX) || defined(COMM_OS_ANDROID)
COMM_TEST(proc_meminfo_fallback_and_available_zero)
{
    struct MemInfoCase
    {
        const char* field;
        uint64 expected_kib;
    };
    const MemInfoCase cases[] = {{"", 12}, {"MemAvailable: 0 kB\n", 0}, {"MemAvailable: 101 kB\n", 100}};
    for (const auto& entry : cases)
    {
        FILE* file = std::tmpfile();
        COMM_ASSERT_TRUE(file != nullptr);
        const int written = std::fputs("MemTotal: 100 kB\nMemFree: 3 kB\nBuffers: 4 kB\nCached: 5 kB\n", file);
        const int field_written = std::fputs(entry.field, file);
        std::rewind(file);
        comm::MemoryInfo memory = {};
        const bool parsed = comm::detail::ParseMemInfo(file, memory);
        const int closed = std::fclose(file);
        COMM_EXPECT_GE(written, 0);
        COMM_EXPECT_GE(field_written, 0);
        COMM_EXPECT_EQ(closed, 0);
        COMM_EXPECT_TRUE(parsed);
        COMM_EXPECT_EQ(memory.total_bytes, 100U * 1024);
        COMM_EXPECT_EQ(memory.available_bytes, entry.expected_kib * 1024);
    }
}
#endif

}

int main()
{
    return COMM_RUN_ALL_TESTS();
}
