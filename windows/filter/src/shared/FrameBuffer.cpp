#include "FrameBuffer.h"

#include <windows.h>
#include <cstring>


namespace pcam {


const char NamedMutexName[] = "PhoneCam/NamedMutex";
const char SharedMemoryName[] = "PhoneCam/SharedMemory";
const char ReceiverMemoryName[] = "PhoneCam/ReceiverMemory";
const char* const FrameEventNames[2] = {"PhoneCam/Frame0", "PhoneCam/Frame1"};

/// The longest a video app's streaming thread (or our sender) waits for the lock.
constexpr unsigned kLockTimeoutMs = 100;


struct FrameBuffer::Header
{
    uint32_t    m_image_offset;
    uint16_t    m_width;
    uint16_t    m_height;
    float       m_framerate;
    uint8_t     m_is_active;
    uint8_t     m_reserved0;
    uint8_t     m_watchdog_sender_heartbeat;
    uint8_t     m_reserved1;
    uint64_t    m_frame_counter;
    uint32_t    m_owner_pid;
    uint32_t    m_reserved2;
};

struct FrameBuffer::ReceiverHeader
{
    uint8_t     m_watchdog_receiver_heartbeat;
};

struct FrameBuffer::Format
{
    uint32_t    offset;
    int         width;
    int         height;
    float       framerate;
    std::size_t bytes;
};


FrameBuffer FrameBuffer::create(
                        int             width,
                        int             height,
                        float           framerate,
                        CreateError*    error)
{
    CreateError unused;
    CreateError& err = error ? *error : unused;
    err = CreateError::BadArguments;

    FrameBuffer fb;
    if (!checkDimensions(width, height) || !(framerate >= 0.0f))
    {
        return fb;
    }
    err = CreateError::System;
    fb.m_mutex = NamedMutex::create(NamedMutexName);
    if (!fb.m_mutex)
    {
        return fb;
    }

    const auto shmem_size = (uint32_t)(sizeof(Header) + (std::size_t)3 * width * height);
    auto shmem = SharedMemory::create(SharedMemoryName, shmem_size, SharedObject::FrameMemory);
    auto receiver = SharedMemory::create(ReceiverMemoryName, sizeof(ReceiverHeader),
                                         SharedObject::ReceiverMemory);
    if (!shmem)
    {
        if (shmem.tooSmall()) err = CreateError::MappingTooSmall;
        return fb;
    }
    if (!receiver)
    {
        return fb;
    }
    Header* frame = static_cast<Header*>(shmem.get());

    // Another sender that is alive keeps the camera: watch its heartbeat before taking over.
    uint8_t heartbeat = 0;
    bool was_active = false;
    {
        MutexLock lock(fb.m_mutex, 1000);
        if (!lock) return fb;
        was_active = frame->m_is_active != 0;
        heartbeat = frame->m_watchdog_sender_heartbeat;
    }
    if (was_active)
    {
        Timer timer;
        while (timer.get() < WATCHDOG_TIMEOUT)
        {
            Timer::sleep(WATCHDOG_MONITOR_INTERVAL);
            if (frame->m_watchdog_sender_heartbeat != heartbeat)
            {
                err = CreateError::AlreadyRunning;
                return fb;
            }
        }
    }

    for (int i = 0; i < 2; i++)
    {
        fb.m_frame_event[i] = NamedEvent::create(FrameEventNames[i]);
    }
    {
        MutexLock lock(fb.m_mutex, 1000);
        if (!lock) return fb;
        // Someone else may have taken over while we were not holding the lock.
        if (frame->m_is_active && frame->m_watchdog_sender_heartbeat != heartbeat)
        {
            err = CreateError::AlreadyRunning;
            return fb;
        }
        frame->m_image_offset = sizeof(Header);
        frame->m_width = (uint16_t)width;
        frame->m_height = (uint16_t)height;
        frame->m_framerate = framerate;
        frame->m_reserved0 = 0;
        frame->m_reserved1 = 0;
        frame->m_reserved2 = 0;
        frame->m_frame_counter = 0;
        frame->m_owner_pid = GetCurrentProcessId();
        frame->m_watchdog_sender_heartbeat = (uint8_t)(heartbeat + 1);
        frame->m_is_active = 1;
        for (auto& e : fb.m_frame_event) e.reset();
    }

    fb.m_shmem = shmem;
    fb.m_receiver_shmem = receiver;
    fb.m_sender = true;
    fb.m_width = (uint16_t)width;
    fb.m_height = (uint16_t)height;

    const DWORD pid = GetCurrentProcessId();
    fb.m_sender_watchdog = Watchdog::createHeartbeat(
        WATCHDOG_HEARTBEAT_INTERVAL,
        [shmem, frame, pid]()
        {
            if (frame->m_owner_pid == pid) frame->m_watchdog_sender_heartbeat += 1;
        });
    const auto* watcher = static_cast<const ReceiverHeader*>(receiver.get());
    fb.m_receiver_watchdog = Watchdog::createMonitor(
        WATCHDOG_MONITOR_INTERVAL,
        WATCHDOG_TIMEOUT,
        [receiver, watcher]()
        {
            return watcher->m_watchdog_receiver_heartbeat;
        });
    err = CreateError::None;
    return fb;
}

FrameBuffer FrameBuffer::open()
{
    FrameBuffer fb;

    auto shmem = SharedMemory::openRead(SharedMemoryName);
    if (!shmem || shmem.size() < sizeof(Header))
    {
        return fb;
    }
    fb.m_mutex = NamedMutex::open(NamedMutexName);
    if (!fb.m_mutex)
    {
        return fb;
    }
    fb.m_shmem = shmem;
    {
        MutexLock lock(fb.m_mutex, kLockTimeoutMs);
        Format format;
        if (!lock || !fb.checkedFormat(&format))
        {
            fb.m_shmem = {};
            return fb;
        }
    }
    for (int i = 0; i < 2; i++)
    {
        fb.m_frame_event[i] = NamedEvent::open(FrameEventNames[i]);
    }

    const Header* frame = static_cast<const Header*>(shmem.get());
    fb.m_sender_watchdog = Watchdog::createMonitor(
        WATCHDOG_MONITOR_INTERVAL,
        WATCHDOG_TIMEOUT,
        [shmem, frame]()
        {
            return frame->m_watchdog_sender_heartbeat;
        });
    auto receiver = SharedMemory::openWrite(ReceiverMemoryName);
    if (receiver && receiver.size() >= sizeof(ReceiverHeader))
    {
        fb.m_receiver_shmem = receiver;
        auto* watcher = static_cast<ReceiverHeader*>(receiver.get());
        watcher->m_watchdog_receiver_heartbeat += 1;
        fb.m_receiver_watchdog = Watchdog::createHeartbeat(
            WATCHDOG_HEARTBEAT_INTERVAL,
            [receiver, watcher]()
            {
                watcher->m_watchdog_receiver_heartbeat += 1;
            });
    }
    return fb;
}

bool FrameBuffer::peekFormat(int* out_width, int* out_height, float* out_framerate)
{
    FrameBuffer fb;
    fb.m_shmem = SharedMemory::openRead(SharedMemoryName);
    if (!fb.m_shmem || fb.m_shmem.size() < sizeof(Header))
    {
        return false;
    }
    fb.m_mutex = NamedMutex::open(NamedMutexName);
    MutexLock lock(fb.m_mutex, kLockTimeoutMs);
    Format format;
    if (!lock || !fb.header()->m_is_active || !fb.checkedFormat(&format))
    {
        return false;
    }
    *out_width = format.width;
    *out_height = format.height;
    *out_framerate = format.framerate;
    return true;
}

FrameBuffer&
FrameBuffer::operator =(const FrameBuffer& fb)
{
    // The watchdog threads first: they use the mappings.
    m_receiver_watchdog = {};
    m_sender_watchdog = {};
    m_mutex = fb.m_mutex;
    m_shmem = fb.m_shmem;
    m_receiver_shmem = fb.m_receiver_shmem;
    m_frame_event[0] = fb.m_frame_event[0];
    m_frame_event[1] = fb.m_frame_event[1];
    m_width = fb.m_width;
    m_height = fb.m_height;
    m_sender = fb.m_sender;
    m_sender_watchdog = fb.m_sender_watchdog;
    m_receiver_watchdog = fb.m_receiver_watchdog;
    return *this;
}

void* FrameBuffer::handle() const
{
    return const_cast<void*>(m_shmem.get());
}

bool FrameBuffer::checkedFormat(Format* out) const
{
    if (!m_shmem || m_shmem.size() < sizeof(Header)) return false;
    Header h;
    std::memcpy(&h, m_shmem.get(), sizeof(h));   // one read: check and use the same values
    if (!checkDimensions(h.m_width, h.m_height) || !(h.m_framerate >= 0.0f)) return false;
    const std::size_t bytes = (std::size_t)3 * h.m_width * h.m_height;
    if (h.m_image_offset < sizeof(Header) || h.m_image_offset > m_shmem.size() ||
        m_shmem.size() - h.m_image_offset < bytes)
    {
        return false;
    }
    *out = Format{h.m_image_offset, h.m_width, h.m_height, h.m_framerate, bytes};
    return true;
}

bool FrameBuffer::format(int* out_width, int* out_height)
{
    MutexLock lock(m_mutex, kLockTimeoutMs);
    Format f;
    if (!lock || !checkedFormat(&f)) return false;
    *out_width = f.width;
    *out_height = f.height;
    return true;
}

uint64_t FrameBuffer::frameCounter() const
{
    MutexLock lock(m_mutex, kLockTimeoutMs);
    return lock && m_shmem ? header()->m_frame_counter : 0;
}

bool FrameBuffer::active() const
{
    // A single byte; no lock needed, so a stuck lock never looks like a closed camera.
    return m_shmem && header()->m_is_active;
}

bool FrameBuffer::connected() const
{
    return m_shmem && m_receiver_watchdog.alive();
}

void FrameBuffer::deactivate()
{
    if (!m_shmem || !m_sender) return;
    {
        MutexLock lock(m_mutex, kLockTimeoutMs);
        if (header()->m_owner_pid != GetCurrentProcessId()) return;
        header()->m_is_active = 0;
    }
    for (auto& e : m_frame_event) e.set();   // wake waiting receivers
}

void FrameBuffer::write(const void* image_bits)
{
    if (!m_shmem || !m_sender) return;
    MutexLock lock(m_mutex, kLockTimeoutMs);
    if (!lock) return;                       // skip this frame
    auto frame = header();
    if (frame->m_owner_pid != GetCurrentProcessId()) return;
    std::memcpy(
            static_cast<uint8_t*>(m_shmem.get()) + sizeof(Header),
            image_bits,
            (std::size_t)3 * m_width * m_height);
    const uint64_t n = frame->m_frame_counter + 1;
    frame->m_frame_counter = n;
    m_frame_event[(n + 1) & 1].reset();
    m_frame_event[n & 1].set();
}

bool FrameBuffer::snapshot(std::uint8_t* dst, std::size_t capacity, int* out_width, int* out_height,
                           uint64_t* out_frame_counter)
{
    MutexLock lock(m_mutex, kLockTimeoutMs);
    Format f;
    if (!lock || !checkedFormat(&f) || f.bytes > capacity) return false;
    std::memcpy(dst, static_cast<const uint8_t*>(m_shmem.get()) + f.offset, f.bytes);
    *out_width = f.width;
    *out_height = f.height;
    *out_frame_counter = header()->m_frame_counter;
    return true;
}

void FrameBuffer::waitForFrame(uint64_t frame_counter, unsigned timeout_ms)
{
    const NamedEvent& event = m_frame_event[(frame_counter + 1) & 1];
    if (!event)
    {
        Sleep(timeout_ms < 5 ? timeout_ms : 5);
        return;
    }
    if (frameCounter() > frame_counter) return;
    if (event.wait(timeout_ms) && frameCounter() <= frame_counter)
    {
        Sleep(1);    // signalled without a new frame (closing sender): never spin
    }
}

void FrameBuffer::release()
{
    m_receiver_watchdog.stop();
    m_sender_watchdog.stop();
    *this = FrameBuffer{};
}

FrameBuffer::Header* FrameBuffer::header()
{
    return static_cast<Header*>(m_shmem.get());
}

const FrameBuffer::Header* FrameBuffer::header() const
{
    return static_cast<const Header*>(m_shmem.get());
}

bool FrameBuffer::checkDimensions(
                        int width,
                        int height)
{
    // Sizes which are not multiple of four tend to cause problems in the subsequent
    // processes such as color conversion or compression in video applications.
    return width >= kMinDim && width <= kMaxDim && width % 4 == 0 &&
           height >= kMinDim && height <= kMaxDim && height % 4 == 0;
}


} //namespace pcam
