// Mutexes and condition variables that enter the kernel only to block or to
// wake a thread. Open C's take a kernel lock several times for every
// pthread_mutex_lock(). The image is linked with --wrap for these functions,
// and Open C itself never sees the objects.

#include <e32std.h>
#include <errno.h>
#include <pthread.h>
#include <time.h>

#include "thread_slots.h"

namespace {

// A mutex holds its owner's thread register, whose lowest bit is free.
constexpr uintptr_t hasWaiters = 1;

struct Waiter {
    Waiter* next;
    const void* address;
    uintptr_t* count; // Of the condition's waiters, or null.
    RSemaphore semaphore;
    volatile bool woken;
};

// The waiting threads, oldest first. Few threads ever wait at once.
Waiter* waiters;
Waiter** lastLink = &waiters;
uintptr_t queueLockState;
// Without its constructor, which could run after the first use.
alignas(RFastLock) char queueLockStorage[sizeof(RFastLock)];

RFastLock& queueLock() { return *reinterpret_cast<RFastLock*>(queueLockStorage); }

void check(TInt error)
{
    if (error != KErrNone)
        User::Panic(_L("BrowserMutex"), error);
}

class QueueLocker {
public:
    QueueLocker()
    {
        while (__atomic_load_n(&queueLockState, __ATOMIC_ACQUIRE) != 2) {
            uintptr_t uncreated = 0;
            if (__atomic_compare_exchange_n(&queueLockState, &uncreated, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                check(queueLock().CreateLocal());
                __atomic_store_n(&queueLockState, 2, __ATOMIC_RELEASE);
            } else
                User::After(1000);
        }
        queueLock().Wait();
    }
    ~QueueLocker() { queueLock().Signal(); }
};

class ThreadSemaphore {
public:
    ThreadSemaphore()
        : m_slot(symbianThreadOwnSlot())
    {
        if (m_slot && m_slot->semaphore) {
            m_semaphore.SetHandle(m_slot->semaphore);
            return;
        }
        // Kept for the slot's next thread.
        check(m_semaphore.CreateLocal(0));
        if (m_slot)
            m_slot->semaphore = m_semaphore.Handle();
    }
    ~ThreadSemaphore()
    {
        if (!m_slot)
            m_semaphore.Close();
    }
    RSemaphore get() const { return m_semaphore; }

private:
    SymbianThreadSlot* m_slot;
    RSemaphore m_semaphore;
};

void enqueue(Waiter& waiter)
{
    waiter.next = nullptr;
    waiter.woken = false;
    *lastLink = &waiter;
    lastLink = &waiter.next;
    if (waiter.count)
        __atomic_add_fetch(waiter.count, 1, __ATOMIC_SEQ_CST);
}

void unlink(Waiter** link)
{
    Waiter* waiter = *link;
    *link = waiter->next;
    if (lastLink == &waiter->next)
        lastLink = link;
    if (waiter->count)
        __atomic_sub_fetch(waiter->count, 1, __ATOMIC_RELAXED);
}

// Always takes the waker's signal, so that none is left over. A killed thread
// can have left one for the semaphore's next owner.
void waitUntilWoken(Waiter& waiter)
{
    do
        waiter.semaphore.Wait();
    while (!__atomic_load_n(&waiter.woken, __ATOMIC_ACQUIRE));
}

void wake(Waiter* waiter)
{
    RSemaphore semaphore = waiter->semaphore;
    __atomic_store_n(&waiter->woken, true, __ATOMIC_RELEASE);
    semaphore.Signal();
}

void wakeWaiters(const void* address, bool all)
{
    QueueLocker locker;
    for (Waiter** link = &waiters; *link;) {
        Waiter* waiter = *link;
        if (waiter->address != address) {
            link = &waiter->next;
            continue;
        }
        unlink(link);
        wake(waiter);
        if (!all)
            return;
    }
}

uintptr_t* word(pthread_mutex_t* mutex) { return reinterpret_cast<uintptr_t*>(&mutex->iPtr); }

bool tryLock(uintptr_t* state, uintptr_t value)
{
    uintptr_t unlocked = 0;
    return __atomic_compare_exchange_n(state, &unlocked, value, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

__attribute__((noinline)) int lockSlow(pthread_mutex_t* mutex, uintptr_t self)
{
    uintptr_t* state = word(mutex);
    if ((__atomic_load_n(state, __ATOMIC_RELAXED) & ~hasWaiters) == self) {
        if (mutex->iState != _ENeedsRecursiveInit)
            return EDEADLK;
        ++mutex->iReentry;
        return 0;
    }
    ThreadSemaphore semaphore;
    // Having waited, this thread cannot know whether others still do.
    while (!tryLock(state, self | hasWaiters)) {
        Waiter waiter;
        waiter.address = mutex;
        waiter.count = nullptr;
        waiter.semaphore = semaphore.get();
        {
            QueueLocker locker;
            uintptr_t owner = __atomic_load_n(state, __ATOMIC_RELAXED);
            if (!owner)
                continue;
            if (!(owner & hasWaiters) && !__atomic_compare_exchange_n(state, &owner, owner | hasWaiters, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
                continue;
            enqueue(waiter);
        }
        waitUntilWoken(waiter);
    }
    return 0;
}

// pthread_cond_t's iQueue.iHead counts the waiting threads.
uintptr_t* waiterCount(pthread_cond_t* condition) { return reinterpret_cast<uintptr_t*>(&condition->iQueue.iHead); }

bool waitWithTimeout(Waiter& waiter, const timespec& deadline)
{
    for (;;) {
        timespec now;
        clock_gettime(CLOCK_REALTIME, &now);
        TInt64 left = (static_cast<TInt64>(deadline.tv_sec) - now.tv_sec) * 1000000 + (deadline.tv_nsec - now.tv_nsec) / 1000;
        if (left <= 0) {
            {
                QueueLocker locker;
                for (Waiter** link = &waiters; *link; link = &(*link)->next) {
                    if (*link == &waiter) {
                        unlink(link);
                        return false;
                    }
                }
            }
            waitUntilWoken(waiter);
            return true;
        }
        TInt result = waiter.semaphore.Wait(left > 1000000000 ? 1000000000 : static_cast<TInt>(left));
        if (result == KErrNone && __atomic_load_n(&waiter.woken, __ATOMIC_ACQUIRE))
            return true;
    }
}

int waitForCondition(pthread_cond_t* condition, pthread_mutex_t* mutex, const timespec* deadline)
{
    ThreadSemaphore semaphore;
    Waiter waiter;
    waiter.address = condition;
    waiter.count = waiterCount(condition);
    waiter.semaphore = semaphore.get();
    {
        QueueLocker locker;
        enqueue(waiter);
    }
    pthread_mutex_unlock(mutex);
    bool woken = true;
    if (deadline)
        woken = waitWithTimeout(waiter, *deadline);
    else
        waitUntilWoken(waiter);
    pthread_mutex_lock(mutex);
    return woken ? 0 : ETIMEDOUT;
}

} // namespace

extern "C" {

int __wrap_pthread_mutex_init(pthread_mutex_t* mutex, const pthread_mutexattr_t* attributes)
{
    mutex->iState = attributes && attributes->iMutexType == PTHREAD_MUTEX_RECURSIVE ? _ENeedsRecursiveInit : _ENeedsNormalInit;
    mutex->iPtr = nullptr;
    mutex->iReentry = 0;
    return 0;
}

int __wrap_pthread_mutex_destroy(pthread_mutex_t* mutex)
{
    return mutex->iPtr ? EBUSY : 0;
}

int __wrap_pthread_mutex_lock(pthread_mutex_t* mutex)
{
    const uintptr_t self = symbianThreadRegister();
    if (__builtin_expect(tryLock(word(mutex), self), 1))
        return 0;
    return lockSlow(mutex, self);
}

int __wrap_pthread_mutex_trylock(pthread_mutex_t* mutex)
{
    const uintptr_t self = symbianThreadRegister();
    if (tryLock(word(mutex), self))
        return 0;
    if (mutex->iState != _ENeedsRecursiveInit || (__atomic_load_n(word(mutex), __ATOMIC_RELAXED) & ~hasWaiters) != self)
        return EBUSY;
    ++mutex->iReentry;
    return 0;
}

int __wrap_pthread_mutex_unlock(pthread_mutex_t* mutex)
{
    uintptr_t* state = word(mutex);
    if ((__atomic_load_n(state, __ATOMIC_RELAXED) & ~hasWaiters) != symbianThreadRegister())
        return EPERM;
    if (mutex->iReentry) {
        --mutex->iReentry;
        return 0;
    }
    if (__builtin_expect(__atomic_exchange_n(state, 0, __ATOMIC_RELEASE) & hasWaiters, 0))
        wakeWaiters(mutex, false);
    return 0;
}

int __wrap_pthread_cond_init(pthread_cond_t* condition, const pthread_condattr_t*)
{
    condition->iState = _ENeedsNormalInit;
    condition->iQueue.iHead = nullptr;
    return 0;
}

int __wrap_pthread_cond_destroy(pthread_cond_t*)
{
    return 0;
}

int __wrap_pthread_cond_wait(pthread_cond_t* condition, pthread_mutex_t* mutex)
{
    return waitForCondition(condition, mutex, nullptr);
}

int __wrap_pthread_cond_timedwait(pthread_cond_t* condition, pthread_mutex_t* mutex, const timespec* deadline)
{
    return waitForCondition(condition, mutex, deadline);
}

int __wrap_pthread_cond_signal(pthread_cond_t* condition)
{
    if (__atomic_load_n(waiterCount(condition), __ATOMIC_SEQ_CST))
        wakeWaiters(condition, false);
    return 0;
}

int __wrap_pthread_cond_broadcast(pthread_cond_t* condition)
{
    if (__atomic_load_n(waiterCount(condition), __ATOMIC_SEQ_CST))
        wakeWaiters(condition, true);
    return 0;
}

}
