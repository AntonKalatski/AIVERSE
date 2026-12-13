#include "DeviceVitals.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#include <mach/mach.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <unistd.h>
#else
#include <sys/utsname.h>
#include <unistd.h>
#if defined(__ANDROID__)
#include <dlfcn.h>
#include <sys/system_properties.h>
#endif
#endif

namespace aiverse::platform {

#if defined(__linux__) && !defined(__EMSCRIPTEN__)
namespace {
// "MemAvailable:  123456 kB" -> MiB, < 0 when absent
double meminfoMiB(const char* key) {
    FILE* f = std::fopen("/proc/meminfo", "r");
    if (!f) return -1;
    char line[256];
    double out = -1;
    const size_t n = std::strlen(key);
    while (std::fgets(line, sizeof line, f)) {
        if (std::strncmp(line, key, n) == 0 && line[n] == ':') { out = std::atof(line + n + 1) / 1024.0; break; }
    }
    std::fclose(f);
    return out;
}
}  // namespace
#endif

#if defined(__ANDROID__)
namespace {
std::string prop(const char* name) {
    char v[PROP_VALUE_MAX] = {};
    return __system_property_get(name, v) > 0 ? std::string(v) : std::string();
}
// AThermal_* live in libandroid from API 30; looked up at run time so older devices (minSdk below 30) still load.
struct AThermalApi {
    void* (*acquire)() = nullptr;
    int (*status)(void*) = nullptr;
    void* manager = nullptr;
    AThermalApi() {
        void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_NOLOAD);
        if (!lib) lib = dlopen("libandroid.so", RTLD_NOW);
        if (!lib) return;
        acquire = reinterpret_cast<void* (*)()>(dlsym(lib, "AThermal_acquireManager"));
        status = reinterpret_cast<int (*)(void*)>(dlsym(lib, "AThermal_getCurrentThermalStatus"));
        if (acquire && status) manager = acquire();
    }
};
}  // namespace
#endif

#if defined(__APPLE__)
namespace {
std::string sysctlString(const char* name) {
    size_t size = 0;
    if (sysctlbyname(name, nullptr, &size, nullptr, 0) != 0 || size == 0 || size > 256) return {};
    std::string s(size, '\0');
    if (sysctlbyname(name, s.data(), &size, nullptr, 0) != 0) return {};
    while (!s.empty() && s.back() == '\0') s.pop_back();
    return s;
}
}  // namespace
#endif

#if defined(__EMSCRIPTEN__)
// clang-format off
EM_JS(double, aiverse_vitals_device_memory_gib, (), { return (typeof navigator !== 'undefined' && navigator.deviceMemory) ? navigator.deviceMemory : 0; });
EM_JS(double, aiverse_vitals_heap_bytes, (), { return (typeof HEAPU8 !== 'undefined' && HEAPU8) ? HEAPU8.length : 0; });
// clang-format on
#endif

MemoryVitals memoryVitals() {
    MemoryVitals m;
#if defined(__EMSCRIPTEN__)
    // the wasm heap is the process footprint the page controls; the browser reports no available memory
    m.rssMiB = aiverse_vitals_heap_bytes() / (1024.0 * 1024.0);
#elif defined(_WIN32)
    using GetInfo = BOOL(WINAPI*)(HANDLE, void*, DWORD);
    struct Counters { DWORD cb; DWORD faults; SIZE_T peakWs, ws, a, b, c, d, pagefile, peakPagefile; } pmc{};
    pmc.cb = sizeof pmc;
    static GetInfo get = reinterpret_cast<GetInfo>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo")));
    if (get && get(GetCurrentProcess(), &pmc, sizeof pmc)) m.rssMiB = double(pmc.ws) / (1024.0 * 1024.0);
    MEMORYSTATUSEX st{};
    st.dwLength = sizeof st;
    if (GlobalMemoryStatusEx(&st)) m.availMiB = double(st.ullAvailPhys) / (1024.0 * 1024.0);
#elif defined(__APPLE__)
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
        m.rssMiB = double(info.phys_footprint) / (1024.0 * 1024.0);   // what iOS's memory limit counts
    vm_statistics64_data_t vm{};
    mach_msg_type_number_t vmCount = HOST_VM_INFO64_COUNT;
    vm_size_t page = 0;
    if (host_page_size(mach_host_self(), &page) == KERN_SUCCESS &&
        host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vm), &vmCount) == KERN_SUCCESS)
        m.availMiB = double(uint64_t(vm.free_count + vm.inactive_count) * page) / (1024.0 * 1024.0);
#else
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        unsigned long long size = 0, resident = 0;
        if (std::fscanf(f, "%llu %llu", &size, &resident) == 2) m.rssMiB = double(resident) * double(sysconf(_SC_PAGESIZE)) / (1024.0 * 1024.0);
        std::fclose(f);
    }
    m.availMiB = meminfoMiB("MemAvailable");
#endif
    return m;
}

ThermalState thermalState() {
#if defined(__ANDROID__)
    static AThermalApi api;
    if (!api.manager) return ThermalState::Unknown;
    switch (api.status(api.manager)) {   // ATHERMAL_STATUS_NONE 0, LIGHT 1, MODERATE 2, SEVERE 3, CRITICAL 4, EMERGENCY 5, SHUTDOWN 6
        case 0: case 1: return ThermalState::Nominal;
        case 2: return ThermalState::Fair;
        case 3: return ThermalState::Serious;
        case 4: case 5: case 6: return ThermalState::Critical;
        default: return ThermalState::Unknown;
    }
#elif defined(__APPLE__)
    // [[NSProcessInfo processInfo] thermalState]: nominal 0, fair 1, serious 2, critical 3 (macOS 10.10.3+, iOS 11+)
    Class cls = objc_getClass("NSProcessInfo");
    if (!cls) return ThermalState::Unknown;
    id info = reinterpret_cast<id (*)(Class, SEL)>(objc_msgSend)(cls, sel_registerName("processInfo"));
    SEL sel = sel_registerName("thermalState");
    if (!info || !class_respondsToSelector(object_getClass(info), sel)) return ThermalState::Unknown;
    const long state = reinterpret_cast<long (*)(id, SEL)>(objc_msgSend)(info, sel);
    switch (state) {
        case 0: return ThermalState::Nominal;
        case 1: return ThermalState::Fair;
        case 2: return ThermalState::Serious;
        case 3: return ThermalState::Critical;
        default: return ThermalState::Unknown;
    }
#else
    return ThermalState::Unknown;
#endif
}

DeviceDescription deviceDescription() {
    DeviceDescription d;
    d.cpuCores = int(std::thread::hardware_concurrency());
#if defined(__EMSCRIPTEN__)
    d.ramMiB = int64_t(aiverse_vitals_device_memory_gib() * 1024.0);
#elif defined(_WIN32)
    MEMORYSTATUSEX st{};
    st.dwLength = sizeof st;
    if (GlobalMemoryStatusEx(&st)) d.ramMiB = int64_t(st.ullTotalPhys / (1024ull * 1024ull));
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    if (auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) {
        OSVERSIONINFOW v{};
        v.dwOSVersionInfoSize = sizeof v;
        if (fn(&v) == 0) {
            char buf[48];
            std::snprintf(buf, sizeof buf, "%lu.%lu.%lu", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
            d.os = buf;
        }
    }
#elif defined(__APPLE__)
    uint64_t mem = 0;
    size_t len = sizeof mem;
    if (sysctlbyname("hw.memsize", &mem, &len, nullptr, 0) == 0) d.ramMiB = int64_t(mem / (1024ull * 1024ull));
    d.os = sysctlString("kern.osproductversion");
#if TARGET_OS_IPHONE
    d.model = sysctlString("hw.machine");   // "iPhone15,2"
#else
    d.model = sysctlString("hw.model");     // "MacBookPro18,1"
#endif
#else
    const double total = meminfoMiB("MemTotal");
    if (total > 0) d.ramMiB = int64_t(total);
#if defined(__ANDROID__)
    d.os = prop("ro.build.version.release");
    d.model = prop("ro.product.model");
#else
    utsname u{};
    if (uname(&u) == 0) d.os = u.release;
#endif
#endif
    return d;
}

}  // namespace aiverse::platform
