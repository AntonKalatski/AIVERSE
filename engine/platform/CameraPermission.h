// Camera permission (REEL CameraCapture, docs/video.md). Opening a camera (engine/video/CameraCapture.h) needs
// the player's consent on Android (runtime CAMERA), iOS and macOS (AVCaptureDevice; Info.plist
// NSCameraUsageDescription from game.json "camera"); browsers ask on the first getUserMedia (secure context only);
// Windows and Linux desktops report Granted and leave privacy settings to the OS.
//
//   if (camera::permission() == Permission::Unknown) camera::request();   // shows the OS prompt once
//   ... later frames: if (camera::permission() == Permission::Granted) capture.open(cfg);
//
// Main thread; never blocks. Presentation only.
#pragma once
#include "engine/platform/Microphone.h"   // Permission, permissionName

namespace aiverse::platform::camera {

using microphone::Permission;
using microphone::permissionName;

Permission permission();
void request();

} // namespace aiverse::platform::camera
