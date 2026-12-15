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
