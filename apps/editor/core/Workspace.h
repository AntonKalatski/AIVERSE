// Editor core shared by the editor GUI and the MCP server: the open game project (manifest +
// rules), the open map, and a registry of named operations with JSON parameters. Every edit an
// agent makes goes through `call()`, so the GUI shows it live, records it in the activity feed and
// in undo history. No UI or rendering in here.
#pragma once
#include "engine/platform/TemplatesDir.h"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <mutex>
#include <memory>
#include "engine/buildings/BuildingGraphMonitor.h"
#include <stdexcept>
#include <utility>
#include <optional>
#include <thread>
#include <map>
#include <string>
#include <vector>
#include "MapDoc.h"
#include "ProjectHistory.h"
#include "engine/data/Json.h"
#include "engine/game/GameData.h"
#include "engine/data/JsonCompose.h"

namespace aiverse::editor {

struct GameInfo { std::string id, dir, name; int maps = 0; };

struct Project {
    std::string dir;              // folder with game.json
    std::string file;             // <dir>/<Title>.aiverse (ProjectFile.h); "" for engine templates without one
    Json manifest = Json::object();
    Json rulesJson = Json::object();   // rules.json with its includes merged; "extends" kept as written
    JsonOrigin rulesOrigin;            // which file each part came from (saveRules writes it back there)
    // Exact on-disk bytes, separate from normalized splitComposed comparison text.
    std::map<size_t,std::string> savedRulesText;
    std::optional<std::string> savedManifestText;
    game::Rules rules;
    std::string rulesError;       // last loader error (rules stay usable from the previous good state)
    bool rulesDirty = false, manifestDirty = false;

    bool load(const std::string& dir, std::string* err);
    bool saveRules(std::string* err,const std::string& historyLabel={},const ProjectFileEdit* newFile=nullptr);
    bool saveManifest(std::string* err,const std::string& historyLabel={});
    // Detached owner: prepare both dirty documents and the history checkpoint.
    // The caller publishes the returned existing-file plan before swapping owners.
    std::vector<ProjectFileEdit> stageDirtySave();
    Json historyStatus() const;
    bool historyStep(bool redo,const std::string& expectedVersion,std::string* err);
    // Validate and advance a detached Project copy without writing any file.
    std::vector<ProjectFileEdit> stageHistoryStep(bool redo);
    ProjectHistory documentHistory;
    std::optional<std::string> savedHistoryCheckpoint;
    std::string historyPersistenceWarning;
    bool historyRequiresReload=false;
    void applyHistoryTransaction(const std::vector<ProjectFileEdit>& edits,ProjectHistory next);
    std::string historyVersion() const;
    std::string rulesPath() const;
    std::vector<std::string> rulesFiles() const;   // rules.json + included files (relative to dir)
    // Legacy simulation host (game.json "module": rts | fps | voxel | genres | strategic). The hosts are being
    // merged into one simulation (docs/no-genre-split-audit.md G1): never branch a feature on the host or on a
    // genre; ask for the capability the code needs instead (below), and widen that capability, not the branch.
    std::string hostId() const { return manifest.getStr("module", "game"); }
    // Capabilities (G2). Each says what the open project's data and host can do today.
    // Map kind is a property of the document (MapDoc data.worldSpace), never of the project.
    // game.json "module": "actor": Play runs the actor-session client (separate process) and the rules are the
    // actor-session config (rules "actor"), not game::Rules.
    bool actorSession() const { return hostId() == "actor"; }
    bool reloadRules();           // parse rulesJson -> rules; false keeps the previous rules
    // rulesJson + the game's scripts embedded for a simulation of `map` (ScriptOps.cpp; missing files are
    // left out and reported by the script engine)
    Json simRules(const Json& map) const;
};

// What changed, so views can fly the camera there and flash it.
struct Change {
    enum Kind { Cells, Entity, Players, Map, Rules, Project, View, Fx } kind = Map;   // Fx: fx/*.json changed (reload effects)
    int x0 = 0, y0 = 0, x1 = -1, y1 = -1;   // cell rect (inclusive)
    int entity = -1;
    std::string text;                        // human readable, Russian
};

struct Activity { double time = 0; std::string source, text; bool error = false; };

class AnimationPreviewSessions;
struct StrategicCampaignSession;
class Workspace {
public:
    using OpFn = std::function<Json(const Json& params)>;
    struct Op { std::string name, description; Json schema; OpFn fn; bool guiOnly = false; bool studioLinkOnly = false; };

    std::shared_ptr<AnimationPreviewSessions> animationPreviews;
    std::shared_ptr<StrategicCampaignSession> strategicCampaign; // project-lifetime scoped owner
    Workspace();
    ~Workspace();
    std::string engineDir;        // engine checkout (templates/, docs/, aiversebuild)
    std::string buildTool;        // aiversebuild executable
    std::string gameExe;          // game client (ui_preview renders screens with it)
    Project project;
    uint64_t projectLifetime() const noexcept { return projectLifetime_; }
    MapDoc map;
    std::vector<Activity> activity;
    std::vector<Change> changes;  // consumed by the GUI each frame
    std::function<double()> clock = [] { return 0.0; };

    // Run an operation. Never throws: errors come back as {"error": "..."}.
    Json call(const std::string& name, const Json& params, const std::string& source = "editor");
    const std::vector<Op>& ops() const { return ops_; }
    // Host publishes a detached owner-thread snapshot; clear on world teardown.
    // No live world provider is installed by the headless workspace itself.
    std::function<Json(uint64_t)> buildingGraphDiagnosticsProvider;
    // Same host-owned pattern for live building functional module states.
    std::function<Json(uint64_t)> buildingModuleProvider;
    // Optional native Studio asset owner. Replacements and reversible
    // first creation; headless Workspace uses the canonical graph transaction.
    std::function<void(const ProjectFileEdit&)> aiGraphReplacementPublisher;
    // Same Asset History owner, optional in hosts that link the CPU asset service.
    // History navigation never accepts a caller-selected filesystem path.
    std::function<Json(const Json&,bool step)> aiGraphHistoryHandler;
    std::function<void(const std::string&)> recoverAssetsBeforeProjectLoad;
    // Called by the host on the Workspace owner thread, with a detached monitor.
    void attachBuildingGraphMonitor(const std::shared_ptr<building::BuildingGraphMonitor>& monitor){
        if(!monitor){buildingGraphDiagnosticsProvider={};return;}
        std::weak_ptr<building::BuildingGraphMonitor> weak=monitor;
        buildingGraphDiagnosticsProvider=[weak](uint64_t id){
            if(auto live=weak.lock())return live->read(id);
            return Json{};
        };
    }
    void registerOp(Op op);       // GUI adds view/play/screenshot ops
    Json toolList() const;        // MCP tools/list payload
    // Presentation-only native VFX device bridge. Set by a running Studio
    // after its Scene render thread is available. Headless aiversemcp still
    // advertises fx_graph_preview but returns an explicit unavailability
    // error; the graph/asset CRUD tools remain usable without a GPU.
    void setSpectraAssetCheckHandler(OpFn handler) { spectraAssetCheckHandler_=std::move(handler); }
    Json spectraAssetCheck(const Json& params) const {
        if(!spectraAssetCheckHandler_)throw std::runtime_error("SpectraFX asset check requires native Studio");
        return spectraAssetCheckHandler_(params);
    }
    void setSpectraPreviewHandler(OpFn handler) { spectraPreviewHandler_=std::move(handler); }
    Json spectraPreview(const Json& params) const {
        if(!spectraPreviewHandler_)
            throw std::runtime_error("SpectraFX live preview requires an open native Studio GPU viewport");
        return spectraPreviewHandler_(params);
    }


    // Review-capable hosts defer a missing descriptor until the user applies migration.
    enum class DescriptorPolicy { EnsureOnOpen, DeferUntilMigration };
    bool openGame(const std::string& idOrDir, std::string* err, DescriptorPolicy policy);
    bool isTemplateProject() const;
    std::vector<GameInfo> listGames() const;
    bool openGame(const std::string& idOrDir, std::string* err);   // folder, .aiverse, game.json or template id
    std::string gamesDir() const { return aiverse::platform::templatesDir(engineDir); }   // project templates (catalog packages)
    std::string mapsDir() const { return project.dir + "/maps"; }
    std::string relative(const std::string& file) const;
    void note(Change c) { changes.push_back(std::move(c)); }
    void log(const std::string& source, const std::string& text, bool error = false);

    // background build (aiversebuild)
    bool building() const { return building_; }
    std::string logsDir() const;   // <engine>/logs, created on demand
    Json buildLogChunk(int64_t from, int64_t expectedRun = -1);
    std::string buildLog() { std::lock_guard<std::mutex> lk(buildMutex_); return buildLog_; }
    // extraArgs: more aiversebuild flags (Build window: --estimate --out ..., --audio, --no-atlas, ...)
    void startBuild(const std::string& target, const std::string& config, const std::string& extraArgs = "", const std::string& outputDir = "");
    int buildResult() { std::lock_guard<std::mutex> lk(buildMutex_); return buildRc_; }
    // Any aiversebuild run streamed into the same log (Build window / MCP): args after the executable;
    // `label` names the log file (logs/<label>-<time>.log); withProject adds --project / --engine.
    void startTool(const std::string& args, const std::string& label, bool withProject);
    // Any shell command streamed the same way (per-project editor build, NativeBuild.h): `shown` is
    // the first log line.
    void startCommand(const std::string& cmd, const std::string& shown, const std::string& label);
    // Stops the running run with its whole process tree; it then ends with === CANCELLED === and exit code 143,
    // unless the command had already exited with 0 (then the run stays OK). A second call while it still runs
    // escalates (SIGKILL on macOS/Linux). False if nothing runs, the run already read its output to EOF, or a
    // Cancel is already waiting for it to start; throws if this run cannot be cancelled (ShellCommand.h).
    bool cancelBuild();
    bool buildCancelled() { std::lock_guard<std::mutex> lk(buildMutex_); return buildCancelled_; }
    // A line in the Console's log outside a run (errors before a run could start); ignored while one runs.
    void appendBuildLog(const std::string& line);
    std::string runLabel() { std::lock_guard<std::mutex> lk(buildMutex_); return runLabel_; }   // "build-web", "estimate", "toolchain-web"
    std::string lastLogFile() { std::lock_guard<std::mutex> lk(buildMutex_); return logFile_; }
    int runCount() const { return runCount_; }   // increments when a run finishes
    // aiversebuild --check-toolchain <target> --json (blocking: probes tools, about a second).
    Json toolchainCheck(const std::string& target) const;

private:
    uint64_t projectLifetime_=0;
    void registerCoreOps();
    std::thread buildThread_;
    std::atomic<bool> building_{false};
    std::mutex buildMutex_;
    std::string buildLog_;
    int buildRc_ = 0;
    bool buildCancelled_ = false;
    bool buildReadDone_ = false;   // the run read its output to EOF: a Cancel no longer changes its result
    std::FILE* buildPipe_ = nullptr;   // the running command's shellOpen pipe, under buildMutex_
    std::string runLabel_, logFile_;
    std::atomic<int> runCount_{0};
    std::vector<Op> ops_;
    OpFn spectraPreviewHandler_;
    OpFn spectraAssetCheckHandler_;
};

// "types.footman.weapons[0].damage" -> pointer into j (created when `create`), nullptr if missing.
Json* jsonPath(Json& j, const std::string& path, bool create);
const Json* jsonPath(const Json& j, const std::string& path);

} // namespace aiverse::editor
