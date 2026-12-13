// Crash capture for device telemetry (docs/device-telemetry.md). Installed only after the player opted in: on a fatal
// signal (SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGTRAP), an unhandled Windows exception or std::terminate, it
// writes a small text record — type, name, uptime, up to 64 stack frames as "module+0xoffset [symbol]" — to the given
// file and lets the process die as it would have. The next run reads it (takePending) and sends it as a crash report.
//
// Privacy: a frame names only the module's file name (never its folder) and the offset inside it; the server or the
// developer symbolizes offsets with their own unstripped binaries (tools/telemetry/symbolize.py).
// The handler only uses async-signal-safe calls apart from dladdr (as every in-process crash reporter does); paths are
// prepared at install time. Web: not available (the browser reports wasm traps to the page, not to the module).
#pragma once
#include <string>

namespace aiverse::platform {

// file: full path of the crash record (Telemetry storage folder + telemetry::kCrashFileName). session: id of this run,
// written into the record so the crash links to the run's interval reports. Idempotent; returns false where crash
// capture is not supported (web) or the handlers could not be installed.
bool installCrashCapture(const std::string& file, const std::string& session);
// Stops writing records (the player withdrew consent). Handlers stay installed but only chain to the previous ones.
void disableCrashCapture();
bool crashCaptureInstalled();
// Reads and deletes the record a previous run left at file. False when there is none.
bool takePendingCrash(const std::string& file, std::string& text);

// Writes a record exactly as the handler would and returns without crashing (tests).
bool writeCrashRecordForTests(const std::string& file, const std::string& session, const char* type, const char* name, const char* message);

}  // namespace aiverse::platform
