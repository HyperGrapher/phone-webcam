#pragma once

#include <cstddef>
#include <cstdint>
#include "Misc.h"
#include "Watchdog.h"


namespace pcam {


using std::uint64_t;
using std::uint32_t;
using std::uint16_t;


/// Shared frame buffer between processes (sender and receiver)
class FrameBuffer
{
 public:
    static FrameBuffer create(
                        int             width,
                        int             height,
                        float           framerate = 0.0f);
    static FrameBuffer open();
    /// Reads the sender's format without registering as a receiver. False if no sender exists.
    static bool     peekFormat(int* out_width, int* out_height, float* out_framerate);

    FrameBuffer& operator =(const FrameBuffer&);
    explicit operator bool() const { return handle() != nullptr; }

    void*           handle() const;
    int             width() const;
    int             height() const;
    float           framerate() const;
    uint64_t        frameCounter() const;
    bool            active() const;
    bool            connected() const;
    /// Receiver side: false once the sender's heartbeat has stopped (crashed or closed).
    bool            senderAlive() const { return m_sender_watchdog.alive(); }

    void            deactivate();
    void            write(const void* image_bits);
    /// Copies the current top-down BGR24 image (3*w*h bytes) if it fits in `capacity`.
    bool            snapshot(std::uint8_t* dst, std::size_t capacity, int* out_width,
                             int* out_height, uint64_t* out_frame_counter);
    void            transferToDIB(void* image_bits, uint64_t* out_frame_counter);
    bool            waitForNewFrame(uint64_t frame_counter, float time_out = 0.5f);

    void            release();

    static constexpr float WATCHDOG_HEARTBEAT_INTERVAL = 0.02f;
    static constexpr float WATCHDOG_MONITOR_INTERVAL = 0.02f;
    static constexpr float WATCHDOG_TIMEOUT = 0.5f;

 private:
    struct Header;

    mutable NamedMutex      m_mutex;
    SharedMemory            m_shmem;
    Watchdog                m_sender_watchdog;
    Watchdog                m_receiver_watchdog;

    explicit FrameBuffer(const char* mutex_name) : m_mutex(mutex_name) {}

    Header*         header();
    const Header*   header() const;

    static bool     checkDimensions(
                        int width,
                        int height);
    static uint32_t calcMemorySize(
                        uint16_t width,
                        uint16_t height);
};


} //namespace pcam
