#pragma once

#include "FrameBuffer.h"

namespace pcam {
namespace sender {

using CameraHandle = void*;

CameraHandle    CreateCamera(int width, int height, float framerate = 60.0f);
void            DeleteCamera(CameraHandle camera);
void            SendFrame(CameraHandle camera, const void* image_bits);
CreateError     LastCreateError();
bool            IsConnected(CameraHandle camera);

} //namespace sender
} //namespace pcam
