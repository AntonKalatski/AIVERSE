// A game project's string tables as one unit, for the CLI (tools/i18n), Studio and MCP operations:
// source strings, the table of each language, extraction of new tables, adding languages, status,
// font coverage and a width estimate against the source language.
//
//   ProjectTables p = loadProjectTables("templates/skirmish", "engine/assets");
//   Table t = openTable(p, "de", TableScope::Game);        // base + lang/de.json + its TODO keys
//   auto todo = pendingStrings(t.base, t.baseLang, t.target, "de", t.todo);
//
// TableScope::Engine works on engine/assets/lang/<tag>.json against en.json instead (engine strings,
// maintained in the repository). Host tools only: reads and writes files.
// GPU-TWIN: exempt — tool-side file and string handling.
#pragma once
#include "FontSet.h"
#include "GameLanguage.h"
#include "Translation.h"
#include "../data/Json.h"

#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace aiverse::i18n {

struct ProjectSource { std::string key, text, where; };

struct ProjectTables {
    std::filesystem::path dir, engineAssets;   // project folder (empty: engine only), engine/assets
    Json manifest;
    GameLanguages langs;
    std::vector<ProjectSource> strings;        // game data strings in a stable order (Localize.h key scheme)
    Catalog base;                              // data strings + lang/<source>.json
    Catalog engineBase;                        // engine/assets/lang/en.json
};

enum class TableScope : uint8_t { Game, Engine };

struct Table {
    std::filesystem::path file;
    std::string language, baseLang, fileText;  // fileText: the table file ("" when it does not exist yet)
    Catalog base, target;
    std::set<std::string> todo;
    TableScope scope = TableScope::Game;
};

// Throws std::runtime_error naming the file on unreadable or malformed data.
ProjectTables loadProjectTables(const std::filesystem::path& project, const std::filesystem::path& engineAssets);
Table openTable(const ProjectTables& p, const std::string& language, TableScope scope);
// Languages of a scope: the game's "languages", or the engine tables present (en first).
std::vector<std::string> scopeLanguages(const ProjectTables& p, TableScope scope);

// Text of lang/<tag>.json with every translatable key of the game: existing translations kept,
// missing ones get the source text and a "// TODO" mark. `todoCount` receives the number of TODOs.
std::string extractTable(const ProjectTables& p, const std::string& language, int* todoCount = nullptr);

// Adds languages to game.json "languages" (keeps the order, source first) and creates/updates
// lang/<tag>.json for each with extractTable(). "site" stands for the 9 site languages.
// Returns the languages that were new.
std::vector<std::string> addLanguages(ProjectTables& p, const std::vector<std::string>& tags);

// Fonts a project's UI draws with, in fallback order: fonts/ui.ttf of the game, the engine UI font,
// fonts/title.ttf, then every "@font" of the given language's tables (game and engine).
FontSet projectFonts(const ProjectTables& p, const std::string& language, std::vector<std::string>* names = nullptr);

struct FontReport {
    std::string language;
    std::vector<char32_t> missing;             // code points nothing can draw
    std::vector<std::string> keys;             // up to 20 keys that use them
    std::vector<std::string> fonts;            // fonts checked, in order
    std::string suggestion;                    // e.g. "Noto Sans SC" (suggestedFont)
};
FontReport checkFonts(const ProjectTables& p, const Table& t);

struct FitIssue { std::string key, source, text; float sourceWidth = 0, width = 0, ratio = 0; };
// Translations much wider than their source at the UI size (16 px), widest first. Short strings
// (source under 24 px) and plain copies are skipped; `ratio` is the threshold (1.5 = 50% wider).
std::vector<FitIssue> estimateFit(const ProjectTables& p, const Table& t, float ratio = 1.5f, size_t limit = 50);

} // namespace aiverse::i18n
