// VOCE S5: Linux system voice backend (engine/platform/speech/SystemSpeechLinux.cpp) against a fake spd-say that
// records its argv: no shell, the text is one argument, interrupt cancels first, language goes to -l.
#include "engine/platform/SystemSpeech.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

int main() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("aiverse_spd_" + std::to_string(::getpid()));
    fs::create_directories(dir);
    const fs::path log = dir / "log.txt";
    {
        std::ofstream s(dir / "spd-say");
        s << "#!/bin/sh\nl=''\nfor a in \"$@\"; do l=\"$l[$a]\"; done\necho \"$l\" >> '" << log.string() << "'\n";
    }
    fs::permissions(dir / "spd-say", fs::perms::owner_all);
    setenv("PATH", dir.c_str(), 1);
    using namespace aiverse::platform;
    CHECK(systemSpeechAvailable());
    CHECK(!systemScreenReaderActive());
    CHECK(systemSpeak("Привет; rm -rf / $(x)", "ru-RU", false));
    CHECK(systemSpeak("Next", "", true));
    CHECK(!systemSpeak("", "en", false));
    std::string text;
    for (int i = 0; i < 50; ++i) {   // the fake runs asynchronously
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::ifstream f(log); std::stringstream ss; ss << f.rdbuf(); text = ss.str();
        if (std::count(text.begin(), text.end(), '\n') >= 3) break;
    }
    std::printf("%s", text.c_str());
    CHECK(text.find("[-l][ru][--][Привет; rm -rf / $(x)]\n") != std::string::npos);
    const size_t cancel = text.find("[-C]\n"), next = text.find("[--][Next]\n");
    CHECK(cancel != std::string::npos && next != std::string::npos && cancel < next);   // cancel lands first
    fs::remove_all(dir);
    std::printf("system speech linux tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
