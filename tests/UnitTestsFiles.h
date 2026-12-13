#pragma once
// aiverse_tests helpers: packaged content reader, temporary directories, environment variables.
#include "UnitTests.h"
#include "tools/branding/BrandImage.h"
#include "engine/i18n/Localization.h"
namespace {
// Content layout as packaged: "engine/..." from engine/assets, everything else from the game folder.
inline i18n::FileReader contentReader(const std::string& game) {
    return [game](const std::string& rel, std::string& out) {
        std::string path = rel.rfind("engine/", 0) == 0 ? std::string(AIVERSE_SOURCE_DIR) + "/engine/assets/" + rel.substr(7)
                                                         : std::string(AIVERSE_TEMPLATES_DIR) + "/" + game + "/" + rel;
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        std::stringstream ss; ss << f.rdbuf(); out = ss.str();
        return true;
    };
}
}
namespace {
namespace tfs = std::filesystem;

inline tfs::path testDir(const std::string& name) {
    tfs::path d = tfs::temp_directory_path() / ("aiverse_tests_" + name);
    std::error_code ec;
    tfs::remove_all(d, ec);
    tfs::create_directories(d);
    return d;
}
inline void writeFile(const tfs::path& p, const std::string& s) {
    tfs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << s;
}
inline bool havePython() {
#if defined(_WIN32)
    // the tests and the unpacker plugins run "python3", not the "py" launcher: probe what is actually run
    return std::system("python3 --version >NUL 2>&1") == 0;
#else
    return std::system("python3 --version >/dev/null 2>&1") == 0;
#endif
}
// python3 >= 3.8 (the Unity VFX importer needs it)
inline bool havePython38() {
    return std::system("python3 -c \"import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)\""
#if defined(_WIN32)
                       " >NUL 2>&1"
#else
                       " >/dev/null 2>&1"
#endif
                       ) == 0;
}
inline std::string le32(uint32_t v) { std::string s; for (int i = 0; i < 4; ++i) s += char(uint8_t(v >> (8 * i))); return s; }
} // namespace
static inline void setEnvVar(const char* k, const char* v) {
#if defined(_WIN32)
    _putenv_s(k, v);
#else
    setenv(k, v, 1);
#endif
}
