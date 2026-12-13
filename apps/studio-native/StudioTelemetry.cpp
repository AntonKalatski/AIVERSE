#include "StudioTelemetry.h"

#include <cctype>
#include <chrono>
#include <cstdlib>
#include <stdexcept>

namespace aiverse::studio {
namespace {
std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}
std::string trimSlash(std::string s) {
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}
bool isHex16(const std::string& s) {
    if (s.size() != 16) return false;
    for (char c : s) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}
// query value: letters, digits and . _ - only (versions, platform names)
bool plainValue(const std::string& s, size_t maxLen = 32) {
    if (s.size() > maxLen) return false;
    for (char c : s) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-')) return false;
    return true;
}
int64_t unixNow() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
}  // namespace

bool telemetryServerAllowed(const std::string& url) {
    if (url.rfind("https://", 0) == 0) return url.size() > 8;
    if (url.rfind("http://", 0) != 0) return false;
    std::string host = url.substr(7);
    host = host.substr(0, host.find_first_of("/?#"));
    if (!host.empty() && host[0] == '[') host = host.substr(0, host.find(']') + 1);
    else host = host.substr(0, host.find(':'));
    return host == "localhost" || host == "127.0.0.1" || host == "[::1]";
}

StudioTelemetry::StudioTelemetry(Fetch fetch) : fetch_(fetch ? std::move(fetch) : Fetch(pack::httpRequest)) {}

std::string StudioTelemetry::serverFor(const std::string& gameJsonText) const {
    std::string s = server_;
    if (s.empty()) s = env("AIVERSE_TELEMETRY_SERVER");
    if (s.empty() && !gameJsonText.empty()) {
        try {
            const Json game = Json::parse(gameJsonText);
            const Json& t = game["telemetry"];
            s = t.getStr("dashboard");
            if (s.empty()) {
                s = t.getStr("endpoint");
                const std::string suffix = "/v1/report";
                if (s.size() > suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0) s.resize(s.size() - suffix.size());
            }
        } catch (...) {
            s.clear();
        }
    }
    s = trimSlash(s);
    return telemetryServerAllowed(s) ? s : std::string();
}

Json StudioTelemetry::status(const std::string& server) const {
    Json out = Json::object();
    std::lock_guard<std::mutex> lock(state_->m);
    out.set("configured", Json::fromBool(!server.empty()));
    out.set("server", Json::string(server));
    out.set("token", Json::fromBool(!token_.empty() || !env("AIVERSE_TELEMETRY_READ_TOKEN").empty()));
    out.set("fetching", Json::fromBool(state_->fetching));
    out.set("error", Json::string(state_->error));
    out.set("fetchedAt", Json::number(state_->fetchedAt));
    auto body = [](const std::string& text) {
        if (text.empty()) return Json();
        try { return Json::parse(text); } catch (...) { return Json(); }
    };
    out.set("summary", body(state_->summary));
    out.set("crash", body(state_->crash));
    if (server.empty())
        out.set("hint", Json::string("Add \"telemetry\": {\"endpoint\": \"https://.../v1/report\"} to game.json, or connect to a server URL"));
    return out;
}

void StudioTelemetry::start(const std::string& url, bool crash) {
    pack::HttpCall call;
    call.url = url;
    call.timeoutMs = 10000;
    call.forbidRedirects = true;
    call.maxReplyBytes = 4u << 20;
    const std::string token = !token_.empty() ? token_ : env("AIVERSE_TELEMETRY_READ_TOKEN");
    if (!token.empty()) call.headers.emplace_back("Authorization", "Bearer " + token);
    uint64_t gen;
    {
        std::lock_guard<std::mutex> lock(state_->m);
        state_->fetching = true;
        state_->error.clear();
        gen = ++state_->generation;
    }
    std::weak_ptr<State> weak = state_;
    const bool started = fetch_(call, [weak, gen, crash](pack::HttpReply r) {
        auto s = weak.lock();
        if (!s) return;
        std::lock_guard<std::mutex> lock(s->m);
        if (gen != s->generation) return;   // a newer request replaced this one
        s->fetching = false;
        if (r.status == 200) {
            (crash ? s->crash : s->summary) = r.body;
            s->fetchedAt = unixNow();
        } else if (r.status == 401) s->error = "The server wants a read token (connect with a token or set AIVERSE_TELEMETRY_READ_TOKEN)";
        else if (r.status == 404 && crash) s->error = "No such crash group on the server";
        else if (r.status) s->error = "Server answered HTTP " + std::to_string(r.status);
        else s->error = r.timeout ? "Server did not answer in time" : "Server unreachable";
    });
    if (!started) {
        std::lock_guard<std::mutex> lock(state_->m);
        state_->fetching = false;
        state_->error = "No HTTP stack in this build";
    }
}

Json StudioTelemetry::handle(const Json& params, const std::string& gameJsonText) {
    const std::string action = params.getStr("action", "status");
    if (action == "connect") {
        const std::string server = trimSlash(params.getStr("server"));
        if (!server.empty() && !telemetryServerAllowed(server))
            throw std::runtime_error("Telemetry server must be https:// (http:// only for localhost)");
        server_ = server;
        token_ = params.getStr("token");
        std::lock_guard<std::mutex> lock(state_->m);
        state_->summary.clear(); state_->crash.clear(); state_->error.clear(); state_->fetchedAt = 0; ++state_->generation; state_->fetching = false;
    } else if (action == "refresh") {
        const std::string server = serverFor(gameJsonText);
        if (server.empty()) throw std::runtime_error("No telemetry server for this project");
        std::string query;
        for (const char* key : {"version", "platform"}) {
            const std::string v = params.getStr(key);
            if (v.empty()) continue;
            if (!plainValue(v)) throw std::runtime_error(std::string("Invalid ") + key);
            query += (query.empty() ? "?" : "&") + std::string(key) + "=" + v;
        }
        if (params.has("days")) {
            const double d = params["days"].toDouble();
            if (!(d >= 1 && d <= 365) || double(int(d)) != d) throw std::runtime_error("Invalid days");
            query += (query.empty() ? "?" : "&") + std::string("days=") + std::to_string(int(d));
        }
        try {
            const std::string game = Json::parse(gameJsonText).getStr("id");
            if (!game.empty() && plainValue(game, 128))
                query += (query.empty() ? "?" : "&") + std::string("game=") + game;
        } catch (...) {}
        start(server + "/v1/summary" + query, false);
    } else if (action == "crash") {
        const std::string server = serverFor(gameJsonText);
        if (server.empty()) throw std::runtime_error("No telemetry server for this project");
        const std::string sig = params.getStr("signature");
        if (!isHex16(sig)) throw std::runtime_error("Crash signature must be 16 hex digits");
        start(server + "/v1/crash/" + sig, true);
    } else if (action != "status") {
        throw std::runtime_error("Invalid device telemetry action");
    }
    return status(serverFor(gameJsonText));
}

}  // namespace aiverse::studio
