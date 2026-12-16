// Project migration to the current API major (build/project-migrate-5, docs/api-versioning.md#project-migration).
// One library behind `aiversebuild --migrate`, the MCP operation project_migrate and the Studio wizard: a plan
// (what would change, file by file) and the same steps applied. Steps only rewrite what they own, as text, so
// comments and formatting of the user's files survive. This includes nested actor rules, project InputFlow
// data and CMake link declarations. The project file (<Title>.aiverse / .rtsproj) gets
// "format": 5 and the engine version last. A dry run writes nothing.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace aiverse {
class Json;
}

namespace aiverse::migrate {

// Project format written by this engine: the API major (engine/core/ApiVersion.h). Project files of 4.x and
// earlier carry "format": 1 (or have no project file at all); both count as format 4.
int currentProjectFormat();
// Format of the project in `dir`: the project file's "format" (1..4 -> 4), 4 without a project file.
int projectFormat(const std::filesystem::path& dir);

struct MigrationChange {
    std::string step;   // step id, e.g. "map-royale"
    std::string file;   // path relative to the project folder ("/" separators)
    std::string what;   // readable description of the edit
};

struct MigrationReport {
    int fromFormat = 0;
    int toFormat = 0;
    bool dryRun = true;
    bool applied = false;                 // files were written (not a dry run, no errors)
    std::vector<MigrationChange> changes; // automatic edits (planned on a dry run, done otherwise)
    std::vector<std::string> notices;     // what the migration cannot change and the user should know
    std::vector<std::string> errors;      // blocking problems: nothing is written when any is present
    Json toJson() const;
    std::string text() const;             // human-readable report (aiversebuild)
};

// Plans (dryRun) or applies every step for the project in `dir` (folder, game.json, .aiverse or .rtsproj).
// `engineVersion` is written into the project file ("engine"). Applying is all-or-nothing per file: each file is
// written once, after all steps planned their edits on it; a project already at the current format with no
// pending edits reports no changes.
MigrationReport migrateProject(const std::filesystem::path& dir, bool dryRun, const std::string& engineVersion);

// Exact bytes for native hosts that publish through their own document journal.
// Never serialize these bytes to the browser or accept edits from a caller.
struct MigrationEdit {
    std::filesystem::path path;
    std::string before, after;
    bool create;
};
struct MigrationPlan {
    MigrationReport report;
    std::vector<MigrationEdit> edits;
};
MigrationPlan reviewProject(const std::filesystem::path& dir, const std::string& engineVersion);

// ---- single steps, exposed for tests (pure text in, text out)

// Renames a top-level "royale" key of a JSON object document to "lastStanding" (actor last-standing mode, legacy
// name). Returns false and leaves `text` alone when there is no top-level "royale"; sets `err` when both keys
// are present.
bool renameTopLevelKey(std::string& text, const std::string& from, const std::string& to, std::string* err);
// Replaces the CMake target name `from` with `to` where it stands as a whole identifier. Returns the count.
int replaceIdentifier(std::string& text, const std::string& from, const std::string& to);

} // namespace aiverse::migrate
