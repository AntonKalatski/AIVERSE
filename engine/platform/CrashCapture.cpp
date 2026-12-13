#include "CrashCapture.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <sstream>
#include <typeinfo>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#if defined(__APPLE__)
#include <sys/ucontext.h>
#else
#include <ucontext.h>
#endif
#include <unistd.h>
#include <unwind.h>
#endif

namespace aiverse::platform {

#if defined(__EMSCRIPTEN__)

bool installCrashCapture(const std::string&, const std::string&) { return false; }
void disableCrashCapture() {}
bool crashCaptureInstalled() { return false; }
bool writeCrashRecordForTests(const std::string&, const std::string&, const char*, const char*, const char*) { return false; }

#else

namespace {
constexpr int kMaxFrames = 64;
char gPath[1024];
char gSession[40];
std::atomic<bool> gEnabled{false};
std::atomic<bool> gInstalled{false};
std::atomic<bool> gWritten{false};
std::terminate_handler gPrevTerminate = nullptr;

// --- async-signal-safe text output ----------------------------------------------------------------------------
struct Out {
#if defined(_WIN32)
    HANDLE h = INVALID_HANDLE_VALUE;
    void raw(const char* s, size_t n) { DWORD w = 0; if (h != INVALID_HANDLE_VALUE) WriteFile(h, s, DWORD(n), &w, nullptr); }
#else
    int fd = -1;
    void raw(const char* s, size_t n) { while (fd >= 0 && n) { const ssize_t w = ::write(fd, s, n); if (w <= 0) break; s += w; n -= size_t(w); } }
#endif
    void str(const char* s) { if (s) raw(s, std::strlen(s)); }
    // single line: newlines and carriage returns become spaces, length capped
    void line(const char* s, size_t cap = 400) {
        char buf[512];
        size_t n = 0;
        for (; s && *s && n < cap && n < sizeof buf; ++s) buf[n++] = (*s == '\n' || *s == '\r') ? ' ' : *s;
        raw(buf, n);
    }
    void hex(uint64_t v) {
        char buf[19] = "0x";
        char tmp[16];
        int n = 0;
        do { tmp[n++] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v && n < 16);
        for (int i = 0; i < n; ++i) buf[2 + i] = tmp[n - 1 - i];
        raw(buf, size_t(2 + n));
    }
    void dec(uint64_t v) {
        char tmp[24];
        int n = 0;
        do { tmp[n++] = char('0' + v % 10); v /= 10; } while (v && n < 24);
        char buf[24];
        for (int i = 0; i < n; ++i) buf[i] = tmp[n - 1 - i];
        raw(buf, size_t(n));
    }
};

const char* baseName(const char* p) {
    if (!p) return "?";
    const char* b = p;
    for (const char* c = p; *c; ++c) if (*c == '/' || *c == '\\') b = c + 1;
    return *b ? b : "?";
}

#if defined(_WIN32)
LARGE_INTEGER gStart, gFreq;
double uptimeSec() { LARGE_INTEGER now; QueryPerformanceCounter(&now); return gFreq.QuadPart ? double(now.QuadPart - gStart.QuadPart) / double(gFreq.QuadPart) : 0; }
#else
timespec gStart{};
double uptimeSec() { timespec now{}; clock_gettime(CLOCK_MONOTONIC, &now); return double(now.tv_sec - gStart.tv_sec) + double(now.tv_nsec - gStart.tv_nsec) * 1e-9; }
#endif

bool openOut(Out& o, const char* path) {
#if defined(_WIN32)
    o.h = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return o.h != INVALID_HANDLE_VALUE;
#else
    o.fd = ::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    return o.fd >= 0;
#endif
}
void closeOut(Out& o) {
#if defined(_WIN32)
    if (o.h != INVALID_HANDLE_VALUE) { FlushFileBuffers(o.h); CloseHandle(o.h); }
#else
    if (o.fd >= 0) { ::fsync(o.fd); ::close(o.fd); }
#endif
}

void writeFrame(Out& o, void* addr) {
    o.str("frame ");
#if defined(_WIN32)
    HMODULE mod = nullptr;
    char file[MAX_PATH] = {};
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCSTR>(addr), &mod) && mod && GetModuleFileNameA(mod, file, MAX_PATH)) {
        o.line(baseName(file), 120);
        o.str("+");
        o.hex(uint64_t(reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(mod)));
    } else {
        o.str("?+");
        o.hex(uint64_t(reinterpret_cast<uintptr_t>(addr)));
    }
#else
    Dl_info info{};
    if (dladdr(addr, &info) && info.dli_fbase) {
        o.line(baseName(info.dli_fname), 120);
        o.str("+");
        o.hex(uint64_t(reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(info.dli_fbase)));
        if (info.dli_sname) { o.str(" "); o.line(info.dli_sname, 160); }
    } else {
        o.str("?+");
        o.hex(uint64_t(reinterpret_cast<uintptr_t>(addr)));
    }
#endif
    o.str("\n");
}

// Writes the whole record. frames[0..n) are return addresses, innermost first.
void writeRecord(const char* type, const char* name, const char* message, void* const* frames, int n) {
    if (!gEnabled.load() || gWritten.exchange(true)) return;
    Out o;
    if (!openOut(o, gPath)) return;
    o.str("aiverse-crash 1\nsession "); o.str(gSession);
    o.str("\ntype "); o.str(type);
    o.str("\nname "); o.line(name, 120);
    if (message && *message) { o.str("\nmessage "); o.line(message); }
    const double up = uptimeSec();
    o.str("\nuptime "); o.dec(uint64_t(up)); o.str("."); o.dec(uint64_t((up - double(uint64_t(up))) * 10.0));
    o.str("\n");
    for (int i = 0; i < n; ++i) writeFrame(o, frames[i]);
    closeOut(o);
}

#if !defined(_WIN32)
struct Unwind { void** frames; int n, max; };
_Unwind_Reason_Code unwindStep(_Unwind_Context* ctx, void* arg) {
    auto* u = static_cast<Unwind*>(arg);
    const uintptr_t ip = _Unwind_GetIP(ctx);
    if (ip && u->n < u->max) u->frames[u->n++] = reinterpret_cast<void*>(ip);
    return u->n < u->max ? _URC_NO_REASON : _URC_END_OF_STACK;
}
int captureStack(void** frames, int max) {
    Unwind u{frames, 0, max};
    _Unwind_Backtrace(unwindStep, &u);
    return u.n;
}
#else
int captureStack(void** frames, int max) { return int(RtlCaptureStackBackTrace(0, DWORD(max), frames, nullptr)); }
#endif

#if !defined(_WIN32)
// The faulting instruction of a signal context, 0 when this architecture is not known here.
// POSIX only: on Windows the faulting address comes from EXCEPTION_RECORD (onException).
uintptr_t contextPc(void* uc) {
    if (!uc) return 0;
    auto* c = static_cast<ucontext_t*>(uc);
#if defined(__APPLE__) && defined(__aarch64__)
    return uintptr_t(c->uc_mcontext->__ss.__pc);
#elif defined(__APPLE__) && defined(__x86_64__)
    return uintptr_t(c->uc_mcontext->__ss.__rip);
#elif defined(__linux__) && defined(__aarch64__)
    return uintptr_t(c->uc_mcontext.pc);
#elif defined(__linux__) && defined(__x86_64__)
    return uintptr_t(c->uc_mcontext.gregs[REG_RIP]);
#elif defined(__linux__) && defined(__arm__)
    return uintptr_t(c->uc_mcontext.arm_pc);
#else
    (void)c;
    return 0;
#endif
}
#endif

// Drops the handler's own frames: everything above the faulting instruction (when the unwinder found it).
int trimToPc(void** frames, int n, uintptr_t pc) {
    if (!pc) return n;
    for (int i = 0; i < n; ++i) {
        const uintptr_t f = reinterpret_cast<uintptr_t>(frames[i]);
        if (f == pc || f == pc + 1 || (f > pc && f - pc <= 4)) {   // IP of the signal frame is the faulting PC (+1 on some unwinders)
            frames[0] = reinterpret_cast<void*>(pc);
            int k = 1;
            for (int j = i + 1; j < n; ++j) frames[k++] = frames[j];
            return k;
        }
    }
    // not found: put the faulting PC first, keep the rest for context
    if (n == kMaxFrames) --n;
    for (int j = n; j > 0; --j) frames[j] = frames[j - 1];
    frames[0] = reinterpret_cast<void*>(pc);
    return n + 1;
}

#if !defined(_WIN32)
constexpr int kSignals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGTRAP};
struct sigaction gOld[32];
alignas(16) char gAltStack[64 * 1024];

const char* signalName(int sig) {
    switch (sig) {
        case SIGSEGV: return "SIGSEGV";
        case SIGBUS: return "SIGBUS";
        case SIGFPE: return "SIGFPE";
        case SIGILL: return "SIGILL";
        case SIGABRT: return "SIGABRT";
        case SIGTRAP: return "SIGTRAP";
        default: return "SIGNAL";
    }
}

void onSignal(int sig, siginfo_t* si, void* uc) {
    void* frames[kMaxFrames];
    int n = captureStack(frames, kMaxFrames);
    n = trimToPc(frames, n, contextPc(uc));
    writeRecord("signal", signalName(sig), nullptr, frames, n);
    // hand the signal on as if nothing had been installed
    if (sig >= 0 && sig < 32) {
        sigaction(sig, &gOld[sig], nullptr);
        const auto& old = gOld[sig];
        if ((old.sa_flags & SA_SIGINFO) && old.sa_sigaction) { old.sa_sigaction(sig, si, uc); return; }
        if (!(old.sa_flags & SA_SIGINFO) && old.sa_handler != SIG_DFL && old.sa_handler != SIG_IGN && old.sa_handler) { old.sa_handler(sig); return; }
    }
    if (sig == SIGABRT || sig == SIGTRAP || (si && si->si_code <= 0)) raise(sig);   // sent, not faulted: re-send
    // faults return and fault again into the restored handler
}
#else
LPTOP_LEVEL_EXCEPTION_FILTER gPrevFilter = nullptr;
const char* exceptionName(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION: return "EXCEPTION_ACCESS_VIOLATION";
        case EXCEPTION_STACK_OVERFLOW: return "EXCEPTION_STACK_OVERFLOW";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "EXCEPTION_ILLEGAL_INSTRUCTION";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "EXCEPTION_INT_DIVIDE_BY_ZERO";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
        case EXCEPTION_IN_PAGE_ERROR: return "EXCEPTION_IN_PAGE_ERROR";
        case EXCEPTION_PRIV_INSTRUCTION: return "EXCEPTION_PRIV_INSTRUCTION";
        default: return "EXCEPTION";
    }
}
LONG WINAPI onException(EXCEPTION_POINTERS* ep) {
    void* frames[kMaxFrames];
    int n = captureStack(frames, kMaxFrames);
    const uintptr_t pc = ep && ep->ExceptionRecord ? reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress) : 0;
    n = trimToPc(frames, n, pc);
    writeRecord("exception", exceptionName(ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0), nullptr, frames, n);
    return gPrevFilter ? gPrevFilter(ep) : EXCEPTION_CONTINUE_SEARCH;
}
#endif

[[noreturn]] void onTerminate() {
    char message[400] = {};
    const char* name = "std::terminate";
    if (auto ep = std::current_exception()) {
        name = "uncaught exception";
        try { std::rethrow_exception(ep); }
        catch (const std::exception& e) { std::snprintf(message, sizeof message, "%s", e.what()); }
        catch (...) { std::snprintf(message, sizeof message, "non-standard exception"); }
    }
    void* frames[kMaxFrames];
    const int n = captureStack(frames, kMaxFrames);
    writeRecord("terminate", name, message, frames, n);
    if (gPrevTerminate) gPrevTerminate();
    std::abort();
}
}  // namespace

bool installCrashCapture(const std::string& file, const std::string& session) {
    if (file.empty() || file.size() >= sizeof gPath) return false;
    std::snprintf(gPath, sizeof gPath, "%s", file.c_str());
    std::snprintf(gSession, sizeof gSession, "%s", session.c_str());
    gWritten = false;
    gEnabled = true;
    if (gInstalled.exchange(true)) return true;
#if defined(_WIN32)
    QueryPerformanceFrequency(&gFreq);
    QueryPerformanceCounter(&gStart);
    gPrevFilter = SetUnhandledExceptionFilter(onException);
#else
    clock_gettime(CLOCK_MONOTONIC, &gStart);
    stack_t ss{};
    ss.ss_sp = gAltStack;
    ss.ss_size = sizeof gAltStack;
    sigaltstack(&ss, nullptr);   // stack overflows still get a record
    struct sigaction sa{};
    sa.sa_sigaction = onSignal;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (int sig : kSignals) sigaction(sig, &sa, &gOld[sig]);
#endif
    gPrevTerminate = std::set_terminate(onTerminate);
    return true;
}

void disableCrashCapture() { gEnabled = false; }
bool crashCaptureInstalled() { return gInstalled.load() && gEnabled.load(); }

bool writeCrashRecordForTests(const std::string& file, const std::string& session, const char* type, const char* name, const char* message) {
    if (file.size() >= sizeof gPath) return false;
    const bool wasEnabled = gEnabled.load();
    char savedPath[sizeof gPath], savedSession[sizeof gSession];
    std::memcpy(savedPath, gPath, sizeof gPath);
    std::memcpy(savedSession, gSession, sizeof gSession);
    std::snprintf(gPath, sizeof gPath, "%s", file.c_str());
    std::snprintf(gSession, sizeof gSession, "%s", session.c_str());
    gEnabled = true;
    gWritten = false;
    void* frames[kMaxFrames];
    const int n = captureStack(frames, kMaxFrames);
    writeRecord(type, name, message, frames, n);
    std::memcpy(gPath, savedPath, sizeof gPath);
    std::memcpy(gSession, savedSession, sizeof gSession);
    gEnabled = wasEnabled;
    gWritten = false;
    return true;
}

#endif  // !__EMSCRIPTEN__

bool takePendingCrash(const std::string& file, std::string& text) {
    std::ifstream f(file, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    text = ss.str();
    f.close();
    std::remove(file.c_str());
    return !text.empty();
}

}  // namespace aiverse::platform
