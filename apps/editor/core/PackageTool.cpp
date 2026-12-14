#include "PackageTool.h"
#include "ShellCommand.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>

namespace aiverse::editor {
namespace {
std::string quote(const std::string& value) {
    if (value.find_first_of("\r\n") != std::string::npos) throw std::runtime_error("newline in command argument");
#if defined(_WIN32)
    if (value.find_first_of("\"%!") != std::string::npos) throw std::runtime_error("unsupported shell characters in argument");
    return "\"" + value + "\"";
#else
    std::string out = "'";
    for (char c : value) out += c == '\'' ? "'\\''" : std::string(1, c);
    return out + "'";
#endif
}
} // namespace

Json runPackageTool(const std::string& engineDir, const std::vector<std::string>& args) {
    return runPythonJsonTool(engineDir, "tools/pkg/aiverse_pkg.py", args);
}

Json runPythonJsonTool(const std::string& engineDir, const std::string& relativeScript, const std::vector<std::string>& args) {
    const auto script = std::filesystem::path(engineDir) / relativeScript;
    if (!std::filesystem::exists(script)) throw std::runtime_error(relativeScript + " not found in the engine directory");
    const char* python = std::getenv("AIVERSE_PYTHON");
#if defined(_WIN32)
    if (!python) python = "python";
#else
    if (!python) python = "python3";
#endif
    std::string cmd = quote(python) + " " + quote(script.string()) + " --json";
    for (const auto& a : args) cmd += " " + quote(a);
    // stderr goes to a temporary file: a Python that dies before printing JSON (missing module, old interpreter)
    // then reports its traceback instead of an empty response.
    std::error_code ec;
    std::filesystem::path errFile;
    {
        std::random_device rd;
        const auto dir = std::filesystem::temp_directory_path(ec);
        if (!ec) errFile = dir / ("aiverse-python-" + std::to_string(rd()) + "-" + std::to_string(rd()) + ".err");
    }
    std::string errTarget;
    try { if (!errFile.empty()) errTarget = quote(errFile.string()); } catch (const std::exception&) { errFile.clear(); }
#if defined(_WIN32)
    cmd = "\"" + cmd + " 2>" + (errTarget.empty() ? std::string("NUL") : errTarget) + "\"";
    FILE* pipe = shellOpen(cmd);
#else
    cmd += " 2>" + (errTarget.empty() ? std::string("/dev/null") : errTarget);
    FILE* pipe = popen(cmd.c_str(), "r");
#endif
    if (!pipe) throw std::runtime_error("cannot launch Python (set AIVERSE_PYTHON)");
    std::string output;
    char buffer[4096];
    while (size_t n = std::fread(buffer, 1, sizeof buffer, pipe)) output.append(buffer, n);
#if defined(_WIN32)
    shellClose(pipe);
#else
    pclose(pipe);
#endif
    std::string errors;
    if (!errFile.empty()) {
        std::ifstream in(errFile, std::ios::binary);
        std::ostringstream text; text << in.rdbuf();
        errors = text.str();
        in.close();
        std::filesystem::remove(errFile, ec);
    }
    Json r;
    try { r = Json::parse(output); }
    catch (const std::exception&) {
        // Tracebacks name local folders: show them relative to the engine folder and the home folder.
        const auto scrub = [&errors](const std::string& prefix, const std::string& name) {
            if (prefix.size() < 2) return;
            for (auto at = errors.find(prefix); at != std::string::npos; at = errors.find(prefix, at + name.size()))
                errors.replace(at, prefix.size(), name);
        };
        scrub(std::filesystem::path(engineDir).string(), "$ENGINE");
        if (const char* home = std::getenv(
#if defined(_WIN32)
                "USERPROFILE"
#else
                "HOME"
#endif
            )) scrub(home, "~");
        const auto tail = errors.size() > 1500 ? errors.substr(errors.size() - 1500) : errors;
        throw std::runtime_error(relativeScript + ": invalid Python response " + output.substr(0, 2000)
            + (tail.empty() ? std::string(output.empty() ? "(no output; check that " + std::string(python) + " runs)" : "") : " " + tail));
    }
    if (r.has("error")) throw std::runtime_error(r["error"].str(relativeScript + " failed"));
    return r["result"];
}

} // namespace aiverse::editor
