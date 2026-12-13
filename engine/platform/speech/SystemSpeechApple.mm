// macOS / iOS: AVSpeechSynthesizer with the system voice for the UI language; VoiceOver state from the OS.
#include "engine/platform/SystemSpeech.h"

#import <AVFoundation/AVFoundation.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#else
#import <AppKit/AppKit.h>
#endif

namespace aiverse::platform {
namespace {
AVSpeechSynthesizer* synth() {
    static AVSpeechSynthesizer* s = [[AVSpeechSynthesizer alloc] init];
    return s;
}
} // namespace

bool systemSpeechAvailable() { return true; }
bool systemSpeak(const std::string& text, const std::string& lang, bool interrupt) {
    if (text.empty()) return false;
    @autoreleasepool {
        NSString* t = [NSString stringWithUTF8String:text.c_str()];
        if (!t) return false;
        if (interrupt && synth().speaking) [synth() stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
        AVSpeechUtterance* u = [AVSpeechUtterance speechUtteranceWithString:t];
        if (!lang.empty())
            if (AVSpeechSynthesisVoice* v = [AVSpeechSynthesisVoice voiceWithLanguage:[NSString stringWithUTF8String:lang.c_str()]]) u.voice = v;
        [synth() speakUtterance:u];
    }
    return true;
}
void systemSpeechStop() { [synth() stopSpeakingAtBoundary:AVSpeechBoundaryImmediate]; }
bool systemScreenReaderActive() {
#if TARGET_OS_IPHONE
    return UIAccessibilityIsVoiceOverRunning();
#else
    return [[NSWorkspace sharedWorkspace] isVoiceOverEnabled];
#endif
}
} // namespace aiverse::platform
