// Agent playtest observer and incident frames (Playtest.h, docs/playtest.md).
//
// GPU-TWIN: exempt — diagnostic, read-only bookkeeping sampled once per game second (a hash map of movers, per-player
// counters) and a rare top-down debug raster of at most a few dozen report frames per run; it never feeds the
// simulation, is not on a per-frame path and is dominated by the simulation step it watches (docs/playtest.md).
#include "Playtest.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../sim/CommonComponents.h"
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "../../third_party/stb_image_write/stb_image_write.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace aiverse::playtest {

const char* incidentKindName(IncidentKind k) {
    switch (k) {
        case IncidentKind::Crash: return "crash";
        case IncidentKind::ScriptError: return "script-error";
        case IncidentKind::Stuck: return "stuck";
        case IncidentKind::DeadEnd: return "dead-end";
        case IncidentKind::Idle: return "idle";
        case IncidentKind::Frozen: return "frozen";
        case IncidentKind::Timeout: return "timeout";
        case IncidentKind::Nondeterministic: return "nondeterministic";
    }
    return "?";
}

bool incidentIsFailure(IncidentKind k) {
    return k == IncidentKind::Crash || k == IncidentKind::ScriptError || k == IncidentKind::Nondeterministic;
}

std::vector<uint8_t> encodePng(int w, int h, const std::vector<uint8_t>& rgba) {
    std::vector<uint8_t> out;
    if (w <= 0 || h <= 0 || rgba.size() != size_t(w) * size_t(h) * 4) return out;
    stbi_write_png_to_func([](void* ctx, void* data, int size) {
        auto* o = static_cast<std::vector<uint8_t>*>(ctx);
        o->insert(o->end(), static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    }, &out, w, h, 4, rgba.data(), w * 4);
    return out;
}

namespace {
double fx(Fixed v) { return v.toDouble(); }

bool contains(const std::vector<uint8_t>& v, uint8_t s) { return std::find(v.begin(), v.end(), s) != v.end(); }

// Player colours for frames (slot 0 = neutral grey).
void slotColor(uint8_t slot, uint8_t c[3]) {
    static const uint8_t pal[9][3] = {{150, 150, 150}, {66, 135, 245}, {235, 72, 72}, {80, 200, 120}, {240, 200, 60},
                                      {170, 100, 230}, {60, 210, 220}, {245, 140, 50}, {230, 110, 180}};
    const auto& p = pal[slot < 9 ? slot : 1 + (slot % 8)];
    c[0] = p[0]; c[1] = p[1]; c[2] = p[2];
}

struct Canvas {
    int w, h;
    std::vector<uint8_t> px;
    Canvas(int w_, int h_) : w(w_), h(h_), px(size_t(w_) * size_t(h_) * 4, 255) {}
    void put(int x, int y, const uint8_t c[3], uint8_t a = 255) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        uint8_t* p = &px[(size_t(y) * size_t(w) + size_t(x)) * 4];
        for (int i = 0; i < 3; ++i) p[i] = uint8_t((int(p[i]) * (255 - a) + int(c[i]) * a) / 255);
        p[3] = 255;
    }
    void fill(const uint8_t c[3]) { for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) put(x, y, c); }
    void rect(int x0, int y0, int x1, int y1, const uint8_t c[3], uint8_t a = 255) {
        for (int y = std::max(0, y0); y <= std::min(h - 1, y1); ++y)
            for (int x = std::max(0, x0); x <= std::min(w - 1, x1); ++x) put(x, y, c, a);
    }
    void line(int x0, int y0, int x1, int y1, const uint8_t c[3]) {
        const int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        for (int guard = 0; guard < 4 * (w + h); ++guard) {
            put(x0, y0, c);
            if (x0 == x1 && y0 == y1) break;
            const int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }
    void ring(int cx, int cy, int r, const uint8_t c[3]) {
        for (int i = 0; i < 8 * r + 8; ++i) {
            const double a = 6.283185307179586 * i / (8 * r + 8);
            for (int t = 0; t < 2; ++t) put(cx + int(std::lround((r + t) * std::cos(a))), cy + int(std::lround((r + t) * std::sin(a))), c);
        }
    }
};
} // namespace

void Observer::readIntent(Simulation& sim, Json& out) {
    out = Json();
    if (!intent_) return;
    try { out = intent_(sim.tick()); } catch (...) { out = Json(); }
}

void Observer::begin(Simulation& sim) {
    tickRate_ = std::max<uint32_t>(1, sim.tickRate());
    sampleTicks_ = cfg_.sampleTicks ? cfg_.sampleTicks : tickRate_;
    intent_ = sim.openDiagnosticSource(kIntentSource);
    players_.clear();
    watch_.clear();
    for (auto& p : sim.players()) {
        PlayerStats s;
        s.slot = p.slot; s.team = p.team; s.name = p.name; s.alive = p.alive;
        s.passive = contains(cfg_.passiveSlots, p.slot);
        players_.push_back(s);
        Watch w; w.progressTick = sim.tick(); w.commandTick = sim.tick();
        watch_.push_back(w);
    }
    Json in;
    readIntent(sim, in);
    if (in["bounds"].isArray() && in["bounds"].size() == 4) {
        for (int i = 0; i < 4; ++i) bounds_[i] = in["bounds"][size_t(i)].toDouble();
        hasBounds_ = bounds_[2] > bounds_[0] && bounds_[3] > bounds_[1];
    }
    if (in["terrain"].isObject()) terrain_ = in["terrain"];
    commandCursor_ = sim.executedCommands().size();
    lastActivityTick_ = sim.tick();
    nextTimeline_ = cfg_.timelineSeconds > 0 ? sim.tick() + uint32_t(cfg_.timelineSeconds * tickRate_) : UINT32_MAX;
}

void Observer::afterStep(Simulation& sim) {
    const uint32_t tick = sim.tick();
    if (!sim.events().empty()) lastActivityTick_ = tick;
    for (auto& e : sim.events())
        for (size_t i = 0; i < players_.size(); ++i)
            if (players_[i].slot == e.player && e.player != 0) { players_[i].events++; watch_[i].progressTick = tick; }
    const auto& cmds = sim.executedCommands();
    for (; commandCursor_ < cmds.size(); ++commandCursor_) {
        const uint8_t p = cmds[commandCursor_].player;
        for (size_t i = 0; i < players_.size(); ++i)
            if (players_[i].slot == p) { players_[i].commands++; watch_[i].commandTick = tick; }
    }
    if (tick % sampleTicks_ == 0) sample(sim);
    if (cfg_.frames && tick >= nextTimeline_) {
        captureFrame(sim, "timeline-" + std::to_string(tick / tickRate_) + "s", nullptr);
        nextTimeline_ = tick + uint32_t(cfg_.timelineSeconds * tickRate_);
    }
}

void Observer::sample(Simulation& sim) {
    const uint32_t tick = sim.tick();
    const World& world = static_cast<const Simulation&>(sim).world();
    // movement anywhere (world-frozen detection) and objects per player
    bool moved = false;
    std::vector<uint32_t> owned(players_.size(), 0);
    world.eachExistingConst<Transform>([&](Entity e, const Transform& t) {
        if (!moved && (t.pos.x != t.prevPos.x || t.pos.y != t.prevPos.y || t.pos.z != t.prevPos.z)) moved = true;
        if (const auto* o = world.tryGetConst<Owner>(e))
            for (size_t i = 0; i < players_.size(); ++i) if (players_[i].slot == o->player && o->player != 0) { ++owned[i]; break; }
    });
    if (moved) lastActivityTick_ = tick;
    for (size_t i = 0; i < players_.size(); ++i) {
        auto& s = players_[i];
        auto& w = watch_[i];
        if (const auto* p = sim.player(s.slot)) s.alive = p->alive;
        if (owned[i] != w.objects) { w.objects = owned[i]; w.progressTick = tick; }
        s.objectsPeak = std::max(s.objectsPeak, owned[i]);
        s.objectsFinal = owned[i];
        if (!s.alive || s.passive) continue;
        if (w.progressTick == tick) w.deadEndReported = false;
        if (w.commandTick == tick) w.idleReported = false;
        const double sinceProgress = double(tick - w.progressTick) / tickRate_, sinceCommand = double(tick - w.commandTick) / tickRate_;
        if (!w.deadEndReported && sinceProgress >= cfg_.deadEndSeconds && w.commandTick > w.progressTick) {
            Incident in; in.kind = IncidentKind::DeadEnd; in.player = s.slot;
            char buf[200];
            std::snprintf(buf, sizeof buf, "%s keeps issuing commands but nothing of theirs changed for %.0f s (no own event, object count %u)",
                          s.name.c_str(), sinceProgress, owned[i]);
            in.detail = buf;
            addIncident(sim, in);
            w.deadEndReported = true;
        }
        if (!w.idleReported && sinceCommand >= cfg_.idleSeconds) {
            Incident in; in.kind = IncidentKind::Idle; in.player = s.slot;
            char buf[160];
            std::snprintf(buf, sizeof buf, "%s issued no command for %.0f s while alive", s.name.c_str(), sinceCommand);
            in.detail = buf;
            addIncident(sim, in);
            w.idleReported = true;
        }
    }
    // stuck movers (needs the module's intent source)
    if (intent_) {
        Json in;
        readIntent(sim, in);
        const uint32_t stuckTicks = uint32_t(cfg_.stuckSeconds * tickRate_);
        struct Hit { uint64_t e; double x, z, gx, gz; uint8_t owner; };
        std::vector<Hit> hits;
        for (auto& m : movers_) m.second.seen = 0;
        for (auto& row : in["movers"].items()) {
            if (!row.isArray() || row.size() < 5) continue;
            const uint64_t id = uint64_t(row[size_t(0)].integer());
            const double x = row[size_t(1)].toDouble(), z = row[size_t(2)].toDouble();
            auto [it, fresh] = movers_.try_emplace(id);
            Mover& mv = it->second;
            mv.seen = 1;
            if (fresh || std::hypot(x - mv.ax, z - mv.az) > cfg_.stuckDistance) { mv.ax = x; mv.az = z; mv.anchorTick = tick; mv.reported = false; continue; }
            const double gx = row[size_t(3)].toDouble(), gz = row[size_t(4)].toDouble();
            if (std::hypot(x - gx, z - gz) <= cfg_.stuckArriveRadius) { mv.anchorTick = tick; continue; }   // waiting at the destination
            if (!mv.reported && tick - mv.anchorTick >= stuckTicks) {
                mv.reported = true;
                uint8_t owner = 0;
                if (const auto* o = world.tryGetConst<Owner>(Entity::fromPacked(id))) owner = o->player;
                hits.push_back({id, x, z, gx, gz, owner});
            }
        }
        for (auto it = movers_.begin(); it != movers_.end();) it = it->second.seen ? std::next(it) : movers_.erase(it);
        // one incident per cluster cell
        std::map<std::pair<int64_t, int64_t>, std::vector<Hit>> cells;
        const double cell = std::max(1.0, cfg_.stuckClusterCell);
        for (auto& h : hits) cells[{int64_t(std::floor(h.x / cell)), int64_t(std::floor(h.z / cell))}].push_back(h);
        for (auto& [key, list] : cells) {
            if (auto seen = stuckCells_.find(key); seen != stuckCells_.end() && seen->second < incidents_.size()) {   // same spot again
                Incident& st = incidents_[seen->second];
                st.count += uint32_t(list.size());
                st.repeats += 1;
                char buf[240];
                std::snprintf(buf, sizeof buf, "%u objects got stuck near (%.1f, %.1f) %u times (each over %.0f s), trying to reach (%.1f, %.1f)",
                              st.count, st.x, st.z, st.repeats, cfg_.stuckSeconds, st.goalX, st.goalZ);
                st.detail = buf;
                continue;
            }
            Incident st; st.kind = IncidentKind::Stuck;
            st.entity = list.front().e; st.player = list.front().owner; st.count = uint32_t(list.size());
            double sx = 0, sz = 0;
            for (auto& h : list) { sx += h.x; sz += h.z; }
            st.x = sx / double(list.size()); st.z = sz / double(list.size()); st.hasPos = true;
            st.goalX = list.front().gx; st.goalZ = list.front().gz; st.hasGoal = true;
            char buf[220];
            std::snprintf(buf, sizeof buf, "%u object%s stuck near (%.1f, %.1f) for %.0f s, trying to reach (%.1f, %.1f)", st.count,
                          st.count == 1 ? "" : "s", st.x, st.z, cfg_.stuckSeconds, st.goalX, st.goalZ);
            st.detail = buf;
            const size_t before = incidents_.size();
            addIncident(sim, st);
            if (incidents_.size() > before) stuckCells_[key] = before;
        }
    }
    // the whole world froze
    if (sim.result() == 0) {
        const double quiet = double(tick - lastActivityTick_) / tickRate_;
        if (quiet < cfg_.frozenSeconds) frozenReported_ = false;
        else if (!frozenReported_) {
            Incident in; in.kind = IncidentKind::Frozen;
            char buf[120];
            std::snprintf(buf, sizeof buf, "nothing moved and no event happened for %.0f s", quiet);
            in.detail = buf;
            addIncident(sim, in);
            frozenReported_ = true;
        }
    }
}

void Observer::addIncident(Simulation& sim, Incident in) {
    if (incidents_.size() >= cfg_.maxIncidents) { ++dropped_; return; }
    in.tick = in.tick ? in.tick : sim.tick();
    if (cfg_.frames && frames_.size() < cfg_.maxFrames)
        in.frame = captureFrame(sim, "incident-" + std::to_string(incidents_.size() + 1), &in);
    incidents_.push_back(std::move(in));
}

void Observer::noteCrash(Simulation& sim, const std::string& what) {
    Incident in; in.kind = IncidentKind::Crash; in.detail = what;
    addIncident(sim, in);
}

void Observer::noteScriptError(Simulation& sim, const std::string& what) {
    Incident in; in.kind = IncidentKind::ScriptError; in.detail = what;
    addIncident(sim, in);
}

void Observer::finish(Simulation& sim, bool timeLimit) {
    if (finished_) return;
    finished_ = true;
    endTick_ = sim.tick();
    try { result_ = sim.result(); } catch (...) { result_ = 0; }
    for (size_t i = 0; i < players_.size(); ++i)
        if (const auto* p = sim.player(players_[i].slot)) players_[i].alive = p->alive;
    if (timeLimit && result_ == 0) {
        Incident in; in.kind = IncidentKind::Timeout;
        char buf[120];
        std::snprintf(buf, sizeof buf, "no winner after %.0f game seconds (stalemate or unreachable objective)", double(endTick_) / tickRate_);
        in.detail = buf;
        addIncident(sim, in);
    }
    if (cfg_.frames) captureFrame(sim, "final", nullptr);
}

int Observer::captureFrame(Simulation& sim, const std::string& label, const Incident* focus) {
    // the final frame is always kept, even past maxFrames
    if (label != "final" && frames_.size() >= cfg_.maxFrames) return -1;
    const World& world = static_cast<const Simulation&>(sim).world();
    double b[4];
    if (hasBounds_) std::copy(bounds_, bounds_ + 4, b);
    else {
        b[0] = b[1] = 1e300; b[2] = b[3] = -1e300;
        world.eachExistingConst<Transform>([&](Entity, const Transform& t) {
            b[0] = std::min(b[0], fx(t.pos.x)); b[1] = std::min(b[1], fx(t.pos.z));
            b[2] = std::max(b[2], fx(t.pos.x)); b[3] = std::max(b[3], fx(t.pos.z));
        });
        if (b[0] > b[2]) { b[0] = b[1] = 0; b[2] = b[3] = 64; }
        const double pad = std::max(4.0, 0.05 * std::max(b[2] - b[0], b[3] - b[1]));
        b[0] -= pad; b[1] -= pad; b[2] += pad; b[3] += pad;
    }
    const int N = std::clamp(cfg_.frameSize, 64, 2048);
    const double span = std::max(b[2] - b[0], b[3] - b[1]);
    const double scale = double(N - 1) / std::max(1e-6, span);
    auto toPx = [&](double x, double z, int& px, int& py) { px = int(std::lround((x - b[0]) * scale)); py = int(std::lround((z - b[1]) * scale)); };
    // the canvas follows the world rectangle's aspect: the long side is frameSize pixels
    const int W = std::max(16, int(std::lround((b[2] - b[0]) * scale)) + 1), H = std::max(16, int(std::lround((b[3] - b[1]) * scale)) + 1);
    Canvas c(W, H);
    const uint8_t bg[3] = {22, 26, 32}, grid[3] = {38, 44, 54}, rock[3] = {70, 64, 58}, red[3] = {255, 60, 60}, gold[3] = {255, 210, 70};
    c.fill(bg);
    if (terrain_.isObject()) {   // blocked cells over bounds
        const int tw = int(terrain_.getInt("w")), th = int(terrain_.getInt("h"));
        const auto& rows = terrain_["rows"].items();
        if (tw > 0 && th > 0 && rows.size() == size_t(th)) {
            const double cw = (b[2] - b[0]) / tw, ch = (b[3] - b[1]) / th;
            for (int ty = 0; ty < th; ++ty) {
                const std::string r = rows[size_t(ty)].str();
                for (int tx = 0; tx < tw && tx < int(r.size()); ++tx) {
                    if (r[size_t(tx)] != '#') continue;
                    int x0, y0, x1, y1;
                    toPx(b[0] + tx * cw, b[1] + ty * ch, x0, y0);
                    toPx(b[0] + (tx + 1) * cw, b[1] + (ty + 1) * ch, x1, y1);
                    c.rect(x0, y0, x1 - 1, y1 - 1, rock);
                }
            }
        }
    }
    for (int i = 1; i < 8; ++i) {   // light grid, 1/8 of the span
        const int px = i * W / 8, py = i * H / 8;
        for (int k = 0; k < H; k += 2) c.put(px, k, grid, 140);
        for (int k = 0; k < W; k += 2) c.put(k, py, grid, 140);
    }
    world.eachExistingConst<Transform>([&](Entity e, const Transform& t) {
        uint8_t col[3];
        const auto* o = world.tryGetConst<Owner>(e);
        slotColor(o ? o->player : 0, col);
        int px, py;
        toPx(fx(t.pos.x), fx(t.pos.z), px, py);
        const int r = (o && o->player) ? std::max(1, N / 160) : std::max(0, N / 320);
        c.rect(px - r, py - r, px + r, py + r, col);
    });
    if (focus && focus->hasPos) {
        int px, py;
        toPx(focus->x, focus->z, px, py);
        if (focus->hasGoal) {
            int gx, gy;
            toPx(focus->goalX, focus->goalZ, gx, gy);
            c.line(px, py, gx, gy, gold);
            c.ring(gx, gy, 3, gold);
        }
        c.ring(px, py, std::max(6, N / 40), red);
    } else if (focus) {   // world / player incidents: red border
        for (int k = 0; k < 3; ++k) { c.rect(k, 0, k, H - 1, red); c.rect(W - 1 - k, 0, W - 1 - k, H - 1, red); c.rect(0, k, W - 1, k, red); c.rect(0, H - 1 - k, W - 1, H - 1 - k, red); }
    }
    Frame f;
    f.tick = sim.tick();
    f.label = label;
    f.png = encodePng(W, H, c.px);
    frames_.push_back(std::move(f));
    return int(frames_.size()) - 1;
}

Json Observer::toJson(const Simulation& sim, const std::string& framePrefix) const {
    Json r = Json::object();
    r.set("schema", Json::string("aiverse.playtest.run/1"));
    const uint32_t end = finished_ ? endTick_ : sim.tick();
    r.set("ticks", Json::number(int64_t(end)));
    r.set("tickRate", Json::number(int64_t(tickRate_)));
    r.set("seconds", Json::number(double(end) / tickRate_, 1));
    r.set("result", Json::number(int64_t(result_)));
    r.set("stuckDetection", Json::fromBool(bool(intent_)));
    Json ps = Json::array();
    for (auto& s : players_) {
        Json p = Json::object();
        p.set("slot", Json::number(int64_t(s.slot)));
        p.set("name", Json::string(s.name));
        p.set("team", Json::number(int64_t(s.team)));
        p.set("alive", Json::fromBool(s.alive));
        p.set("passive", Json::fromBool(s.passive));
        p.set("won", Json::fromBool(result_ > 0 && s.team == result_));
        p.set("commands", Json::number(int64_t(s.commands)));
        p.set("events", Json::number(int64_t(s.events)));
        p.set("objectsPeak", Json::number(int64_t(s.objectsPeak)));
        p.set("objectsFinal", Json::number(int64_t(s.objectsFinal)));
        if (!s.counters.empty()) {
            Json c = Json::object();
            for (auto& [k, v] : s.counters) c.set(k, Json::number(v));
            p.set("counters", c);
        }
        ps.push(p);
    }
    r.set("players", ps);
    Json inc = Json::array();
    for (auto& i : incidents_) {
        Json j = Json::object();
        j.set("kind", Json::string(incidentKindName(i.kind)));
        j.set("failure", Json::fromBool(incidentIsFailure(i.kind)));
        j.set("tick", Json::number(int64_t(i.tick)));
        j.set("second", Json::number(double(i.tick) / tickRate_, 1));
        if (i.player) j.set("player", Json::number(int64_t(i.player)));
        if (i.entity) j.set("entity", Json::number(int64_t(i.entity)));
        if (i.count > 1) j.set("count", Json::number(int64_t(i.count)));
        if (i.repeats > 1) j.set("repeats", Json::number(int64_t(i.repeats)));
        if (i.hasPos) { Json p = Json::array(); p.push(Json::number(i.x, 2)); p.push(Json::number(i.z, 2)); j.set("pos", p); }
        if (i.hasGoal) { Json g = Json::array(); g.push(Json::number(i.goalX, 2)); g.push(Json::number(i.goalZ, 2)); j.set("goal", g); }
        j.set("detail", Json::string(i.detail));
        if (i.frame >= 0 && size_t(i.frame) < frames_.size()) j.set("frame", Json::string(framePrefix + frames_[size_t(i.frame)].label + ".png"));
        inc.push(j);
    }
    r.set("incidents", inc);
    if (dropped_) r.set("droppedIncidents", Json::number(int64_t(dropped_)));
    Json fr = Json::array();
    for (auto& f : frames_) {
        Json j = Json::object();
        j.set("label", Json::string(f.label));
        j.set("tick", Json::number(int64_t(f.tick)));
        j.set("path", Json::string(framePrefix + f.label + ".png"));
        fr.push(j);
    }
    r.set("frames", fr);
    return r;
}

} // namespace aiverse::playtest
