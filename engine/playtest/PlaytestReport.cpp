// Agent playtest report: many runs -> summary, balance numbers, Markdown and HTML pages (Playtest.h, docs/playtest.md).
// Report formatting over a handful of run records: control / I/O code, outside the GPU-twin rule.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include "Playtest.h"

namespace aiverse::playtest {

namespace {
bool hasKind(const Json& run, const char* kind) {
    for (auto& i : run["incidents"].items()) if (i.getStr("kind") == kind) return true;
    return false;
}

// 95% Wilson score interval of k successes in n trials.
void wilson(double k, double n, double& lo, double& hi) {
    if (n <= 0) { lo = 0; hi = 1; return; }
    const double z = 1.959963984540054, p = k / n, d = 1 + z * z / n;
    const double c = (p + z * z / (2 * n)) / d, m = z * std::sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / d;
    lo = std::max(0.0, c - m); hi = std::min(1.0, c + m);
}

Json stats(std::vector<double> v) {
    Json j = Json::object();
    if (v.empty()) return j;
    std::sort(v.begin(), v.end());
    double s = 0;
    for (double x : v) s += x;
    j.set("avg", Json::number(s / double(v.size()), 1));
    j.set("median", Json::number(v[v.size() / 2], 1));
    j.set("min", Json::number(v.front(), 1));
    j.set("max", Json::number(v.back(), 1));
    return j;
}

std::string esc(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else if (c == '"') o += "&quot;"; else o += c;
    }
    return o;
}
std::string mdCell(const std::string& s) {
    std::string o;
    for (char c : s) { if (c == '|') o += "\\|"; else if (c == '\n') o += ' '; else o += c; }
    return o;
}
std::string pct(double v) { char b[16]; std::snprintf(b, sizeof b, "%.0f%%", 100 * v); return b; }
std::string num1(double v) { char b[32]; std::snprintf(b, sizeof b, "%.1f", v); return b; }
std::string runName(const Json& r) {
    std::string m = r.getStr("map", "map");
    return m + " seed " + std::to_string(r.getInt("seed"));
}
} // namespace

std::string classify(const Json& run) {
    if (hasKind(run, "crash")) return "crash";
    if (hasKind(run, "script-error")) return "error";
    if (hasKind(run, "nondeterministic")) return "nondeterministic";
    const int64_t res = run.getInt("result");
    return res > 0 ? "win" : res < 0 ? "draw" : "timeout";
}

Json summarize(const std::vector<Json>& runs) {
    Json s = Json::object();
    s.set("schema", Json::string("aiverse.playtest.summary/1"));
    s.set("runs", Json::number(int64_t(runs.size())));
    std::map<std::string, int64_t> classes;
    std::map<std::string, std::pair<int64_t, int64_t>> kinds;   // incidents, runs with that kind
    struct Slot { std::string name; double games = 0, decided = 0, wins = 0, expected = 0, commands = 0, peak = 0; std::map<std::string, double> counters; };
    std::map<int64_t, Slot> slots;
    std::vector<double> all, decided;
    std::map<std::string, std::map<std::string, int64_t>> maps;
    bool failed = false;
    for (auto& r : runs) {
        const std::string c = classify(r);
        classes[c]++;
        maps[r.getStr("map", "map")][c]++;
        if (c == "crash" || c == "error" || c == "nondeterministic") failed = true;
        std::set<std::string> seen;
        for (auto& i : r["incidents"].items()) {
            kinds[i.getStr("kind")].first++;
            if (seen.insert(i.getStr("kind")).second) kinds[i.getStr("kind")].second++;
        }
        const double sec = r["seconds"].toDouble();
        all.push_back(sec);
        if (c == "win" || c == "draw") decided.push_back(sec);
        if (c == "crash" || c == "error") continue;   // balance counts only matches that played out
        std::set<int64_t> teams;
        for (auto& p : r["players"].items()) if (!p.getBool("passive")) teams.insert(p.getInt("team"));
        for (auto& p : r["players"].items()) {
            if (p.getBool("passive")) continue;
            auto& sl = slots[p.getInt("slot")];
            sl.name = p.getStr("name");
            sl.games += 1;
            if (r.getInt("result") > 0) {   // win rates count only matches someone won
                sl.decided += 1;
                sl.wins += p.getBool("won") ? 1 : 0;
                sl.expected += teams.empty() ? 0 : 1.0 / double(teams.size());
            }
            sl.commands += p["commands"].toDouble();
            sl.peak += p["objectsPeak"].toDouble();
            for (auto& [k, v] : p["counters"].members()) sl.counters[k] += v.toDouble();
        }
    }
    s.set("failed", Json::fromBool(failed));
    Json cj = Json::object();
    for (auto& [k, v] : classes) cj.set(k, Json::number(v));
    s.set("classes", cj);
    Json kj = Json::object();
    for (auto& [k, v] : kinds) {
        Json o = Json::object();
        o.set("incidents", Json::number(v.first));
        o.set("runs", Json::number(v.second));
        kj.set(k, o);
    }
    s.set("incidents", kj);
    Json sj = Json::array();
    std::vector<std::string> flags;
    for (auto& [slot, sl] : slots) {
        Json o = Json::object();
        o.set("slot", Json::number(slot));
        o.set("name", Json::string(sl.name));
        o.set("games", Json::number(int64_t(sl.games)));
        o.set("decided", Json::number(int64_t(sl.decided)));
        o.set("wins", Json::number(int64_t(sl.wins)));
        const double rate = sl.decided ? sl.wins / sl.decided : 0, expected = sl.decided ? sl.expected / sl.decided : 0;
        double lo, hi;
        wilson(sl.wins, sl.decided, lo, hi);
        o.set("winRate", Json::number(rate, 3));
        Json ci = Json::array(); ci.push(Json::number(lo, 3)); ci.push(Json::number(hi, 3));
        o.set("winRate95", ci);
        o.set("expected", Json::number(expected, 3));
        const bool skew = sl.decided >= 6 && (expected < lo || expected > hi);
        o.set("imbalanced", Json::fromBool(skew));
        if (skew) flags.push_back(sl.name + " (slot " + std::to_string(slot) + ") wins " + pct(rate) + ", expected " + pct(expected));
        o.set("commandsPerGame", Json::number(sl.games ? sl.commands / sl.games : 0, 1));
        o.set("objectsPeakPerGame", Json::number(sl.games ? sl.peak / sl.games : 0, 1));
        if (!sl.counters.empty()) {
            Json c = Json::object();
            for (auto& [k, v] : sl.counters) c.set(k, Json::number(v / sl.games, 1));
            o.set("countersPerGame", c);
        }
        sj.push(o);
    }
    s.set("slots", sj);
    Json fl = Json::array();
    for (auto& f : flags) fl.push(Json::string(f));
    s.set("imbalance", fl);
    Json len = Json::object();
    len.set("all", stats(all));
    len.set("decided", stats(decided));
    s.set("seconds", len);
    Json mj = Json::object();
    for (auto& [m, cl] : maps) {
        Json o = Json::object();
        for (auto& [k, v] : cl) o.set(k, Json::number(v));
        mj.set(m, o);
    }
    s.set("maps", mj);
    // one line for agents and chat
    std::string line = std::to_string(runs.size()) + " runs:";
    for (auto& [k, v] : classes) line += " " + k + "=" + std::to_string(v);
    if (!kinds.empty()) {
        line += "; findings:";
        for (auto& [k, v] : kinds) line += " " + k + "=" + std::to_string(v.first);
    }
    if (!flags.empty()) line += "; imbalance: " + flags.front() + (flags.size() > 1 ? " (+" + std::to_string(flags.size() - 1) + ")" : "");
    s.set("headline", Json::string(line));
    return s;
}

std::string reportMarkdown(const Json& s, const std::vector<Json>& runs) {
    std::string o = "# Playtest report\n\n" + s.getStr("headline") + "\n\n";
    o += s.getBool("failed") ? "**Result: FAILED** (crash, script error or nondeterminism in at least one run)\n\n" : "**Result: no failures** (findings below are for review)\n\n";
    o += "## Runs\n\n| Run | Class | Winner | Game s | Findings | Replay | Repro |\n|---|---|---|---|---|---|---|\n";
    for (auto& r : runs) {
        o += "| " + mdCell(runName(r)) + " | " + classify(r) + " | " + mdCell(r.getStr("winner", "-")) + " | " + num1(r["seconds"].toDouble()) + " | " +
             std::to_string(r["incidents"].size()) + " | " + (r.has("replay") ? "[" + mdCell(r.getStr("replay")) + "](" + r.getStr("replay") + ")" : "-") +
             " | " + (r.has("repro") ? "`" + mdCell(r.getStr("repro")) + "`" : "-") + " |\n";
    }
    o += "\n## Balance (bot vs bot)\n\n| Slot | Name | Games | Decided | Wins | Win rate | 95% interval | Expected | Flag | Commands/game | Peak objects/game |\n|---|---|---|---|---|---|---|---|---|---|---|\n";
    for (auto& p : s["slots"].items()) {
        o += "| " + std::to_string(p.getInt("slot")) + " | " + mdCell(p.getStr("name")) + " | " + std::to_string(p.getInt("games")) + " | " +
             std::to_string(p.getInt("decided")) + " | " + std::to_string(p.getInt("wins")) + " | " + pct(p["winRate"].toDouble()) + " | " + pct(p["winRate95"][size_t(0)].toDouble()) + "–" +
             pct(p["winRate95"][size_t(1)].toDouble()) + " | " + pct(p["expected"].toDouble()) + " | " + (p.getBool("imbalanced") ? "**imbalanced**" : "") +
             " | " + num1(p["commandsPerGame"].toDouble()) + " | " + num1(p["objectsPeakPerGame"].toDouble()) + " |\n";
    }
    const Json& len = s["seconds"]["decided"];
    if (len.isObject() && len.size()) o += "\nDecided match length: avg " + num1(len["avg"].toDouble()) + " s, median " + num1(len["median"].toDouble()) +
                                           " s, range " + num1(len["min"].toDouble()) + "–" + num1(len["max"].toDouble()) + " s.\n";
    o += "\nWin rates count decided matches only (a match at the time limit is nobody's win). Bot-vs-bot numbers measure the built-in bots on these seeds only; they are not proof of balance against people.\n";
    o += "\n## Findings\n\n";
    bool any = false;
    for (auto& r : runs) {
        for (auto& i : r["incidents"].items()) {
            any = true;
            o += "- **" + i.getStr("kind") + "** · " + mdCell(runName(r)) + " · " + num1(i["second"].toDouble()) + " s";
            if (i.has("player")) o += " · player " + std::to_string(i.getInt("player"));
            o += " — " + mdCell(i.getStr("detail")) + "\n";
            if (i.has("frame")) o += "\n  ![" + i.getStr("kind") + "](" + i.getStr("frame") + ")\n\n";
        }
    }
    if (!any) o += "None.\n";
    return o;
}

std::string reportHtml(const Json& s, const std::vector<Json>& runs) {
    std::string o = R"(<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Playtest report</title><style>
:root{color-scheme:dark;--bg:#111418;--card:#1a1f26;--line:#2b323c;--text:#e6e9ee;--muted:#9aa4b2;--bad:#ff6b6b;--ok:#5fd38d;--warn:#f2c94c}
body{margin:0;background:var(--bg);color:var(--text);font:14px/1.5 system-ui,-apple-system,Segoe UI,sans-serif}
main{max-width:1100px;margin:0 auto;padding:24px 16px 64px}h1{font-size:24px;margin:0 0 4px}h2{font-size:17px;margin:32px 0 10px}
.muted{color:var(--muted)}.pill{display:inline-block;padding:2px 10px;border-radius:999px;font-weight:600;font-size:12px}
.bad{background:#3a1d22;color:var(--bad)}.ok{background:#173326;color:var(--ok)}.warn{background:#3a3218;color:var(--warn)}
.tbl{overflow-x:auto}table{border-collapse:collapse;width:100%;background:var(--card);border-radius:8px}
th,td{padding:7px 10px;border-bottom:1px solid var(--line);text-align:left;white-space:nowrap}th{color:var(--muted);font-weight:600}
code{font:12px ui-monospace,Menlo,monospace;color:#c9d1d9;white-space:normal}details summary{cursor:pointer;color:var(--muted)}details code{display:block;max-width:420px;margin-top:4px}a{color:#7cb7ff}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(260px,1fr));gap:14px}
figure{margin:0;background:var(--card);border:1px solid var(--line);border-radius:10px;overflow:hidden}
figure img{display:block;width:100%;image-rendering:pixelated;background:#16191f}figcaption{padding:8px 10px;font-size:13px}
</style></head><body><main>
)";
    o += "<h1>Playtest report</h1><p class=\"muted\">" + esc(s.getStr("headline")) + "</p>";
    o += s.getBool("failed") ? "<p><span class=\"pill bad\">FAILED</span> crash, script error or nondeterminism in at least one run</p>"
                             : "<p><span class=\"pill ok\">No failures</span> findings below are for review</p>";
    o += "<h2>Runs</h2><div class=\"tbl\"><table><tr><th>Run</th><th>Class</th><th>Winner</th><th>Game s</th><th>Findings</th><th>Replay</th><th>Repro</th></tr>";
    for (auto& r : runs) {
        const std::string c = classify(r);
        const char* pill = (c == "crash" || c == "error" || c == "nondeterministic") ? "bad" : c == "timeout" ? "warn" : "ok";
        o += "<tr><td>" + esc(runName(r)) + "</td><td><span class=\"pill " + pill + "\">" + c + "</span></td><td>" + esc(r.getStr("winner", "-")) + "</td><td>" +
             num1(r["seconds"].toDouble()) + "</td><td>" + std::to_string(r["incidents"].size()) + "</td><td>" +
             (r.has("replay") ? "<a href=\"" + esc(r.getStr("replay")) + "\">" + esc(r.getStr("replay")) + "</a>" : "-") + "</td><td>" +
             (r.has("repro") ? "<details><summary>command</summary><code>" + esc(r.getStr("repro")) + "</code></details>" : "-") + "</td></tr>";
    }
    o += "</table></div><h2>Balance (bot vs bot)</h2><div class=\"tbl\"><table><tr><th>Slot</th><th>Name</th><th>Games</th><th>Decided</th><th>Wins</th><th>Win rate</th><th>95% interval</th><th>Expected</th><th></th><th>Commands/game</th><th>Peak objects/game</th></tr>";
    for (auto& p : s["slots"].items())
        o += "<tr><td>" + std::to_string(p.getInt("slot")) + "</td><td>" + esc(p.getStr("name")) + "</td><td>" + std::to_string(p.getInt("games")) + "</td><td>" +
             std::to_string(p.getInt("decided")) + "</td><td>" + std::to_string(p.getInt("wins")) + "</td><td>" + pct(p["winRate"].toDouble()) + "</td><td>" + pct(p["winRate95"][size_t(0)].toDouble()) + "–" +
             pct(p["winRate95"][size_t(1)].toDouble()) + "</td><td>" + pct(p["expected"].toDouble()) + "</td><td>" +
             (p.getBool("imbalanced") ? "<span class=\"pill warn\">imbalanced</span>" : "") + "</td><td>" + num1(p["commandsPerGame"].toDouble()) + "</td><td>" +
             num1(p["objectsPeakPerGame"].toDouble()) + "</td></tr>";
    o += "</table></div><p class=\"muted\">Win rates count decided matches only (a match at the time limit is nobody's win). Bot-vs-bot numbers measure the built-in bots on these seeds only; they are not proof of balance against people.</p>";
    o += "<h2>Findings</h2>";
    std::string figs;
    for (auto& r : runs)
        for (auto& i : r["incidents"].items()) {
            figs += "<figure>";
            if (i.has("frame")) figs += "<img loading=\"lazy\" src=\"" + esc(i.getStr("frame")) + "\" alt=\"" + esc(i.getStr("kind")) + " frame\">";
            const bool fail = i.getBool("failure");
            figs += "<figcaption><span class=\"pill " + std::string(fail ? "bad" : "warn") + "\">" + esc(i.getStr("kind")) + "</span> " + esc(runName(r)) + " · " +
                    num1(i["second"].toDouble()) + " s" + (i.has("player") ? " · player " + std::to_string(i.getInt("player")) : "") + "<br>" + esc(i.getStr("detail")) +
                    "</figcaption></figure>";
        }
    o += figs.empty() ? "<p class=\"muted\">None.</p>" : "<div class=\"grid\">" + figs + "</div>";
    o += "<h2>Timeline frames</h2>";
    std::string tl;
    for (auto& r : runs)
        for (auto& f : r["frames"].items()) {
            const std::string label = f.getStr("label");
            if (label.rfind("incident-", 0) == 0) continue;
            tl += "<figure><img loading=\"lazy\" src=\"" + esc(f.getStr("path")) + "\" alt=\"" + esc(label) + "\"><figcaption>" + esc(runName(r)) + " · " + esc(label) + "</figcaption></figure>";
        }
    o += tl.empty() ? "<p class=\"muted\">None.</p>" : "<div class=\"grid\">" + tl + "</div>";
    o += "</main></body></html>\n";
    return o;
}

} // namespace aiverse::playtest
