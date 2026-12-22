// SPDX-License-Identifier: MIT
#include "camera_output.h"

#include "SenderAPI.h"

namespace phonecam {

bool CameraOutput::open(int width, int height, float fps) {
  close();
  camera_ = pcam::sender::CreateCamera(width, height, fps);
  if (camera_) {
    width_ = width;
    height_ = height;
  }
  return camera_ != nullptr;
}

const wchar_t* CameraOutput::error_text() const {
  switch (pcam::sender::LastCreateError()) {
    case pcam::CreateError::AlreadyRunning:
      return L"another program is already sending to the PhoneCam camera";
    case pcam::CreateError::MappingTooSmall:
      return L"Close all video apps once, then start PhoneCam again";
    default:
      return L"the camera's shared memory could not be created";
  }
}

void CameraOutput::close() {
  if (camera_) {
    pcam::sender::DeleteCamera(camera_);
    camera_ = nullptr;
  }
}

bool CameraOutput::consumer_connected() const {
  return camera_ && pcam::sender::IsConnected(camera_);
}

void CameraOutput::send(const std::uint8_t* bgr) {
  if (camera_ && bgr) pcam::sender::SendFrame(camera_, bgr);
}

}  // namespace phonecam
