// Device telemetry (docs/device-telemetry.md): histogram percentiles, path scrubbing, opt-in gate and its persistence,
// interval / crash report JSON, upload queue (offline, retry, rejection, cap), throttling heuristic, platform vitals and
// a real crash captured in a child process (POSIX).
#include "engine/platform/CrashCapture.h"
#include "engine/platform/DeviceVitals.h"
#include "engine/services/Telemetry.h"
#include "tests/AlwaysCheck.h"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace aiverse;
namespace fs = std::filesystem;
namespace json = plugins::json;

namespace {
struct FakeServer {
    std::vector<std::string> bodies;
    std::vector<std::vector<std::pair<std::string, std::string>>> headers;
    std::vector<std::function<void(int)>> pending;   // completions held back to emulate a slow network
    int reply = 200;
    bool hold = false;
    telemetry::Sender sender() {
        return [this](const std::string&, const std::vector<std::pair<std::string, std::string>>& h, const std::string& body,
                      std::function<void(int)> done) {
            bodies.push_back(body);
            headers.push_back(h);
            if (hold) pending.push_back(std::move(done));
            else done(reply);
            return true;
        };
    }
};

fs::path freshDir(const char* name) {
    fs::path d = fs::temp_directory_path() / (std::string("aiverse-telemetry-test-") + name + "-" + std::to_string(::rand()));
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

telemetry::Config localConfig() {
    telemetry::Config c = telemetry::Config::parse(R"({"endpoint":"http://127.0.0.1:8791/v1/report","key":"k1","intervalSec":30})");
    AIVERSE_TEST_CHECK(c.enabled());
    return c;
}

telemetry::DeviceInfo device() {
    telemetry::DeviceInfo d;
    d.platform = "android"; d.os = "14"; d.model = "SM-A055F"; d.gpu = "Mali-G52"; d.backend = "vulkan"; d.cpuCores = 8; d.ramMiB = 4096;
    return d;
}

void histogram() {
    telemetry::FrameHistogram h;
    for (int i = 0; i < 90; ++i) h.add(16.6);
    for (int i = 0; i < 10; ++i) h.add(40.0);
    AIVERSE_TEST_CHECK(h.count == 100);
    AIVERSE_TEST_CHECK(std::abs(h.percentile(0.5) - 16.75) < 1e-9);   // bucket upper edge, 0.25 ms buckets
    AIVERSE_TEST_CHECK(std::abs(h.percentile(0.95) - 40.0) < 0.26);
    AIVERSE_TEST_CHECK(h.over33 == 10 && h.over50 == 0);
    h.add(120.0); h.add(900.0);
    AIVERSE_TEST_CHECK(h.over50 == 2 && h.maxMs == 900.0);
    AIVERSE_TEST_CHECK(h.percentile(1.0) == 900.0);
    h.add(-1); h.add(std::nan(""));
    AIVERSE_TEST_CHECK(h.count == 102);
}

void scrub() {
    using telemetry::scrubPaths;
    AIVERSE_TEST_CHECK(scrubPaths("open failed: /data/user/0/org.game/files/save.bin") == "open failed: save.bin");
    AIVERSE_TEST_CHECK(scrubPaths("C:\\Users\\someone\\AppData\\game.dll crashed") == "game.dll crashed");
    AIVERSE_TEST_CHECK(scrubPaths("see ~/Library/Logs/x.log") == "see x.log");
    AIVERSE_TEST_CHECK(scrubPaths("file:///var/mobile/Containers/a.json") == "a.json");
    AIVERSE_TEST_CHECK(scrubPaths("\\\\server\\share\\dir\\f.txt") == "f.txt");
    AIVERSE_TEST_CHECK(scrubPaths("path=/home/u/x") == "path=x");
    AIVERSE_TEST_CHECK(scrubPaths("speed 40 km/h, 1/2 done, a / b") == "speed 40 km/h, 1/2 done, a / b");
    AIVERSE_TEST_CHECK(scrubPaths("libgame.so+0x1a2b _ZN7aiverse4mainEv") == "libgame.so+0x1a2b _ZN7aiverse4mainEv");
    AIVERSE_TEST_CHECK(!telemetry::hasPath("libgame.so+0x10"));
    AIVERSE_TEST_CHECK(telemetry::hasPath("at /Users/me/x.cpp:10"));
}

void config() {
    using telemetry::Config;
    AIVERSE_TEST_CHECK(Config::endpointAllowed("https://t.example.com/v1/report"));
    AIVERSE_TEST_CHECK(Config::endpointAllowed("http://localhost:8791/v1/report"));
    AIVERSE_TEST_CHECK(Config::endpointAllowed("http://127.0.0.1/v1/report"));
    AIVERSE_TEST_CHECK(!Config::endpointAllowed("http://t.example.com/v1/report"));        // plain http off localhost
    AIVERSE_TEST_CHECK(!Config::endpointAllowed("http://localhost.evil.com/v1/report"));
    AIVERSE_TEST_CHECK(!Config::endpointAllowed("ftp://x"));
    AIVERSE_TEST_CHECK(!Config::parse(R"({"endpoint":"http://example.com/r"})").enabled());
    AIVERSE_TEST_CHECK(Config::parse(R"({"endpoint":"https://e/r","intervalSec":5})").intervalSec == 30);   // clamped
    AIVERSE_TEST_CHECK(!Config::parse("{}").enabled());
}

void consentGate() {
    const fs::path dir = freshDir("consent");
    telemetry::resetForTests();
    telemetry::setStorageDir(dir.string());
    AIVERSE_TEST_CHECK(!telemetry::optedIn() && !telemetry::asked());
    FakeServer server;
    telemetry::Session s(localConfig(), {"org.test", "1.0", "", "b1"}, device(), server.sender());
    AIVERSE_TEST_CHECK(!s.active());
    for (int i = 0; i < 100; ++i) s.frame(16.6);
    for (double t = 0; t < 100; t += 0.5) s.update(t, [] { return telemetry::VitalsSample{100, 1000, telemetry::Thermal::Nominal}; });
    s.flush(100);
    AIVERSE_TEST_CHECK(server.bodies.empty());          // nothing sent without consent
    AIVERSE_TEST_CHECK(s.queuedFiles().empty());         // and nothing stored
    AIVERSE_TEST_CHECK(s.status().current.frames.count == 0);
    telemetry::setOptIn(false);
    AIVERSE_TEST_CHECK(telemetry::asked() && !telemetry::optedIn());
    telemetry::setOptIn(true);
    telemetry::resetForTests();                         // a new launch reads the stored answer
    telemetry::setStorageDir(dir.string());
    AIVERSE_TEST_CHECK(telemetry::asked() && telemetry::optedIn());
    AIVERSE_TEST_CHECK(s.active());
    fs::remove_all(dir);
}

void reportsAndQueue() {
    const fs::path dir = freshDir("queue");
    telemetry::resetForTests();
    telemetry::setStorageDir(dir.string());
    telemetry::setOptIn(true);
    FakeServer server;
    server.reply = 0;   // offline
    telemetry::Session s(localConfig(), {"org.test", "1.2", "4.1.0", "abc123"}, device(), server.sender());
    AIVERSE_TEST_CHECK(s.active());
    double t = 0;
    auto vitals = [&] { return telemetry::VitalsSample{512.0 + t, 900, t > 20 ? telemetry::Thermal::Serious : telemetry::Thermal::Nominal}; };
    for (; t < 31; t += 1.0 / 60.0) { s.frame(1000.0 / 60.0); s.update(t, vitals); }
    AIVERSE_TEST_CHECK(server.bodies.size() >= 1);            // the 30 s interval closed and a send was tried
    AIVERSE_TEST_CHECK(s.queuedFiles().size() == 1);           // ...failed, kept on disk
    json::Value r = json::parseOr(server.bodies.front());
    AIVERSE_TEST_CHECK(r["schema"].i64() == 1 && r["kind"].str() == "interval");
    AIVERSE_TEST_CHECK(r["game"].str() == "org.test" && r["version"].str() == "1.2" && r["build"].str() == "abc123");
    AIVERSE_TEST_CHECK(r["device"]["model"].str() == "SM-A055F" && r["device"]["ramMiB"].i64() == 4096);
    AIVERSE_TEST_CHECK(r["session"].str() == s.id() && s.id().size() == 16);
    AIVERSE_TEST_CHECK(std::abs(r["frames"]["p50Ms"].num() - 1000.0 / 60.0) < 0.26);
    AIVERSE_TEST_CHECK(r["frames"]["count"].i64() > 1700);
    AIVERSE_TEST_CHECK(r["memory"]["known"].boolean() && r["memory"]["peakMiB"].num() >= 540);
    AIVERSE_TEST_CHECK(r["thermal"]["known"].boolean() && r["thermal"]["worst"].str() == "serious");
    AIVERSE_TEST_CHECK(r["throttled"].boolean() && r["throttleSec"].num() >= 8);
    bool key = false;
    for (auto& [k, v] : server.headers.front()) key |= k == "X-Aiverse-Telemetry-Key" && v == "k1";
    AIVERSE_TEST_CHECK(key);
    AIVERSE_TEST_CHECK(s.throttledNow() && s.thermal() == telemetry::Thermal::Serious);

    // back online: the retry (after back-off) delivers the queued report
    server.reply = 200;
    const size_t before = server.bodies.size();
    for (double u = t; u < t + 20; u += 0.5) s.update(u, vitals);
    AIVERSE_TEST_CHECK(server.bodies.size() > before);
    AIVERSE_TEST_CHECK(s.queuedFiles().empty());
    AIVERSE_TEST_CHECK(s.status().sentReports == 1);

    // crash of the previous run: own report, paths scrubbed, signature stable
    telemetry::CrashRecord c;
    telemetry::parseCrashFile("aiverse-crash 1\nsession 00000000deadbeef\ntype signal\nname SIGSEGV\nmessage bad /home/x/y.txt\n"
                              "uptime 12.5\nframe libgame.so+0x1234 _ZN4game4tickEv\nframe libc.so.6+0x29d90\n", c);
    AIVERSE_TEST_CHECK(c.type == "signal" && c.frames.size() == 2 && c.message == "bad y.txt" && c.uptimeSec == 12.5);
    s.addCrash(c);
    s.flush(t + 21);
    json::Value cr = json::parseOr(server.bodies.back());
    AIVERSE_TEST_CHECK(cr["kind"].str() == "crash" && cr["session"].str() == "00000000deadbeef");
    AIVERSE_TEST_CHECK(cr["crash"]["frames"].arr.size() == 2 && cr["crash"]["name"].str() == "SIGSEGV");
    AIVERSE_TEST_CHECK(telemetry::crashSignature(c) == "380c46fe185a03ca");   // same vector in tests/telemetry_server_test.py

    // a 4xx rejection is dropped, never retried forever
    server.reply = 400;
    s.addCrash(c);
    s.flush(t + 22);
    for (int i = 1; i <= 6; ++i) s.update(t + 22 + 0.1 * i, vitals);   // one request in flight at a time
    AIVERSE_TEST_CHECK(s.queuedFiles().empty());

    // offline for long: the queue keeps at most maxQueueFiles, oldest dropped
    server.reply = 0;
    for (int i = 0; i < 40; ++i) s.addCrash(c);
    AIVERSE_TEST_CHECK(s.queuedFiles().size() <= 32);

    // withdrawing consent deletes everything queued and the pending crash file
    std::ofstream(dir / telemetry::kCrashFileName) << "aiverse-crash 1\n";
    telemetry::setOptIn(false);
    AIVERSE_TEST_CHECK(s.queuedFiles().empty() && !fs::exists(dir / telemetry::kCrashFileName));
    AIVERSE_TEST_CHECK(!s.active());
    fs::remove_all(dir);
}

void noAllocFramePath() {
    // FrameHistogram is a fixed array: 10^6 frames, constant size
    telemetry::FrameHistogram h;
    for (int i = 0; i < 1000000; ++i) h.add(double(i % 400) * 0.1);
    AIVERSE_TEST_CHECK(h.count == 1000000 && sizeof(h) < 2000);
}

void vitals() {
    const auto m = platform::memoryVitals();
    const auto d = platform::deviceDescription();
#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
    AIVERSE_TEST_CHECK(m.rssMiB > 0);
    AIVERSE_TEST_CHECK(d.cpuCores > 0 && d.ramMiB > 0);
#endif
    std::cout << "vitals: rss " << m.rssMiB << " MiB, available " << m.availMiB << " MiB, cores " << d.cpuCores << ", ram " << d.ramMiB
              << " MiB, thermal " << int(platform::thermalState()) << "\n";
}

void crashRecordHelper() {
    const fs::path dir = freshDir("crashfile");
    const std::string file = (dir / telemetry::kCrashFileName).string();
    AIVERSE_TEST_CHECK(platform::writeCrashRecordForTests(file, "0123456789abcdef", "terminate", "uncaught exception", "boom at /tmp/x/y.cpp"));
    std::string text;
    AIVERSE_TEST_CHECK(platform::takePendingCrash(file, text));
    AIVERSE_TEST_CHECK(!fs::exists(file));
    telemetry::CrashRecord c;
    AIVERSE_TEST_CHECK(telemetry::parseCrashFile(text, c));
    AIVERSE_TEST_CHECK(c.session == "0123456789abcdef" && c.type == "terminate" && c.message == "boom at y.cpp");
    AIVERSE_TEST_CHECK(!c.frames.empty());
    for (const auto& f : c.frames) AIVERSE_TEST_CHECK(!telemetry::hasPath(f));
    fs::remove_all(dir);
}

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
__attribute__((noinline)) void crashHere(volatile int* p) { *p = 42; }

void realCrashInChild() {
    const fs::path dir = freshDir("crash");
    const std::string file = (dir / telemetry::kCrashFileName).string();
    const pid_t pid = fork();
    if (pid == 0) {
        // Sanitizers (ASan, TSan) install their own SIGSEGV handler, which the capture would chain to and which
        // reports and exits: start from the default action, so the child dies from SIGSEGV with or without them.
        std::signal(SIGSEGV, SIG_DFL);
        platform::installCrashCapture(file, "feedfacecafebeef");
        crashHere(reinterpret_cast<volatile int*>(std::getenv("AIVERSE_NEVER_SET_THIS")));
        _exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    AIVERSE_TEST_CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);   // the process still dies as before
    std::string text;
    AIVERSE_TEST_CHECK(platform::takePendingCrash(file, text));
    telemetry::CrashRecord c;
    AIVERSE_TEST_CHECK(telemetry::parseCrashFile(text, c));
    AIVERSE_TEST_CHECK(c.type == "signal" && c.name == "SIGSEGV" && c.session == "feedfacecafebeef");
    AIVERSE_TEST_CHECK(c.frames.size() >= 2);
    for (const auto& f : c.frames) AIVERSE_TEST_CHECK(!telemetry::hasPath(f) && f.find('+') != std::string::npos);
    std::cout << "captured crash, " << c.frames.size() << " frames, top: " << c.frames.front() << "\n";

    // uncaught exception -> terminate record (then SIGABRT, which must not overwrite it)
    const pid_t pid2 = fork();
    if (pid2 == 0) {
        platform::installCrashCapture(file, "feedfacecafebeef");
        [](const char* m) noexcept { std::rethrow_exception(std::make_exception_ptr(std::runtime_error(m))); }("level data missing");   // escapes noexcept: std::terminate
    }
    waitpid(pid2, &status, 0);
    AIVERSE_TEST_CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    AIVERSE_TEST_CHECK(platform::takePendingCrash(file, text));
    AIVERSE_TEST_CHECK(telemetry::parseCrashFile(text, c));
    AIVERSE_TEST_CHECK(c.type == "terminate" && c.message == "level data missing");
    fs::remove_all(dir);
}
#endif
}  // namespace

int main() {
    try {
        histogram();
        scrub();
        config();
        consentGate();
        reportsAndQueue();
        noAllocFramePath();
        vitals();
        crashRecordHelper();
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
        realCrashInChild();
#endif
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    std::cout << "device telemetry: OK\n";
    return 0;
}
