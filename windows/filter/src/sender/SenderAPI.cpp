#include "SenderAPI.h"

#include <atomic>

#include "FrameBuffer.h"
#include "Misc.h"


namespace {

struct Camera
{
    pcam::FrameBuffer    m_frame_buffer;
    pcam::Timer          m_timer;
};

std::atomic<Camera*>    s_camera;
std::atomic<pcam::CreateError> s_last_error{pcam::CreateError::None};

} //namespace


namespace pcam {
namespace sender {

CameraHandle    CreateCamera(int width, int height, float framerate)
{
    CreateError error = CreateError::None;
    auto fb = FrameBuffer::create(width, height, framerate, &error);
    s_last_error = error;
    if (fb)
    {
        Camera* camera = new Camera{ fb, Timer() };
        Camera* expected = nullptr;
        if (s_camera.compare_exchange_strong(expected, camera))
        {
            return camera;
        }
        delete camera;
        s_last_error = CreateError::AlreadyRunning;
    }
    return nullptr;
}

CreateError     LastCreateError()
{
    return s_last_error.load();
}

void            DeleteCamera(CameraHandle camera)
{
    Camera* target = static_cast<Camera*>(camera);
    if (target && s_camera.compare_exchange_strong(target, nullptr))
    {
        target->m_frame_buffer.deactivate();
        delete target;
    }
}

void            SendFrame(CameraHandle camera, const void* image_bits)
{
    Camera* target = static_cast<Camera*>(camera);
    if (target && s_camera.load() == target && image_bits)
    {
        // Pacing is the caller's job (the app's output thread runs on a timer).
        target->m_frame_buffer.write(image_bits);
    }
}

bool            IsConnected(CameraHandle camera)
{
    Camera* target = static_cast<Camera*>(camera);
    if (target && s_camera.load() == target)
    {
        return target->m_frame_buffer.connected();
    }
    return false;
}

} //namespace sender
} //namespace pcam
