// Translation round trip for agents and tools: which strings of a language still need a
// translator, a batch to hand over, and checked application of the answers to lang/<tag>.json.
//
//   auto todo  = todoKeys(rawFileText);                       // keys marked // TODO by aiverse_i18n extract
//   auto items = pendingStrings(base, "en", target, "de", todo);
//   Json batch = pendingBatch(items, "de", "en");             // give this to the agent / translator
//   ApplyResult r = applyTranslations(rawFileText, base, "en", "de", answers);   // answers: {key: text | {one, other...}}
//   if (r.errors() == 0) write(r.text);
//
// Application patches the file line by line (comments, order and the other keys stay as they are),
// removes the // TODO marker of every key it fills, and refuses an answer whose placeholders differ
// from the source, that misses a plural form the language needs, or that is empty.
// Presentation data only; never feeds the simulation.
#pragma once
#include "Localization.h"

#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse { class Json; }

namespace aiverse::i18n {

// The languages of the project site and README translations (tools/site/render.py SITE_LANGS):
// en, ru, zh-CN, ja, ko, es, pt-BR, de, fr. `aiverse_i18n languages --add site` adds them to a game.
const std::vector<std::string>& siteLanguages();
// Name of a language in itself for "@language" of a new table ("Deutsch", "日本語"); empty if unknown.
std::string builtinSelfName(std::string_view tag);

// Keys whose line in a table file ends with "// TODO" (aiverse_i18n extract marks untranslated keys so).
std::set<std::string> todoKeys(std::string_view rawFileText);

struct PendingString {
    std::string key;
    Entry source;                          // base-language text or plural forms
    std::vector<std::string> placeholders; // every {name} the translation must keep
    std::vector<Plural> forms;             // plural forms the target language needs (plural keys only)
    std::string current;                   // the text there now (a TODO copy of the source), may be empty
    bool missing = true;                   // no entry at all (false: marked TODO)
};

std::vector<PendingString> pendingStrings(const Catalog& base, const std::string& baseLang, const Catalog& target,
                                          const std::string& targetLang, const std::set<std::string>& todo);

// JSON handed to a translator: language, direction, plural forms, the rules, and the strings.
// `limit` > 0 keeps the first `limit` strings (agents translate in chunks) and reports "remaining".
Json pendingBatch(const std::vector<PendingString>& items, const std::string& targetLang, const std::string& baseLang,
                  size_t limit = 0);

struct ApplyResult {
    std::string text;                      // the patched file
    std::vector<std::string> applied;      // keys written
    std::vector<Issue> issues;             // refused answers (Error) and notes (Warning)
    size_t errors() const;
};

// `answers`: object {key: "text"} or {key: {"one": ..., "other": ...}}; also accepts the batch shape
// {"strings": [{"key", "translation"}]} that pendingBatch() produced, with "translation" filled in.
ApplyResult applyTranslations(std::string_view rawFileText, const Catalog& base, const std::string& baseLang,
                              const std::string& targetLang, const Json& answers);

struct LanguageStatus {
    std::string language;
    size_t total = 0, translated = 0, todo = 0, missing = 0;
};
LanguageStatus languageStatus(const Catalog& base, const Catalog& target, const std::string& targetLang,
                              const std::set<std::string>& todo);

} // namespace aiverse::i18n
