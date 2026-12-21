#include "Misc.h"

#include <windows.h>
#include <sddl.h>
#include <cmath>
#include <cassert>
#include <string>


namespace pcam {


namespace {

std::string currentUserSid()
{
    std::string sid;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
    {
        return sid;
    }
    BYTE buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD length = 0;
    if (GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &length))
    {
        LPSTR text = nullptr;
        if (ConvertSidToStringSidA(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid, &text))
        {
            sid = text;
            LocalFree(text);
        }
    }
    CloseHandle(token);
    return sid;
}

SECURITY_ATTRIBUTES buildSecurity(const std::string& user, const char* sandbox_rights,
                                  bool low_may_modify)
{
    SECURITY_ATTRIBUTES a{};
    a.nLength = sizeof(a);
    a.bInheritHandle = FALSE;
    if (user.empty())
    {
        return a;
    }
    // AC = ALL APPLICATION PACKAGES, S-1-15-2-2 = ALL RESTRICTED APPLICATION PACKAGES.
    std::string sddl = "D:(A;;GA;;;" + user + ")(A;;GA;;;SY)" +
                       "(A;;" + sandbox_rights + ";;;AC)(A;;" + sandbox_rights + ";;;S-1-15-2-2)";
    // Without a label the object counts as medium integrity, so low-integrity processes of the
    // same user can read it but not write. The low label lifts that where writing is wanted.
    if (low_may_modify)
    {
        sddl += "S:(ML;;NW;;;LW)";
    }
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
            sddl.c_str(), SDDL_REVISION_1, &a.lpSecurityDescriptor, nullptr))
    {
        a.lpSecurityDescriptor = nullptr;
    }
    return a;
}

} // namespace


SECURITY_ATTRIBUTES* SharedObjectSecurity(SharedObject kind)
{
    static const std::string user = currentUserSid();
    static SECURITY_ATTRIBUTES frame = buildSecurity(user, "GR", false);
    static SECURITY_ATTRIBUTES receiver = buildSecurity(user, "GRGW", true);
    static SECURITY_ATTRIBUTES mutex = buildSecurity(user, "0x00100001", true);   // SYNCHRONIZE | MODIFY_STATE
    static SECURITY_ATTRIBUTES event = buildSecurity(user, "0x00100000", false);  // SYNCHRONIZE

    SECURITY_ATTRIBUTES* sa = kind == SharedObject::FrameMemory ? &frame
                            : kind == SharedObject::ReceiverMemory ? &receiver
                            : kind == SharedObject::Mutex ? &mutex
                            : &event;
    return sa->lpSecurityDescriptor ? sa : nullptr;
}


Timer::Timer()
{
    QueryPerformanceCounter((LARGE_INTEGER*)&m_clock);
    QueryPerformanceFrequency((LARGE_INTEGER*)&m_frequency);
}

float Timer::get()
{
    std::uint64_t now;
    QueryPerformanceCounter((LARGE_INTEGER*)&now);
    float elapsed = (float)((double)int64_t(now - m_clock) / (double)m_frequency);
    return elapsed;
}

void Timer::rewind(float delta)
{
    uint64_t delta_clock = (uint64_t)std::round(delta * (double)m_frequency);
    m_clock += delta_clock;
}

void Timer::reset()
{
    QueryPerformanceCounter((LARGE_INTEGER*)&m_clock);
}

void Timer::sleep(float seconds)
{
    if (seconds <= 0.0f)
    {
        return;
    }
    unsigned delay_msec = (unsigned)std::round(seconds * 1000.0f);
    if (delay_msec == 0)
    {
        delay_msec = 1;
    }
    HANDLE e = CreateEventA(nullptr, false, false, nullptr);
    if (e == nullptr)
    {
        // fallback to older API
        Sleep(delay_msec);
        return;
    }
    MMRESULT ret = timeSetEvent(
                    delay_msec,
                    1,
                    (LPTIMECALLBACK)e,
                    0,
                    TIME_ONESHOT | TIME_CALLBACK_EVENT_SET);
    if (ret == 0)
    {
        // fallback to older API
        CloseHandle(e);
        Sleep(delay_msec);
        return;
    }
    WaitForSingleObject(e, INFINITE);
    CloseHandle(e);
}


namespace {

std::shared_ptr<void> ownHandle(HANDLE handle)
{
    if (!handle)
    {
        return nullptr;
    }
    return std::shared_ptr<void>(handle, [](void* h) { CloseHandle(h); });
}

} // namespace

NamedMutex NamedMutex::create(const char* name)
{
    NamedMutex m;
    m.m_handle = ownHandle(CreateMutexExA(SharedObjectSecurity(SharedObject::Mutex), name, 0,
                                          SYNCHRONIZE | MUTEX_MODIFY_STATE));
    return m;
}

NamedMutex NamedMutex::open(const char* name)
{
    NamedMutex m;
    m.m_handle = ownHandle(OpenMutexA(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, name));
    return m;
}

bool NamedMutex::lock(unsigned timeout_ms)
{
    if (!m_handle)
    {
        return false;
    }
    const DWORD r = WaitForSingleObject(m_handle.get(), timeout_ms);
    return r == WAIT_OBJECT_0 || r == WAIT_ABANDONED;
}

void NamedMutex::unlock()
{
    bool ret = ReleaseMutex(m_handle.get());

    assert( ret == true && "Tried to release a mutex that is not locked" );
    (void)ret;
}

NamedEvent NamedEvent::create(const char* name)
{
    NamedEvent e;
    e.m_handle = ownHandle(CreateEventExA(SharedObjectSecurity(SharedObject::Event), name,
                                          CREATE_EVENT_MANUAL_RESET,
                                          SYNCHRONIZE | EVENT_MODIFY_STATE));
    return e;
}

NamedEvent NamedEvent::open(const char* name)
{
    NamedEvent e;
    e.m_handle = ownHandle(OpenEventA(SYNCHRONIZE, FALSE, name));
    return e;
}

void NamedEvent::set()
{
    if (m_handle) SetEvent(m_handle.get());
}

void NamedEvent::reset()
{
    if (m_handle) ResetEvent(m_handle.get());
}

bool NamedEvent::wait(unsigned timeout_ms) const
{
    return m_handle && WaitForSingleObject(m_handle.get(), timeout_ms) == WAIT_OBJECT_0;
}

SharedMemory
SharedMemory::create(const char* name, unsigned long size, SharedObject kind)
{
    SharedMemory m;
    m.m_handle.reset(
        CreateFileMappingA(INVALID_HANDLE_VALUE, SharedObjectSecurity(kind), PAGE_READWRITE, 0, size, name),
        closeHandle);
    if (m.m_handle)
    {
        // A previous sender may have left the mapping alive because a camera filter in another
        // process still holds it. Reuse it when it is large enough; the caller re-initialises it.
        const bool existed = GetLastError() == ERROR_ALREADY_EXISTS;
        m.m_address.reset(
            MapViewOfFile(m.m_handle.get(), FILE_MAP_WRITE, 0, 0, 0),
            unmap);
        if (m.m_address)
        {
            MEMORY_BASIC_INFORMATION meminfo;
            if (!existed)
            {
                m.m_size = size;
                return m;
            }
            if (0 < VirtualQuery(m.m_address.get(), &meminfo, sizeof(meminfo)))
            {
                if (meminfo.RegionSize >= size)
                {
                    m.m_size = (unsigned long)meminfo.RegionSize;
                    return m;
                }
                m.m_too_small = true;
            }
        }
    }
    m.release();
    return m;
}

SharedMemory
SharedMemory::openRead(const char* name)
{
    return openWith(name, FILE_MAP_READ);
}

SharedMemory
SharedMemory::openWrite(const char* name)
{
    return openWith(name, FILE_MAP_WRITE);
}

SharedMemory
SharedMemory::openWith(const char* name, unsigned long access)
{
    SharedMemory m;
    m.m_handle.reset(OpenFileMappingA(access, false, name), closeHandle);
    if (m.m_handle)
    {
        m.m_address.reset(MapViewOfFile(m.m_handle.get(), access, 0, 0, 0), unmap);
        if (m.m_address)
        {
            MEMORY_BASIC_INFORMATION meminfo;
            if (0 < VirtualQuery(m.m_address.get(), &meminfo, sizeof(meminfo)))
            {
                m.m_size = (unsigned long)meminfo.RegionSize;
                return m;
            }
        }
    }
    m.release();
    return m;
}

void
SharedMemory::release()
{
    m_size = 0;
    m_address.reset();
    m_handle.reset();
}

void
SharedMemory::closeHandle(void* ptr)
{
    if (ptr)
    {
        bool ret = CloseHandle(ptr);

        assert( ret == true && "CloseHandle() for a shared memory failed" );
        (void)ret;
    }
}

void
SharedMemory::unmap(void* ptr)
{
    if (ptr)
    {
        UnmapViewOfFile(ptr);
    }
}

} //namespace pcam
