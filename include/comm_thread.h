
/*! 
	\file comm_thread.h
	\brief comm Thread Manager.

	Details.
*/

#ifndef __COMM_THREAD_H__
#define __COMM_THREAD_H__

#include "comm_types.h"

#if defined(OS_WINDOWS)
    #include <process.h>
    typedef HANDLE COMM_THREAD_HANDLE;
    #define COMM_INVALID_THREAD (COMM_THREAD_HANDLE)(NULL)
#elif defined(OS_POSIX)
    #include <pthread.h>
    #include <sched.h>
    #include <unistd.h>
    typedef pthread_t COMM_THREAD_HANDLE;
    #define COMM_INVALID_THREAD (COMM_THREAD_HANDLE)(-1)
#endif

typedef void* (CALLBACK *COMM_THREAD_START_ROUTINE)(void*);

class Thread
{
public:
    static COMM_THREAD_HANDLE Create(COMM_THREAD_START_ROUTINE StartAddress, void* Params, uint32 StackSize = 0,
                                    bool IsSuspend = false, int32 Priority = 0, int32 SchedPolicy = 0)
    {
#if defined(OS_WINDOWS)
        uint32 threadId;
        uint32 initFlags = 0;
        if (IsSuspend) {
            initFlags = CREATE_SUSPENDED;
        }
        
        // _beginthreadex is safer than CreateThread for C++ runtime
        COMM_THREAD_HANDLE handle = (COMM_THREAD_HANDLE)_beginthreadex(NULL, StackSize, 
            (unsigned (__stdcall *)(void *))StartAddress, Params, initFlags, (unsigned*)&threadId);
            
        if (handle == 0) return COMM_INVALID_THREAD;
        
        if (Priority != 0) {
            SetPriority(handle, Priority);
        }
        return handle;
#elif defined(OS_POSIX)
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        
        if (StackSize > 0) {
            pthread_attr_setstacksize(&attr, StackSize);
        }
        
        if (SchedPolicy != 0) {
            pthread_attr_setschedpolicy(&attr, SchedPolicy);
        }
        
        if (Priority != 0) {
            struct sched_param param;
            param.sched_priority = Priority;
            pthread_attr_setschedparam(&attr, &param);
        }

        COMM_THREAD_HANDLE handle;
        int ret = pthread_create(&handle, &attr, StartAddress, Params);
        pthread_attr_destroy(&attr);
        
        if (ret != 0) return COMM_INVALID_THREAD;
        return handle;
#else
        return COMM_INVALID_THREAD;
#endif
    }

    static bool CreateDetached(COMM_THREAD_START_ROUTINE StartAddress, void* Params, uint32 StackSize = 0)
    {
#if defined(OS_WINDOWS)
        COMM_THREAD_HANDLE handle = Create(StartAddress, Params, StackSize);
        if (handle != COMM_INVALID_THREAD) {
            CloseHandle(handle);
            return true;
        }
        return false;
#elif defined(OS_POSIX)
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        
        if (StackSize > 0) {
            pthread_attr_setstacksize(&attr, StackSize);
        }

        pthread_t handle;
        int ret = pthread_create(&handle, &attr, StartAddress, Params);
        pthread_attr_destroy(&attr);
        return (ret == 0);
#else
        return false;
#endif
    }

    static int32 Wait(COMM_THREAD_HANDLE ThreadHandle)
    {
#if defined(OS_WINDOWS)
        if (WaitForSingleObject(ThreadHandle, INFINITE) == WAIT_OBJECT_0) {
            CloseHandle(ThreadHandle);
            return RET_OK;
        }
        return RET_ERROR;
#elif defined(OS_POSIX)
        if (pthread_join(ThreadHandle, NULL) == 0) {
            return RET_OK;
        }
        return RET_ERROR;
#else
        return RET_ERROR;
#endif
    }

    static int32 Suspend(COMM_THREAD_HANDLE ThreadHandle)
    {
#if defined(OS_WINDOWS)
        if (SuspendThread(ThreadHandle) != (DWORD)-1) {
            return RET_OK;
        }
        return RET_ERROR;
#elif defined(OS_POSIX)
        // POSIX threads do not support suspend/resume directly in a portable way.
        // Usually handled with condition variables or signals.
        return RET_ERROR; 
#else
        return RET_ERROR;
#endif
    }

    static int32 Resume(COMM_THREAD_HANDLE ThreadHandle)
    {
#if defined(OS_WINDOWS)
        if (ResumeThread(ThreadHandle) != (DWORD)-1) {
            return RET_OK;
        }
        return RET_ERROR;
#elif defined(OS_POSIX)
        return RET_ERROR;
#else
        return RET_ERROR;
#endif
    }

    static int32 SetPriority(COMM_THREAD_HANDLE ThreadHandle, int32 Priority)
    {
#if defined(OS_WINDOWS)
        if (SetThreadPriority(ThreadHandle, Priority)) {
            return RET_OK;
        }
        return RET_ERROR;
#elif defined(OS_POSIX)
        // Setting priority on existing thread requires privileges and policy knowledge
        return RET_ERROR; // Simplified for now
#else
        return RET_ERROR;
#endif
    }

    static int32 SetSchedPolicy(COMM_THREAD_HANDLE ThreadHandle, int32 SchedPolicy)
    {
#if defined(OS_WINDOWS)
        return RET_ERROR; // Not directly mapped
#elif defined(OS_POSIX)
        struct sched_param param;
        int policy;
        if (pthread_getschedparam(ThreadHandle, &policy, &param) == 0) {
            if (pthread_setschedparam(ThreadHandle, SchedPolicy, &param) == 0) {
                return RET_OK;
            }
        }
        return RET_ERROR;
#else
        return RET_ERROR;
#endif
    }

    static int32 Exit()
    {
#if defined(OS_WINDOWS)
        _endthreadex(0);
        return RET_OK;
#elif defined(OS_POSIX)
        pthread_exit(NULL);
        return RET_OK;
#else
        return RET_ERROR;
#endif
    }

    static COMM_THREAD_HANDLE GetSelfId()
    {
#if defined(OS_WINDOWS)
        // GetCurrentThread returns a pseudo-handle, need DuplicateHandle for real handle if needed across threads
        // But typically ID is used for comparison. For Windows handle is void*, ID is DWORD.
        // HPR implementation returns handle-like object.
        return GetCurrentThread(); 
#elif defined(OS_POSIX)
        return pthread_self();
#else
        return COMM_INVALID_THREAD;
#endif
    }
};

// Thread Local Storage (Simple wrapper)
#define COMM_INVALID_TLS (0xFFFFFFFF)

class ThreadTls
{
public:
    static uint32 Create()
    {
#if defined(OS_WINDOWS)
        return TlsAlloc();
#elif defined(OS_POSIX)
        pthread_key_t key;
        if (pthread_key_create(&key, NULL) == 0) {
            return (uint32)key;
        }
        return COMM_INVALID_TLS;
#endif
    }

    static int32 SetValue(uint32 hTls, void* pVal)
    {
#if defined(OS_WINDOWS)
        return TlsSetValue(hTls, pVal) ? RET_OK : RET_ERROR;
#elif defined(OS_POSIX)
        return pthread_setspecific((pthread_key_t)hTls, pVal) == 0 ? RET_OK : RET_ERROR;
#endif
    }

    static void* GetValue(uint32 hTls)
    {
#if defined(OS_WINDOWS)
        return TlsGetValue(hTls);
#elif defined(OS_POSIX)
        return pthread_getspecific((pthread_key_t)hTls);
#endif
    }

    static int32 Destroy(uint32 hTls)
    {
#if defined(OS_WINDOWS)
        return TlsFree(hTls) ? RET_OK : RET_ERROR;
#elif defined(OS_POSIX)
        return pthread_key_delete((pthread_key_t)hTls) == 0 ? RET_OK : RET_ERROR;
#endif
    }
};

#endif
