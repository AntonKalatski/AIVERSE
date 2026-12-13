// Microphone capture (voice chat), on the same miniaudio device layer as playback: CoreAudio, AAudio/OpenSL ES,
// WASAPI, ALSA/PulseAudio and Web Audio (getUserMedia; the browser asks the player first).
//
// Mono float at the requested rate (default 48 kHz) lands in a PcmFeed from the device thread; the main thread
// read()s whole frames. Opening never fails hard: without a device or permission, ok() is false and read() returns 0.
// Tests and headless runs use openSource(): the same queue fed by the caller (a WAV, a generated signal).
// The device opens only when asked (voice enabled and the player agreed) and closes on close() or destruction.
// Presentation only.
#pragma once
#include "AudioFeed.h"
#include <memory>
#include <string>
#include <vector>

namespace aiverse::audio {

struct CaptureConfig {
    int sampleRate = 48000;
    std::string device;        // name from captureDevices(); empty = system default
    int periodMs = 10;
    bool nullBackend = false;  // CI: miniaudio's null capture device (silence on a real thread)
};

std::vector<std::string> captureDevices();

class AudioCapture {
public:
    AudioCapture();
    ~AudioCapture();
    AudioCapture(const AudioCapture&) = delete;
    AudioCapture& operator=(const AudioCapture&) = delete;

    bool open(const CaptureConfig& cfg = {});
    // No device: the caller pushes samples with push() (tests, headless, a file). Always succeeds.
    void openSource(int sampleRate = 48000);
    void push(const float* mono, size_t n);    // openSource() only
    void close();
    bool ok() const;                           // a device or a source is open
    bool isDevice() const;
    const std::string& error() const;
    int sampleRate() const;
    size_t available() const;
    size_t read(float* mono, size_t n);        // returns samples read (never blocks)
    void setPaused(bool paused);               // app in the background: stop the device, keep it configured
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace aiverse::audio
