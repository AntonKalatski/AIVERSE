// Linux: speech-dispatcher through its `spd-say` client when installed (the voice Orca uses). No shell: the text is
// one argv entry. The Orca state is not queried (systemScreenReaderActive() == false).
#include "engine/platform/SystemSpeech.h"

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <string>
#include <vector>

extern char** environ;

namespace aiverse::platform {
namespace {
bool findSpdSay() {
    static const bool found = [] {
        const char* path = std::getenv("PATH");
        std::string p = path ? path : "/usr/bin:/bin";
        size_t a = 0;
        while (a <= p.size()) {
            const size_t b = p.find(':', a);
            const std::string dir = p.substr(a, b == std::string::npos ? std::string::npos : b - a);
            if (!dir.empty() && access((dir + "/spd-say").c_str(), X_OK) == 0) return true;
            if (b == std::string::npos) break;
            a = b + 1;
        }
        return false;
    }();
    return found;
}
bool run(std::vector<std::string> args, bool wait = false) {
    std::vector<char*> argv;
    for (auto& s : args) argv.push_back(s.data());
    argv.push_back(nullptr);
    // spd-say hands the text to the daemon and exits at once; only our own children are reaped (never waitpid(-1)).
    static std::vector<pid_t> running;
    for (auto it = running.begin(); it != running.end();) {
        int status = 0;
        if (waitpid(*it, &status, WNOHANG) != 0) it = running.erase(it); else ++it;
    }
    pid_t pid = 0;
    if (posix_spawnp(&pid, "spd-say", nullptr, nullptr, argv.data(), environ) != 0) return false;
    if (wait) { int status = 0; waitpid(pid, &status, 0); return true; }   // a cancel must land before the next line
    running.push_back(pid);
    return true;
}
} // namespace

bool systemSpeechAvailable() { return findSpdSay(); }
bool systemSpeak(const std::string& text, const std::string& lang, bool interrupt) {
    if (!findSpdSay() || text.empty()) return false;
    if (interrupt) run({"spd-say", "-C"}, true);
    std::vector<std::string> args{"spd-say"};
    if (!lang.empty()) { args.push_back("-l"); args.push_back(lang.substr(0, 2)); }
    args.push_back("--");
    args.push_back(text);
    return run(std::move(args));
}
void systemSpeechStop() { if (findSpdSay()) run({"spd-say", "-C"}); }
bool systemScreenReaderActive() { return false; }
} // namespace aiverse::platform
