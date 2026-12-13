// The game wizard's agent step (WizardAgent.h).
#include "WizardAgent.h"
#include "ShellCommand.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include "GameWizardImpl.h"

#if !defined(_WIN32)
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <spawn.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace fs = std::filesystem;

namespace aiverse::editor {

namespace {

[[maybe_unused]] std::string q(const std::string& s) {
    std::string o = "'";
    for (char c : s) { if (c == '\'') o += "'\\''"; else o += c; }
    return o + "'";
}

// The user's login shell: GUI apps on macOS don't get the PATH where npm / brew put claude and codex.
[[maybe_unused]] std::string loginShell() {
    const char* s = std::getenv("SHELL");
    return s && *s ? s : "/bin/zsh";
}

// The CLI's absolute path. A GUI app on macOS starts with a short PATH (no npm / brew / ~/.local), so look in PATH,
// then where installers put claude / codex, then ask the user's shell (login + interactive: .zprofile and .zshrc).
std::string findCli(const std::string& name) {
#if defined(_WIN32)
    return shellRun("where " + name + " >NUL 2>NUL") == 0 ? name : std::string();
#else
    std::error_code ec;
    auto exe = [&](const fs::path& p) { return fs::is_regular_file(p, ec) && ::access(p.c_str(), X_OK) == 0; };
    if (const char* path = std::getenv("PATH")) {
        std::string ps = path;
        size_t a = 0;
        while (a <= ps.size()) {
            const size_t b = ps.find(':', a);
            const std::string d = ps.substr(a, b == std::string::npos ? std::string::npos : b - a);
            if (!d.empty() && exe(fs::path(d) / name)) return (fs::path(d) / name).string();
            if (b == std::string::npos) break;
            a = b + 1;
        }
    }
    const char* h = std::getenv("HOME");
    const fs::path home = h ? h : "/";
    std::vector<fs::path> dirs = {home / ".local/bin", home / ".claude/local", home / ".npm-global/bin", home / ".bun/bin",
                                  home / ".volta/bin", home / ".yarn/bin", "/opt/homebrew/bin", "/usr/local/bin", "/usr/bin"};
    for (auto it = fs::directory_iterator(home / ".nvm/versions/node", ec); !ec && it != fs::directory_iterator(); it.increment(ec))
        dirs.push_back(it->path() / "bin");
    for (auto& d : dirs) if (exe(d / name)) return (d / name).string();
    // CLIs that come inside the desktop apps: Claude Code in the Claude app's data folder (newest version), Codex in ChatGPT
    std::vector<fs::path> bundled;
    if (name == "claude") {
        std::vector<fs::path> found;
        for (auto v = fs::directory_iterator(home / "Library/Application Support/Claude/claude-code", ec); !ec && v != fs::directory_iterator(); v.increment(ec)) {
            std::error_code e2;
            for (auto h2 = fs::directory_iterator(v->path(), e2); !e2 && h2 != fs::directory_iterator(); h2.increment(e2))
                found.push_back(h2->path() / "claude.app/Contents/MacOS/claude");
        }
        std::sort(found.begin(), found.end());   // version folders: the newest last
        bundled.insert(bundled.end(), found.rbegin(), found.rend());
    } else if (name == "codex") {
        for (const fs::path& app : {fs::path("/Applications/ChatGPT.app"), home / "Applications/ChatGPT.app", fs::path("/Applications/Codex.app")}) {
            bundled.push_back(app / "Contents/Resources/codex-cli/CodexCLI.app/Contents/MacOS/codex");
            bundled.push_back(app / "Contents/Resources/codex-cli/bin/codex");
            bundled.push_back(app / "Contents/Resources/codex");
        }
    }
    for (auto& b : bundled) if (exe(b)) return b.string();
    FILE* p = popen((loginShell() + " -ilc " + q("command -v " + name) + " 2>/dev/null </dev/null").c_str(), "r");
    std::string out;
    if (p) { char buf[1024]; while (p && std::fgets(buf, sizeof buf, p)) out += buf; pclose(p); }
    size_t nl = out.rfind('/');                                   // the last line that is a path
    if (nl != std::string::npos) {
        const size_t a = out.rfind('\n', nl) == std::string::npos ? 0 : out.rfind('\n', nl) + 1;
        std::string path = out.substr(a);
        while (!path.empty() && (path.back() == '\n' || path.back() == '\r' || path.back() == ' ')) path.pop_back();
        if (exe(path)) return path;
    }
    return {};
#endif
}

[[maybe_unused]] std::string clip(const std::string& s, size_t n) {
    std::string o = wiz::utf8Prefix(s, n); // whole UTF-8 characters: agent text is often Cyrillic
    for (char& c : o) if (c == '\n' || c == '\r') c = ' ';
    return s.size() > n ? o + "…" : o;
}

} // namespace

std::string agentCliPath(const std::string& id) {
    if (id == "claude-code") return findCli("claude");
    if (id == "codex") return findCli("codex");
    return {};
}

bool agentClientCanRun(const std::string& id) { return !agentCliPath(id).empty(); }

std::string wizardAgentTask(const WizardSpec& s, const std::string& dir, const std::string& templ, const std::string& idea) {
    std::string t;
    t += "# Задание: игра «" + s.title + "» точно по описанию\n\n";
    t += "Ты делаешь игру в AIVERSE через MCP-инструменты aiverse (сервер aiversemcp). В редакторе уже открыт проект " + dir +
         " — все правки идут через инструменты и сразу видны в редакторе.\n\n";
    t += "Мастер «Сделать игру» собрал стартовый проект из шаблона `" + templ + "` (что сделано — WIZARD.md, прочитай через "
         "game_file_read). Шаблон — только точка старта. Цель: игра должна быть ровно такой, как в описании ниже — 1 в 1: каждый "
         "юнит, здание, ресурс, фракция, механика, правило, числа, карты, условия победы, сеттинг и названия. Всё лишнее из шаблона "
         "удали или переделай, всего недостающего добейся.\n\n";
    t += "## Как работать\n\n"
         "1. Прочитай справочники: rules_schema (формат правил), script_api (Lua), ui_api (экраны), gen_presets. Посмотри rules_list, "
         "game_file_read rules.json, WIZARD.md.\n"
         "2. Составь список всего, что есть в описании, и сверь с проектом.\n"
         "3. Типы, ресурсы, фракции, техи, победа, экономика — rules_merge / rules_set / rules_delete. Прежде чем писать свой Lua "
         "для механики, вызови rules_schema без пути и проверь, есть ли готовый блок данных; если есть — настрой его вместо Lua. "
         "Не знаешь, есть ли в движке готовая возможность, — вызови skill_intent словами из описания; если он пуст, вызови skill_list, "
         "сам выбери по списку подходящие скиллы (или реши, что их нет) и прочитай их через skill_read. "
         "Проверь, кем управляет блок: encounters (боссы с фазами и яростью) ведёт только юнитов игроков-монстров (\"monsters\": true) "
         "и нейтральных крипов (владелец 255) — для босса-противника добавь такого игрока или крипа; фазы юнита, которого нанимает "
         "сам игрок, делай в Lua. "
         "Механики, которых нет в блоках данных — Lua: script_write {register: true} + script_check (в симуляции только целые и "
         "fx(), без float).\n"
         "4. Карты — map_new / map_generate / entity_place / player_set / map_save {addToGame: true}; уровни мастера — "
         "maps/wiz_level_*.json (генерируются по `generate`; поменяй пресет, если нужно), обучение — maps/wiz_tutorial.json.\n"
         "5. Проверяй всё: rules_lint, map_validate, match_run на каждой карте (матч должен заканчиваться), balance_* для баланса.\n"
         "6. Не ломай то, что сделал мастер, а приведи под новую игру:\n"
         "   - обучение: scripts/wizard/tutorial_steps.lua — шаги ссылаются на id типов и команды; формат описан в начале "
         "scripts/wizard/tutorial.lua; тексты шагов — lang/*.json `wiz.tut.<id>`;\n"
         "   - подсказки: scripts/wizard/hints_config.lua (`wiz.hint.*`);\n"
         "   - мета: ui/wizard.json (валюты, уровни, награды, улучшения: stat maxHp / damage / speed, resource), "
         "scripts/wizard/meta_config.lua, ui/shop.json, ui/profile.json;\n"
         "   - тексты: lang/<язык>.json — имена всех типов (`type.<id>`), ресурсов (`resource.<id>`), карт, `game.name` на всех языках игры (";
    for (size_t i = 0; i < s.languages.size(); ++i) t += (i ? ", " : "") + s.languages[i];
    t += ").\n"
         "7. Меняй только данные игры, никогда код движка.\n"
         "   Для дальних статических стен и декора рассмотри geometry_proxy_bake (plane/box с запечёнными текстурами), проверь проёмы и косые ракурсы, затем geometry_proxy_lod или instance.proxy. "
         "   Для тяжёлой геометрии вызови geometry_catalog и geometry_analyze. Сам выбери view.geometry через geometry_policy_set: "
         "кластеры для крупных статических мешей, occlusion для закрытого окружения; сохраняй instancing для толп. "
         "HLOD задавай через geometry_scene_set только для статического декора, не юнитов и разрушаемых зданий. "
         "Проверь близкую/дальнюю камеры, отверстия, тени и целевую платформу; не включай всё без измерений.\n"
         "8. В конце допиши в WIZARD.md раздел «## Агент: что сделано» (game_file_write): что из описания реализовано, что "
         "реализовано приближённо и почему, чего нет. Ответь тем же кратким итогом по-русски.\n\n";
    if (!s.metaIdea.empty())
        t += "## Пожелания к мете (как дал пользователь)\n\nСделай мету такой: меню, прогрессия, награды, магазин, события — всё из этого "
             "списка, на основе ui/wizard.json, ui/wizard_meta.lua, ui/screens/*.rml, ui/shop.json, ui/profile.json (экраны — RmlUi + Lua, "
             "справка ui_api; проверка ui_validate и ui_preview). Чего нет в наборе мастера — добавь своими экранами и Lua.\n\n" + s.metaIdea + "\n\n";
    t += "## Описание игры (как дал пользователь)\n\n";
    t += idea.empty() ? std::string("(описания нет — сделай цельную игру на основе шаблона и названия «" + s.title + "»)\n") : idea + "\n";
    return t;
}

AgentRun::~AgentRun() {
    if (running_) stop();
    if (thread_.joinable()) thread_.join();
    if (stopTimer_.joinable()) stopTimer_.join();
}

bool AgentRun::start(const std::string& clientId, const std::string& dir, const std::string& taskFile, const std::string& logFile, std::string* err,
                     const std::string& extraArgs) {
#if defined(_WIN32)
    if (err) *err = "запуск агента из редактора на Windows пока не поддержан: скопируйте задание в клиент";
    (void)clientId; (void)dir; (void)taskFile; (void)logFile; (void)extraArgs;
    return false;
#else
    if (running_) { if (err) *err = "агент уже работает"; return false; }
    if (thread_.joinable()) thread_.join();
    if (stopTimer_.joinable()) stopTimer_.join();
    const std::string cli = agentCliPath(clientId);
    if (cli.empty()) { if (err) *err = std::string(clientId == "codex" ? "codex" : "claude") + " не найден: установите CLI или скопируйте задание"; return false; }
    // the CLI's own folder first in PATH: npm-installed CLIs start through `env node`, which lives next to them
    const std::string pathPrefix = "PATH=" + q(fs::path(cli).parent_path().string()) + ":\"$PATH\" ";
    std::string inner;
    if (clientId == "claude-code")
        inner = pathPrefix + q(cli) + " -p --output-format stream-json --verbose --allowedTools mcp__aiverse --max-turns 400 " + extraArgs + " < " + q(taskFile);
    else if (clientId == "codex")
        inner = pathPrefix + q(cli) + " exec --skip-git-repo-check --sandbox read-only --ephemeral --json " + extraArgs + " - < " + q(taskFile);
    else { if (err) *err = "этот клиент нельзя запустить из редактора: скопируйте задание"; return false; }
    const std::string cmd = "cd " + q(dir) + " && exec " + q(loginShell()) + " -lc " + q(inner);
    char shell[] = "/bin/sh", option[] = "-c";
    char* argv[] = {shell, option, const_cast<char*>(cmd.c_str()), nullptr};
    int output[2];
    if (::pipe(output) != 0) { if (err) *err = std::strerror(errno); return false; }
    if (fcntl(output[0], F_SETFD, FD_CLOEXEC) < 0 || fcntl(output[1], F_SETFD, FD_CLOEXEC) < 0) {
        if (err) *err = std::strerror(errno);
        ::close(output[0]); ::close(output[1]);
        return false;
    }
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    int status = posix_spawn_file_actions_init(&actions);
    const bool actionsReady = status == 0;
    if (!status) status = posix_spawnattr_init(&attributes);
    const bool attributesReady = status == 0;
    if (!status) status = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    if (!status) status = posix_spawnattr_setpgroup(&attributes, 0);
    if (!status) status = posix_spawn_file_actions_addclose(&actions, output[0]);
    if (!status) status = posix_spawn_file_actions_adddup2(&actions, output[1], STDOUT_FILENO);
    if (!status) status = posix_spawn_file_actions_adddup2(&actions, output[1], STDERR_FILENO);
    if (!status) status = posix_spawn_file_actions_addclose(&actions, output[1]);
    pid_t child = -1;
    if (!status) status = ::posix_spawn(&child, shell, &actions, &attributes, argv, environ);
    if (attributesReady) posix_spawnattr_destroy(&attributes);
    if (actionsReady) posix_spawn_file_actions_destroy(&actions);
    ::close(output[1]);
    if (status) {
        ::close(output[0]);
        if (err) *err = std::strerror(status);
        return false;
    }
    client_ = clientId;
    {
        std::lock_guard<std::mutex> lk(m_);
        childPid_ = child;
        lines_.clear(); taken_ = 0; result_.clear(); session_.clear();
    }
    tools_ = 0; rc_ = 0;
    started_ = true;
    running_ = true;
    try {
        thread_ = std::thread(&AgentRun::reader, this, output[0], logFile);
    } catch (const std::system_error& error) {
        ::close(output[0]);
        ::kill(-child, SIGKILL);
        while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
        childPid_ = -1; running_ = false; started_ = false;
        if (err) *err = error.what();
        return false;
    }
    return true;
#endif
}

void AgentRun::add(const std::string& line) {
    std::lock_guard<std::mutex> lk(m_);
    lines_.push_back(line);
    if (lines_.size() > 4000) { lines_.erase(lines_.begin(), lines_.begin() + 1000); taken_ = taken_ > 1000 ? taken_ - 1000 : 0; }
}

void AgentRun::reader(int output, std::string logFile) {
#if !defined(_WIN32)
    std::ofstream lf(logFile);
    FILE* p = fdopen(output, "r");
    if (!p) { ::close(output); std::lock_guard<std::mutex> lock(m_); ::kill(-childPid_, SIGKILL); }
    std::string line;
    char buf[4096];
    while (p && std::fgets(buf, sizeof buf, p)) {
        line += buf;
        if (line.back() != '\n' && !std::feof(p) && line.size() < (1u << 20)) continue;
        lf << line; lf.flush();
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
        // Claude Code stream-json: assistant messages (text, tool_use), the final result
        if (client_ == "claude-code" && !line.empty() && line[0] == '{') {
            try {
                Json j = Json::parse(line);
                const std::string type = j.getStr("type");
                if (!j.getStr("session_id").empty()) { std::lock_guard<std::mutex> lk(m_); session_ = j.getStr("session_id"); }
                if (type == "assistant") {
                    for (auto& c : j["message"]["content"].items()) {
                        if (c.getStr("type") == "text" && !c.getStr("text").empty()) add(clip(c.getStr("text"), 300));
                        else if (c.getStr("type") == "tool_use") {
                            ++tools_;
                            std::string name = c.getStr("name");
                            if (name.rfind("mcp__aiverse__", 0) == 0) name = name.substr(16);
                            add("→ " + name + " " + clip(c["input"].dump(0), 120));
                        }
                    }
                } else if (type == "result") {
                    std::lock_guard<std::mutex> lk(m_);
                    result_ = j.getStr("result");
                    if (j.getBool("is_error")) lines_.push_back("ошибка агента: " + clip(result_, 400));
                }
            } catch (...) { add(clip(line, 300)); }
        } else if (client_ == "codex" && !line.empty() && line[0] == '{') {
            try {
                const auto event = Json::parse(line);
                const auto type = event.getStr("type");
                const auto& item = event["item"];
                if (type == "item.completed" && item.getStr("type") == "agent_message") {
                    const auto text = item.getStr("text");
                    add(clip(text, 300));
                    std::lock_guard<std::mutex> lock(m_);
                    result_ = text;
                } else if (type == "item.started" && item.getStr("type") == "mcp_tool_call") {
                    ++tools_;
                    add("→ " + item.getStr("tool"));
                } else if (type == "error" || type == "turn.failed") {
                    add("ошибка агента: " + clip(type == "error" ? event.getStr("message") : event["error"].getStr("message"), 400));
                }
            } catch (...) { add(clip(line, 300)); }
        } else if (!line.empty()) {
            add(clip(line, 300));
        }
        line.clear();
    }
    if (p) fclose(p);
    bool stopped = false;
    // Keep the leader waitable until the stop timer and reader agree on ownership.
    siginfo_t info{};
    while (waitid(P_PID, childPid_, &info, WEXITED | WNOWAIT) < 0 && errno == EINTR) {}
    {
        std::lock_guard<std::mutex> lock(m_);
        stopped = stopTimer_.joinable();
        if (stopped) ::kill(-childPid_, SIGKILL);
        int status = 0;
        int waited;
        do { waited = waitpid(childPid_, &status, 0); } while (waited < 0 && errno == EINTR);
        rc_ = waited < 0 ? -1 : WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        childPid_ = -1;
    }
    finishedCv_.notify_all();
    if (stopped) add("Stopped by user");
    else add(rc_ == 0 ? "агент закончил" : "ошибка агента: код " + std::to_string(int(rc_)));
    running_ = false;
#else
    (void)output; (void)logFile;
#endif
}

void AgentRun::stop() {
#if !defined(_WIN32)
    std::lock_guard<std::mutex> lock(m_);
    if (childPid_ <= 0 || stopTimer_.joinable()) return;
    ::kill(-childPid_, SIGTERM);
    try {
        stopTimer_ = std::thread([this] {
            std::unique_lock<std::mutex> wait(m_);
            if (!finishedCv_.wait_for(wait, std::chrono::seconds(1), [this] { return childPid_ <= 0; }))
                ::kill(-childPid_, SIGKILL);
        });
    } catch (const std::system_error&) {
        ::kill(-childPid_, SIGKILL);
    }
#endif
}

std::vector<std::string> AgentRun::takeLines() {
    std::lock_guard<std::mutex> lk(m_);
    std::vector<std::string> out(lines_.begin() + long(std::min(taken_, lines_.size())), lines_.end());
    taken_ = lines_.size();
    return out;
}

std::vector<std::string> AgentRun::lastLines(size_t n) {
    std::lock_guard<std::mutex> lk(m_);
    const size_t a = lines_.size() > n ? lines_.size() - n : 0;
    return std::vector<std::string>(lines_.begin() + long(a), lines_.end());
}

std::string AgentRun::result() { std::lock_guard<std::mutex> lk(m_); return result_; }
std::string AgentRun::sessionId() { std::lock_guard<std::mutex> lk(m_); return session_; }

} // namespace aiverse::editor
