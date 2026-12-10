#ifndef __COMM_LOCK_H__
#define __COMM_LOCK_H__
/**
* @details C++ RALL(Resource Acquisition Is Initialization)
* @details lock while class constructor，unluck while class destructor
* @details forbbiden copy and assign,Exception safety which avoid dead lock
* @details  chenhao
*/
template <typename T>
class ScopeGuard
{
public:
    ScopeGuard(T& mutex)
        : m_mutex(mutex)
    {
        m_mutex.lock();
    }

    ~ScopeGuard()
    {
        m_mutex.unlock();
    }

private:
    ScopeGuard(const ScopeGuard&);
    ScopeGuard& operator=(const ScopeGuard&);

private:
    T& m_mutex;
};

typedef ScopeGuard<std::mutex> LockGuard;

#endif