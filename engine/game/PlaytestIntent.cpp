// "playtest.intent" diagnostic source of the GameCore host (PlaytestHost.h, docs/playtest.md). Separate from the match
// driver so packaged clients link only this small read-only snapshot, not the observer, report or PNG encoder.
// Read-only diagnostic snapshot, opened only by playtest tools and sampled once per game second (control / I/O code).
#include "PlaytestHost.h"
#include <algorithm>
#include "GameCore.h"

namespace aiverse::game {

void registerPlaytestIntent(Simulation& sim, GameCore& core) {
    (void)core;
    sim.registerDiagnosticSource(playtest::kIntentSource, [&sim]() -> Simulation::DiagnosticReader {
        Simulation* s = &sim;
        return [s](uint64_t) -> Json {
            const World& w = static_cast<const Simulation*>(s)->world();
            Json out = Json::object();
            const auto* gs = w.resourceConst<GameState>();
            if (gs && !gs->grid.sphere() && gs->grid.w > 0 && gs->grid.h > 0) {
                const auto& g = gs->grid;
                Json b = Json::array();
                b.push(Json::number(int64_t(0))); b.push(Json::number(int64_t(0)));
                b.push(Json::number(int64_t(g.w))); b.push(Json::number(int64_t(g.h)));
                out.set("bounds", b);
                const int step = std::max(1, (std::max(g.w, g.h) + 159) / 160);   // at most ~160 cells per side
                const int tw = (g.w + step - 1) / step, th = (g.h + step - 1) / step;
                Json rows = Json::array();
                bool anyBlocked = false;
                for (int ty = 0; ty < th; ++ty) {
                    std::string r(size_t(tw), '.');
                    for (int tx = 0; tx < tw; ++tx) {
                        const int x = std::min(g.w - 1, tx * step + step / 2), y = std::min(g.h - 1, ty * step + step / 2);
                        if (!g.passable(x, y, kLayerGround)) { r[size_t(tx)] = '#'; anyBlocked = true; }
                    }
                    rows.push(Json::string(std::move(r)));
                }
                if (anyBlocked) {
                    Json t = Json::object();
                    t.set("w", Json::number(int64_t(tw))); t.set("h", Json::number(int64_t(th)));
                    t.set("rows", rows);
                    out.set("terrain", t);
                }
            }
            Json movers = Json::array();
            w.eachExistingConst<Mobile>([&](Entity e, const Mobile& m) {
                if (!m.moving) return;
                const auto* t = w.tryGetConst<Transform>(e);
                if (!t) return;
                Json row = Json::array();
                row.push(Json::number(int64_t(e.packed())));
                row.push(Json::number(t->pos.x.toDouble(), 2)); row.push(Json::number(t->pos.z.toDouble(), 2));
                row.push(Json::number(m.goal.x.toDouble(), 2)); row.push(Json::number(m.goal.z.toDouble(), 2));
                movers.push(std::move(row));
            });
            out.set("movers", movers);
            return out;
        };
    });
}

} // namespace aiverse::game
