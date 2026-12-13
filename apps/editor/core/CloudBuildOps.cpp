#include "CloudBuildOps.h"
#include "PackageTool.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#if !defined(_WIN32)
#include <sys/stat.h>
#endif

namespace fs = std::filesystem;

namespace aiverse::editor {

namespace {
constexpr const char* kScript = "tools/cloudbuild/cloud_build.py";
const char* const kPlatforms[] = {"windows", "linux", "android", "macos", "ios", "web"};

std::string quoteArg(const std::string& s) {
    if (s.find_first_of("\r\n") != std::string::npos) throw std::runtime_error("newline in argument");
#if defined(_WIN32)
    if (s.find_first_of("\"%!^&|<>") != std::string::npos) throw std::runtime_error("unsupported shell character in argument");
    return "\"" + s + "\"";
#else
    std::string o = "'";
    for (char c : s) o += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return o + "'";
#endif
}

std::string python() {
    const char* env = std::getenv("AIVERSE_PYTHON");
    if (env && *env) return env;
#if defined(_WIN32)
    return "python";
#else
    return "python3";
#endif
}

std::string projectDir(Workspace& ws) {
    if (ws.project.dir.empty()) throw std::runtime_error("no game is open");
    return ws.project.dir;
}

// A secret never goes on a command line: it is written to a private temp file that cloud_build.py reads and deletes.
std::string privateTempFile(const std::string& value) {
    static std::atomic<unsigned> counter{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path p = fs::temp_directory_path() / ("aiverse-cloud-" + std::to_string(stamp) + "-" + std::to_string(counter++) + ".txt");
    {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        if (!f) throw std::runtime_error("cannot write a temp file");
#if !defined(_WIN32)
        ::chmod(p.string().c_str(), S_IRUSR | S_IWUSR);
#endif
        f << value;
    }
    return p.string();
}

void background(Workspace& ws, const std::vector<std::string>& args, const std::string& shown, const std::string& label) {
    if (ws.building()) throw std::runtime_error("another build or download is running (build_status, build_cancel)");
    const auto script = fs::absolute(fs::path(ws.engineDir) / kScript);
    if (!fs::is_regular_file(script)) throw std::runtime_error(std::string(kScript) + " not found in the engine directory");
    std::string cmd = quoteArg(python()) + " " + quoteArg(script.string());
    for (const auto& a : args) cmd += " " + quoteArg(a);
    ws.startCommand(cmd, shown, label);
}

Json ok(const std::string& summary) {
    Json r = Json::object();
    r.set("ok", Json::fromBool(true));
    r.set("summary", Json::string(summary));
    return r;
}

std::string runId(const Json& p) {
    const int64_t id = p.getInt("runId");
    if (id <= 0) throw std::runtime_error("runId is required (cloud_build_start / cloud_build_runs)");
    return std::to_string(id);
}
} // namespace

Json cloudBuildTool(const std::string& engineDir, const std::vector<std::string>& args) {
    return runPythonJsonTool(engineDir, kScript, args);
}

std::string cloudBuildPlatforms(const Json& value) {
    std::vector<std::string> words;
    auto addWords = [&words](const std::string& text) {
        std::string cur;
        for (char c : text + ",") {
            if (c == ',' || c == ' ' || c == ';') { if (!cur.empty()) words.push_back(cur); cur.clear(); }
            else cur += char(std::tolower(static_cast<unsigned char>(c)));
        }
    };
    if (value.isArray()) for (const auto& v : value.items()) addWords(v.str());
    else addWords(value.str());
    if (words.empty()) return "all";
    std::string out;
    for (const auto& w : words) {
        if (w == "all") return "all";
        bool known = false;
        for (const char* k : kPlatforms) known = known || w == k;
        if (!known) throw std::runtime_error("unknown platform " + w + " (windows, linux, android, macos, ios, web or all)");
        out += (out.empty() ? "" : ",") + w;
    }
    return out;
}

void registerCloudBuildOps(Workspace& ws) {
    Workspace* w = &ws;
    auto add = [&ws](const char* name, const char* desc, const char* schema, Workspace::OpFn fn) {
        ws.registerOp({name, desc, Json::parse(schema), std::move(fn), false});
    };
    add("cloud_build_check",
        "Cloud build readiness of the open game (GitHub Actions in the game's own repository; their minutes, no AIVERSE servers): "
        "GitHub CLI and sign-in, Git repository (owner/repo, branch, unpushed commits, uncommitted files), whether "
        ".github/workflows/aiverse-build.yml is on the default branch, public/private (minutes), signing secrets per platform "
        "(names only) and problems to fix. Start here; see docs/cloud-build.md.",
        R"({"properties": {}})",
        [w](const Json&) { return cloudBuildTool(w->engineDir, {"check", "--project", projectDir(*w)}); });
    add("cloud_build_setup",
        "Write .github/workflows/aiverse-build.yml (calls the engine's reusable game-build.yml) into the game's Git repository and "
        "add Builds/ to .gitignore. Does not commit: cloud_build_push does, after the user agrees. engineRef pins the engine "
        "workflow version (default v<engine version> when that tag has it, else main); runners maps a platform to runs-on of "
        "the user's own runner, e.g. {\"macos\": [\"self-hosted\", \"macOS\"]}.",
        R"({"properties": {"engineRef": {"type": "string"}, "runners": {"type": "object"}, "force": {"type": "boolean"}}})",
        [w](const Json& p) {
            std::vector<std::string> a{"setup", "--project", projectDir(*w)};
            if (p.has("engineRef")) { a.push_back("--engine-ref"); a.push_back(p.getStr("engineRef")); }
            if (p.has("runners")) { a.push_back("--runners"); a.push_back(p["runners"].dump(0)); }
            if (p.getBool("force")) a.push_back("--force");
            return cloudBuildTool(w->engineDir, a);
        });
    add("cloud_build_push",
        "Commit ONLY .github/workflows/aiverse-build.yml and .gitignore and push the current branch (refused when other files "
        "are staged). Pushes to the user's repository: ask first.",
        R"({"properties": {"message": {"type": "string"}}})",
        [w](const Json& p) {
            std::vector<std::string> a{"push", "--project", projectDir(*w)};
            if (p.has("message")) { a.push_back("--message"); a.push_back(p.getStr("message")); }
            return cloudBuildTool(w->engineDir, a);
        });
    add("cloud_build_start",
        "Start a cloud build of the pushed state of the current branch (or ref) on GitHub Actions: platforms (array or "
        "comma list of windows, linux, android, macos, ios, web; default all), config Release|Debug, engineRef (engine tag/"
        "commit; default the project's .aiverse version), protect (Release-only protected build, game.json protection), "
        "testflight (upload the signed iOS build). Refused while local commits are unpushed. Returns runId and url; then poll "
        "cloud_build_status. macOS/iOS minutes count x10 on private repositories.",
        R"({"properties": {"platforms": {"type": ["array", "string"], "items": {"type": "string"}}, "config": {"type": "string", "enum": ["Release", "Debug"]}, "ref": {"type": "string"}, "engineRef": {"type": "string"}, "protect": {"type": "boolean"}, "testflight": {"type": "boolean"}}})",
        [w](const Json& p) {
            std::vector<std::string> a{"start", "--project", projectDir(*w), "--platforms", cloudBuildPlatforms(p["platforms"]),
                                       "--config", p.getStr("config", "Release")};
            if (p.has("ref")) { a.push_back("--ref"); a.push_back(p.getStr("ref")); }
            if (p.has("engineRef")) { a.push_back("--engine-ref"); a.push_back(p.getStr("engineRef")); }
            if (p.getBool("protect")) a.push_back("--protect");
            if (p.getBool("testflight")) a.push_back("--testflight");
            return cloudBuildTool(w->engineDir, a);
        });
    add("cloud_build_runs", "Recent cloud builds of the open game: runId, title, status, conclusion, branch, commit, url, platforms.",
        R"({"properties": {"limit": {"type": "integer"}}})",
        [w](const Json& p) {
            return cloudBuildTool(w->engineDir, {"runs", "--project", projectDir(*w), "--limit", std::to_string(p.getInt("limit", 10))});
        });
    add("cloud_build_status",
        "Progress of a cloud build: per platform state (queued, running, success, failure, cancelled, skipped), current step, "
        "progress 0..1, job url, seconds, warnings (unsigned, debug key, ...) and errors; artifacts with sizes; runner minutes "
        "and what they would bill on a private repository; downloaded true once cloud_build_download saved it.",
        R"({"properties": {"runId": {"type": "integer"}}, "required": ["runId"]})",
        [w](const Json& p) { return cloudBuildTool(w->engineDir, {"status", "--project", projectDir(*w), "--run", runId(p)}); });
    add("cloud_build_cancel", "Cancel a running cloud build.", R"({"properties": {"runId": {"type": "integer"}}, "required": ["runId"]})",
        [w](const Json& p) { return cloudBuildTool(w->engineDir, {"cancel", "--project", projectDir(*w), "--run", runId(p)}); });
    add("cloud_build_download",
        "Download a finished cloud build's artifacts into <game>/Builds/cloud/<runId>/<platform>/ (apple = macOS and iOS) in the "
        "background; poll build_status. Protected online-key builds also get protected-keys/ (upload to the key server, never ship).",
        R"({"properties": {"runId": {"type": "integer"}, "platforms": {"type": ["array", "string"], "items": {"type": "string"}}}, "required": ["runId"]})",
        [w](const Json& p) {
            std::vector<std::string> a{"download", "--project", projectDir(*w), "--run", runId(p)};
            if (p.has("platforms")) { a.push_back("--platforms"); a.push_back(cloudBuildPlatforms(p["platforms"])); }
            background(*w, a, "Downloading cloud build " + runId(p), "cloud-download");
            return ok("Скачивание облачной сборки " + runId(p) + " запущено (build_status — ход)");
        });
    add("cloud_build_secrets",
        "Signing secrets of the game's repository by name (values are never readable): per platform signed or what is missing and "
        "what the build is without them (debug-key APK, ad-hoc .app, unsigned .exe, iOS Simulator app instead of .ipa).",
        R"({"properties": {}})",
        [w](const Json&) { return cloudBuildTool(w->engineDir, {"secrets", "--project", projectDir(*w)}); });
    add("cloud_build_secret_set",
        "Set one signing secret of the game's repository (GitHub encrypts it; it is never shown again): name one of "
        "ANDROID_KEYSTORE_BASE64, ANDROID_KEYSTORE_PASSWORD, ANDROID_KEY_ALIAS, ANDROID_KEY_PASSWORD, APPLE_TEAM_ID, ASC_KEY_ID, "
        "ASC_ISSUER_ID, ASC_KEY_P8_BASE64, MACOS_CERT_P12_BASE64, MACOS_CERT_PASSWORD, WINDOWS_CERT_PFX_BASE64, WINDOWS_CERT_PASSWORD. "
        "value (text) or file (absolute path of a .p8/.p12/.pfx/.jks; base64-encoded for *_BASE64).",
        R"({"properties": {"name": {"type": "string"}, "value": {"type": "string"}, "file": {"type": "string"}}, "required": ["name"]})",
        [w](const Json& p) {
            std::vector<std::string> a{"secret-set", "--project", projectDir(*w), "--name", p.getStr("name")};
            if (p.has("value") == p.has("file")) throw std::runtime_error("give value or file");
            if (p.has("file")) { a.push_back("--file"); a.push_back(p.getStr("file")); }
            else { a.push_back("--value-file"); a.push_back(privateTempFile(p.getStr("value"))); }
            return cloudBuildTool(w->engineDir, a);
        });
    add("cloud_build_android_keystore",
        "Create a new Android release keystore (RSA 2048, kept in ~/.aiverse/keystores; back it up: Google Play needs the same key "
        "for every update) and set the four ANDROID_* secrets. password at least 6 characters; dname optional (CN=..., O=...).",
        R"({"properties": {"alias": {"type": "string"}, "password": {"type": "string"}, "dname": {"type": "string"}}, "required": ["alias", "password"]})",
        [w](const Json& p) {
            std::vector<std::string> a{"android-keystore", "--project", projectDir(*w), "--alias", p.getStr("alias"),
                                       "--password-file", privateTempFile(p.getStr("password"))};
            if (p.has("dname")) { a.push_back("--dname"); a.push_back(p.getStr("dname")); }
            return cloudBuildTool(w->engineDir, a);
        });
    add("cloud_build_login",
        "Sign the GitHub CLI in: token (a personal access token with repo and workflow scopes) signs in at once; without it the "
        "browser flow runs in the background and the build log shows the one-time code to enter at github.com/login/device.",
        R"({"properties": {"token": {"type": "string"}}})",
        [w](const Json& p) {
            if (p.has("token")) return cloudBuildTool(w->engineDir, {"login", "--token-file", privateTempFile(p.getStr("token"))});
            background(*w, {"login"}, "GitHub sign-in: enter the code below at https://github.com/login/device", "cloud-login");
            return ok("Вход в GitHub: код в журнале сборки (build_status)");
        });
    add("cloud_build_install_gh", "Download the GitHub CLI into ~/.aiverse/toolchains/gh in the background (build_status).",
        R"({"properties": {}})",
        [w](const Json&) {
            background(*w, {"install-gh"}, "Installing the GitHub CLI", "cloud-install-gh");
            return ok("Установка GitHub CLI запущена (build_status)");
        });
}

} // namespace aiverse::editor
