#pragma once

#include <cstddef>
#include <cstdint>
#include "Misc.h"
#include "Watchdog.h"


namespace pcam {


using std::uint64_t;
using std::uint32_t;
using std::uint16_t;


/// Limits of a camera picture. Both ends enforce them.
constexpr int kMinDim = 16;
constexpr int kMaxDim = 4096;


/// Why the sender could not create the frame buffer.
enum class CreateError
{
    None,
    BadArguments,
    AlreadyRunning,     ///< another sender is alive
    MappingTooSmall,    ///< an older, smaller mapping is still held by a video app
    System,
};


/// Shared frame buffer between processes (sender and receiver).
///
/// The frame mapping is written by the sender only; sandboxed receivers can only read it. What a
/// receiver reports back (its heartbeat) lives in a second, small mapping. Neither side trusts
/// what it reads: the sender keeps its own copy of the sizes, and the receiver re-checks the
/// header against the size of the mapping on every read.
class FrameBuffer
{
 public:
    FrameBuffer() {}
    static FrameBuffer create(
                        int             width,
                        int             height,
                        float           framerate = 0.0f,
                        CreateError*    error = nullptr);
    static FrameBuffer open();
    /// Reads the sender's format without registering as a receiver. False if no sender exists.
    static bool     peekFormat(int* out_width, int* out_height, float* out_framerate);

    explicit operator bool() const { return handle() != nullptr; }
    FrameBuffer(const FrameBuffer&) = default;
    FrameBuffer& operator =(const FrameBuffer&);

    void*           handle() const;
    /// Size of the current picture; false if there is none or the header makes no sense.
    bool            format(int* out_width, int* out_height);
    uint64_t        frameCounter() const;
    bool            active() const;
    /// Sender side: a receiver's heartbeat is alive.
    bool            connected() const;
    /// Receiver side: false once the sender's heartbeat has stopped (crashed or closed).
    bool            senderAlive() const { return m_sender_watchdog.alive(); }

    void            deactivate();
    void            write(const void* image_bits);
    /// Copies the current top-down BGR24 image (3*w*h bytes) if it fits in `capacity`.
    bool            snapshot(std::uint8_t* dst, std::size_t capacity, int* out_width,
                             int* out_height, uint64_t* out_frame_counter);
    /// Receiver side: waits until a frame after `frame_counter` is there, at most `timeout_ms`.
    void            waitForFrame(uint64_t frame_counter, unsigned timeout_ms);

    void            release();

    static constexpr float WATCHDOG_HEARTBEAT_INTERVAL = 0.02f;
    static constexpr float WATCHDOG_MONITOR_INTERVAL = 0.02f;
    static constexpr float WATCHDOG_TIMEOUT = 0.5f;

 private:
    struct Header;
    struct ReceiverHeader;
    struct Format;

    mutable NamedMutex      m_mutex;
    SharedMemory            m_shmem;
    SharedMemory            m_receiver_shmem;
    NamedEvent              m_frame_event[2];   // [n] is set while frame number n (mod 2) is newest
    uint16_t                m_width = 0;        // sender side only: what this object created
    uint16_t                m_height = 0;
    bool                    m_sender = false;
    Watchdog                m_sender_watchdog;
    Watchdog                m_receiver_watchdog;

    Header*         header();
    const Header*   header() const;
    /// Under the lock: the header's format, if it is plausible and fits inside the mapping.
    bool            checkedFormat(Format* out) const;

    static bool     checkDimensions(
                        int width,
                        int height);
};


} //namespace pcam
