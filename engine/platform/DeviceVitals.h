// Device vitals for diagnostics (device telemetry, docs/device-telemetry.md; compute policy thermal input):
// resident memory of the process, available system memory, the platform thermal state, and a coarse device
// description. No identifiers: model names are hardware classes ("SM-A055F", "iPhone15,2"), never serials or ids.
//
//   platform   memory (rss / available)                     thermal state                       model / OS
//   android    /proc/self/statm, /proc/meminfo                AThermal (API 30+, dlsym)          ro.product.model / release
//   ios/macos  task_info, host_statistics64                   NSProcessInfo.thermalState         hw.machine|hw.model / sysctl
//   linux      /proc/self/statm, /proc/meminfo                unknown (no portable source)       "" / uname release
//   windows    K32GetProcessMemoryInfo, GlobalMemoryStatusEx  unknown                            "" / RtlGetVersion
//   web        wasm heap size, navigator.deviceMemory         unknown                            "" / ""
//
// Calls are cheap (a few syscalls) but not free: sample at most a few times a second. Thread-safe.
#pragma once
#include <cstdint>
#include <string>

namespace aiverse::platform {

enum class ThermalState : uint8_t { Unknown, Nominal, Fair, Serious, Critical };

struct MemoryVitals {
    double rssMiB = -1;     // resident memory of this process; < 0 unknown
    double availMiB = -1;   // memory the OS reports available to apps; < 0 unknown
};

MemoryVitals memoryVitals();
ThermalState thermalState();

struct DeviceDescription {
    std::string os;         // OS version
    std::string model;      // hardware model, "" if unknown
    int cpuCores = 0;
    int64_t ramMiB = 0;     // physical memory, 0 if unknown
};
DeviceDescription deviceDescription();

}  // namespace aiverse::platform
