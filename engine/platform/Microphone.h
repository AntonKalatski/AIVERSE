// Microphone permission (voice chat, docs/voice-chat.md). Opening the capture device (engine/audio/AudioCapture.h)
// needs the player's consent on Android (runtime RECORD_AUDIO), iOS and macOS (AVCaptureDevice; Info.plist
// NSMicrophoneUsageDescription from game.json "voice"); browsers ask on the first getUserMedia (secure context
// only); Windows and Linux desktops report Granted and leave privacy settings to the OS.
//
//   if (microphone::permission() == Permission::Unknown) microphone::request();   // shows the OS prompt once
//   ... later frames: if (microphone::permission() == Permission::Granted) chat.startCapture();
//
// Main thread; never blocks. Presentation only.
#pragma once
#include <cstdint>

namespace aiverse::platform::microphone {

enum class Permission : uint8_t { Unknown, Asking, Granted, Denied };
inline const char* permissionName(Permission p) {   // header-only: no link-order dependency on aiverse_runtime
    switch (p) {
    case Permission::Unknown: return "unknown";
    case Permission::Asking: return "asking";
    case Permission::Granted: return "granted";
    case Permission::Denied: return "denied";
    }
    return "unknown";
}

Permission permission();
void request();

} // namespace aiverse::platform::microphone
