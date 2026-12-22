#pragma once

#include <windows.h>

#include <memory>
#include <cstdint>


namespace pcam {


/// Which shared object a security descriptor is for. The current user and SYSTEM always get full
/// access; the entries say what sandboxed programs (app containers, low integrity) may do on top.
enum class SharedObject
{
    FrameMemory,        ///< read only: a sandboxed process must not be able to change the frames
    ReceiverMemory,     ///< read and write: the filter's "I am watching" heartbeat
    Mutex,              ///< wait and release
    Event,              ///< wait only
};

/// Returns nullptr if the descriptor could not be built (default security is then used).
SECURITY_ATTRIBUTES* SharedObjectSecurity(SharedObject kind);


/// Time Measurement and Sleep
class Timer
{
 public:
    Timer();

    float   get();
    void    rewind(float delta);
    void    reset();

    static void     sleep(float seconds);

 private:
    std::uint64_t   m_clock;
    std::uint64_t   m_frequency;
};


/// Inter-process Mutex. Waits are always bounded: another process may hang while holding it.
class NamedMutex
{
 public:
    NamedMutex() {}
    static NamedMutex create(const char* name);     ///< sender
    static NamedMutex open(const char* name);       ///< receiver: never creates

    explicit operator bool() const { return m_handle != nullptr; }

    bool        lock(unsigned timeout_ms);          ///< false: not acquired
    void        unlock();

 private:
    std::shared_ptr<void>   m_handle;
};


/// Holds a NamedMutex for a scope; test it before touching the protected data.
class MutexLock
{
 public:
    MutexLock(NamedMutex& mutex, unsigned timeout_ms) :
        m_mutex(mutex), m_locked(mutex.lock(timeout_ms)) {}
    ~MutexLock() { if (m_locked) m_mutex.unlock(); }
    MutexLock(const MutexLock&) = delete;
    MutexLock& operator=(const MutexLock&) = delete;

    explicit operator bool() const { return m_locked; }

 private:
    NamedMutex&     m_mutex;
    bool            m_locked;
};


/// Inter-process manual-reset event.
class NamedEvent
{
 public:
    NamedEvent() {}
    static NamedEvent create(const char* name);     ///< sender
    static NamedEvent open(const char* name);       ///< receiver: may only wait

    explicit operator bool() const { return m_handle != nullptr; }

    void        set();
    void        reset();
    bool        wait(unsigned timeout_ms) const;    ///< true: signalled

 private:
    std::shared_ptr<void>   m_handle;
};


/// Inter-process Shared Memory
class SharedMemory
{
 public:
    SharedMemory() {}
    /// Creates, or reuses an existing mapping when it is large enough (see tooSmall()).
    static SharedMemory create(const char* name, unsigned long size, SharedObject kind);
    static SharedMemory openRead(const char* name);
    static SharedMemory openWrite(const char* name);
    /// True after create() failed because an older, smaller mapping is still held by someone.
    bool            tooSmall() const { return m_too_small; }

    explicit operator bool() const { return get() != nullptr; }

    unsigned long   size() const { return m_size; }
    void*           get() { return m_address.get(); }
    const void*     get() const { return m_address.get(); }

 private:
    std::shared_ptr<void>   m_handle;
    std::shared_ptr<void>   m_address;
    unsigned long           m_size = 0;
    bool                    m_too_small = false;

    static SharedMemory openWith(const char* name, unsigned long access);
    void    release();

    static void closeHandle(void*);
    static void unmap(void* ptr);
};


} //namespace pcam
