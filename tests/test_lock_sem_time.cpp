#include "comm_lock.h"
#include "comm_semaphore.h"
#include "test_framework.h"

#include <atomic>
#include <thread>
#include <type_traits>
#include <vector>

namespace
{

struct FlagLock
{
    bool locked = false;

    void lock()
    {
        locked = true;
    }

    void unlock()
    {
        locked = false;
    }
};

COMM_TEST(mutex_and_guards)
{
    std::mutex native;
    FlagLock flag;
    comm::Mutex mutex;
    {
        LockGuard lock(native);
        ScopeGuard<FlagLock> flag_guard(flag);
        ScopeGuard<comm::Mutex> guard(mutex);
        COMM_EXPECT_TRUE(flag.locked);
        std::thread other([&]
        {
            if (mutex.TryLock())
            {
                flag.locked = false;
                mutex.Unlock();
            }
        }
        );
        other.join();
        COMM_EXPECT_TRUE(flag.locked);
    }
    COMM_EXPECT_FALSE(flag.locked);
    std::unique_lock<comm::Mutex> lock(mutex);
    COMM_EXPECT_EQ(&mutex.Native(), lock.mutex() ? &lock.mutex()->Native() : nullptr);

    comm::RecursiveMutex recursive;
    ScopeGuard<comm::RecursiveMutex> first(recursive);
    std::unique_lock<std::recursive_mutex> second(recursive.Native());
    if (COMM_EXPECT_TRUE(recursive.TryLock()))
    {
        recursive.Unlock();
    }
    static_assert(!std::is_copy_constructible<comm::Mutex>::value, "Mutex is not copyable");
    static_assert(!std::is_move_constructible<comm::RWLock>::value, "RWLock is not movable");
}

COMM_TEST(readers_and_writers)
{
    comm::RWLock lock;
    COMM_ASSERT_TRUE(lock.TryLockRead());
    COMM_EXPECT_FALSE(lock.TryLockWrite());
    std::atomic<bool> second_reader(false);
    std::thread reader([&]
    {
        if (lock.TryLockRead())
        {
            second_reader = true;
            lock.UnlockRead();
        }
    }
    );
    reader.join();
    COMM_EXPECT_TRUE(second_reader.load());
    lock.UnlockRead();
    COMM_ASSERT_TRUE(lock.TryLockWrite());
    COMM_EXPECT_FALSE(lock.TryLockRead());
    lock.UnlockWrite();

    unsigned value = 0;
    unsigned mirror = 0;
    std::atomic<bool> consistent(true);
    std::vector<std::thread> threads;
    for (unsigned i = 0; i < 6; ++i)
    {
        threads.emplace_back([&, i]
        {
            for (unsigned step = 0; step < 300; ++step)
            {
                if (i < 2)
                {
                    comm::WriteLockGuard guard(lock);
                    ++value;
                    mirror = value * 2;
                }
                else
                {
                    comm::ReadLockGuard guard(lock);
                    if (mirror != value * 2)
                    {
                        consistent = false;
                    }
                }
            }
        }
        );
    }
    for (auto& thread : threads)
    {
        thread.join();
    }
    COMM_EXPECT_TRUE(consistent.load());
    COMM_EXPECT_EQ(value, 600U);
}

COMM_TEST(queued_writer_precedes_later_reader)
{
    comm::RWLock lock;
    lock.LockRead();
    int value = 0;
    int seen = 0;
    bool writer_queued = false;
    std::thread writer([&]
    {
        comm::WriteLockGuard guard(lock);
        value = 1;
    }
    );
    std::thread reader([&]
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        do
        {
            if (!lock.TryLockRead())
            {
                writer_queued = true;
                break;
            }
            lock.UnlockRead();
            std::this_thread::yield();
        }
        while (std::chrono::steady_clock::now() < deadline);
    }
    );
    reader.join();
    std::thread later_reader([&]
    {
        comm::ReadLockGuard guard(lock);
        seen = value;
    }
    );
    lock.UnlockRead();
    writer.join();
    later_reader.join();
    COMM_EXPECT_TRUE(writer_queued);
    COMM_EXPECT_EQ(seen, 1);
}

COMM_TEST(condition_variable_deadline_and_notification)
{
    comm::Mutex mutex;
    comm::ConditionVariable cv;
    bool ready = false;
    const auto is_ready = [&]
    {
        return ready;
    }
    ;
    std::unique_lock<std::mutex> lock(mutex.Native());
    COMM_EXPECT_FALSE(cv.WaitFor(lock, 10, is_ready));
    std::thread notifier([&]
    {
        ScopeGuard<comm::Mutex> guard(mutex);
        cv.NotifyAll();
        ready = true;
        cv.NotifyOne();
    }
    );
    COMM_EXPECT_TRUE(cv.WaitFor(lock, 2000, is_ready));
    cv.Wait(lock, is_ready);
    lock.unlock();
    notifier.join();
}

COMM_TEST(event_auto_and_manual_reset)
{
    for (const bool manual_reset : {false, true})
    {
        comm::Event event(manual_reset, true);
        COMM_EXPECT_TRUE(event.WaitFor(0));
        COMM_EXPECT_EQ(event.WaitFor(0), manual_reset);
        event.Reset();
        COMM_EXPECT_FALSE(event.WaitFor(0));
        COMM_EXPECT_FALSE(event.WaitFor(10));

        comm::Event completed;
        std::atomic<unsigned> woke(0);
        std::thread first([&]
        {
            event.Wait();
            ++woke;
            completed.Set();
        }
        );
        std::thread second([&]
        {
            event.Wait();
            ++woke;
            completed.Set();
        }
        );
        event.Set();
        COMM_EXPECT_TRUE(completed.WaitFor(2000));
        if (!manual_reset)
        {
            COMM_EXPECT_FALSE(completed.WaitFor(20));
            COMM_EXPECT_EQ(woke.load(), 1U);
            event.Set();
        }
        first.join();
        second.join();
        COMM_EXPECT_EQ(woke.load(), 2U);
        event.Reset();
        COMM_EXPECT_FALSE(event.WaitFor(0));
    }
}

void Increment(int& calls)
{
    ++calls;
}

COMM_TEST(call_once_across_threads)
{
    comm::OnceFlag flag;
    int calls = 0;
    std::vector<std::thread> threads;
    for (unsigned i = 0; i < 8; ++i)
    {
        threads.emplace_back([&]
        {
            comm::CallOnce(flag, Increment, std::ref(calls));
        }
        );
    }
    for (auto& thread : threads)
    {
        thread.join();
    }
    COMM_EXPECT_EQ(calls, 1);
}

COMM_TEST(semaphore_counts_and_timeout)
{
    Semaphore sem(2);
    COMM_EXPECT_TRUE(sem.Wait(0));
    COMM_EXPECT_TRUE(sem.TryWait());
    COMM_EXPECT_FALSE(sem.TryWait());
    const auto start = std::chrono::steady_clock::now();
    COMM_EXPECT_FALSE(sem.Wait(40));
    const auto elapsed = std::chrono::steady_clock::now() - start;
    COMM_EXPECT_GE(elapsed, std::chrono::milliseconds(40));
    COMM_EXPECT_LT(elapsed, std::chrono::milliseconds(250));

    Semaphore bounded(3, 2);
    COMM_EXPECT_FALSE(bounded.Post());
    COMM_EXPECT_TRUE(bounded.Wait());
    COMM_EXPECT_TRUE(bounded.Post());
    COMM_EXPECT_FALSE(bounded.Post());
    COMM_EXPECT_TRUE(bounded.TryWait());
    COMM_EXPECT_TRUE(bounded.TryWait());
    COMM_EXPECT_FALSE(bounded.TryWait());

    Semaphore full(UINT32_MAX, 0);
    COMM_EXPECT_FALSE(full.Post());
    COMM_EXPECT_TRUE(full.TryWait());
    COMM_EXPECT_TRUE(full.Post());
    COMM_EXPECT_FALSE(full.Post());
}

COMM_TEST(semaphore_producers_and_consumers)
{
    Semaphore sem;
    std::atomic<unsigned> received(0);
    std::atomic<bool> posted(true);
    std::vector<std::thread> threads;
    for (unsigned i = 0; i < 3; ++i)
    {
        threads.emplace_back([&]
        {
            for (unsigned step = 0; step < 100 && sem.Wait(2000); ++step)
            {
                ++received;
            }
        }
        );
        threads.emplace_back([&]
        {
            for (unsigned step = 0; step < 100; ++step)
            {
                if (!sem.Post())
                {
                    posted = false;
                }
            }
        }
        );
    }
    for (auto& thread : threads)
    {
        thread.join();
    }
    COMM_EXPECT_TRUE(posted.load());
    COMM_EXPECT_EQ(received.load(), 300U);
    COMM_EXPECT_FALSE(sem.TryWait());
}

}

int main()
{
    return COMM_RUN_ALL_TESTS();
}
