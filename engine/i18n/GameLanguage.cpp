#include "GameLanguage.h"
#include "../data/Json.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace aiverse::i18n {

const std::vector<std::string> kDefaultLangDirs = {"engine/lang", "lang"};

GameLanguages readGameLanguages(const Json& manifest) {
    GameLanguages g;
    std::string src = normalizeTag(manifest.getStr("sourceLanguage", "en"));
    if (!src.empty()) g.source = src;
    for (auto& l : manifest["languages"].items()) {
        std::string t = normalizeTag(l.str());
        if (!t.empty() && std::find(g.available.begin(), g.available.end(), t) == g.available.end()) g.available.push_back(t);
    }
    if (g.available.empty()) g.available.push_back(g.source);
    return g;
}

std::string chooseLanguage(const GameLanguages& g, const std::string& saved, const std::vector<std::string>& system) {
    std::string s = normalizeTag(saved);
    for (auto& a : g.available) if (a == s) return a;
    std::string fallback = std::find(g.available.begin(), g.available.end(), g.source) != g.available.end()
                               ? g.source : g.available.front();
    return negotiate(system, g.available, fallback);
}

void loadGameLocalization(Localization& loc, const FileReader& read, const GameLanguages& g, const std::string& language) {
    // "qps" (pseudo-locale): source texts, visibly transformed — finds strings that bypass tr().
    bool pseudo = normalizeTag(language) == "qps";
    loc.load(read, pseudo ? g.source : language, kDefaultLangDirs, {g.source, "en"});
    loc.setPseudo(pseudo);
}

std::string languageSelfName(const FileReader& read, const std::string& tag) {
    for (auto& dir : kDefaultLangDirs) {
        std::string text;
        if (!read(dir + "/" + tag + ".json", text)) continue;
        try {
            std::string n = Json::parse(text).getStr("@language");
            if (!n.empty()) return n;
        } catch (const std::exception&) {}
    }
    return tag;
}

std::vector<std::string> splitFontList(const std::string& fonts) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at < fonts.size()) {
        size_t end = fonts.find_first_of(",;", at);
        if (end == std::string::npos) end = fonts.size();
        size_t a = at, b = end;
        while (a < b && fonts[a] == ' ') ++a;
        while (b > a && fonts[b - 1] == ' ') --b;
        if (b > a) out.push_back(fonts.substr(a, b - a));
        at = end + 1;
    }
    return out;
}

std::vector<std::string> languageFonts(const FileReader& read, const std::string& tag) {
    std::string list;
    for (auto& dir : kDefaultLangDirs) {
        std::string text;
        if (!read(dir + "/" + tag + ".json", text)) continue;
        try {
            std::string f = Json::parse(text).getStr("@font");
            if (!f.empty()) list = f;
        } catch (const std::exception&) {}
    }
    return splitFontList(list);
}

std::string readSavedLanguage(const std::string& userDir) {
    std::ifstream f(userDir + "/language.txt");
    std::string tag;
    if (f) std::getline(f, tag);
    return normalizeTag(tag);
}

bool saveLanguage(const std::string& userDir, const std::string& tag) {
    std::error_code ec;   // first run: the per-user directory may not exist yet
    std::filesystem::create_directories(userDir, ec);
    std::ofstream f(userDir + "/language.txt", std::ios::trunc);
    if (!f) return false;
    f << normalizeTag(tag) << "\n";
    return bool(f);
}

} // namespace aiverse::i18n
