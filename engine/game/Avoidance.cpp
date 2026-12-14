// Local avoidance: ORCA / RVO2-style reciprocal velocity obstacles in fixed point (no floats), plus
// the yield rule: idle allies in the way are asked to step to a free side cell (and walk back later)
// instead of being treated as walls, so a unit can pass a gap of standing units.
//
// Per moving agent: up to `movement.neighbors` nearest agents (spatial hash, sorted by distance then
// entity index) become half-plane constraints on its velocity; the 2D linear program (RVO2's
// linearProgram1/2/3) picks the velocity closest to the preferred one. Cost is O(agents * K^2).
#include "Internal.h"
#include "engine/spatial/DenseCellLists.h"
#include "Driving.h"
#include "engine/core/SweptShapes.h"
#include "engine/nav/Orca.h"
#include "engine/nav/OrcaGpuBatch.h"
#include <algorithm>
#include <chrono>

namespace aiverse::game {
using namespace detail;

// ORCA itself (half-planes and RVO2's linear program) lives in SPATIUM: engine/nav/Orca.h.
namespace {
using Line = nav::OrcaLine;
Real det(Vec2 a, Vec2 b) { return nav::orcaDet(a, b); }
Vec2 normalize(Vec2 v) { return nav::orcaNormalize(v); }
const int kOrcaTwin = compute::computeTwinIndex("nav.orca");
} // namespace

void GameCore::OrcaGpuDeleter::operator()(nav::OrcaGpuBatch* p) const { delete p; }

// Pipelined avoidance (rules movement.avoidanceTiming "pipelined"): the ORCA batch recorded on tick N, solved before tick
// N + 1 applies it. The layout is the GPU batch's: entries [0, S) are the solved agents with their neighbour rows,
// then every agent and every static collider as list-less neighbours. `bodies` keeps the same entries in Real for
// the CPU solve, so the CPU and the GPU twin solve exactly the same packet.
struct GameCore::AvoidanceJob {
    struct Body { Vec2 p, v, pref; Real r, speed; };
    uint32_t applyTick = 0;
    uint64_t restoreSerial = 0, id = 0;
    bool wantAsync = false, wantBlocking = false, submitted = false;
    uint32_t k = 0;
    Real invTH{}, invDt{};
    std::vector<Entity> entities;   // [0, S)
    std::vector<Body> bodies;       // [0, S + N + M)
    std::vector<nav::GpuOrcaAgent> packed;
    std::vector<uint32_t> table;    // (k + 1) per entry: count, then target entry | 0x80000000 (responsibility 1/2)
    std::shared_ptr<nav::OrcaGpuBatch::AsyncResult> slot;
};
void GameCore::AvoidanceJobDeleter::operator()(AvoidanceJob* p) const { delete p; }

void GameCore::setOrcaAvailability() {
    if (!compute_.policy) return;
    compute_.policy->setGpuAvailable(kOrcaTwin, (computeDevice_ && nav::GpuOrca::supported(*computeDevice_)) ||
                                                    (asyncDevice_ && nav::GpuOrca::residentSupported(*asyncDevice_)));
}

void GameCore::setCompute(const compute::ComputeContext& ctx, gfx::Device* device) {
    if (device != computeDevice_) { orcaGpu_.reset(); liquaGpu_.reset(); }   // GPU buffers belong to the old device
    compute_ = ctx;
    computeDevice_ = device;
    setOrcaAvailability();
    setLiquaCompute();
}

void GameCore::setAsyncCompute(gfx::Device* device) {
    if (device != asyncDevice_) {
        orcaAsync_.reset();   // buffers belong to the old device; a batch in flight there is solved on the CPU
        if (avoidanceJob_) avoidanceJob_->slot.reset();
    }
    asyncDevice_ = device;
    setOrcaAvailability();
}

void GameCore::submitAsyncCompute(gfx::Device& device) {
    AvoidanceJob* j = avoidanceJob_.get();
    if (!j || j->submitted || !j->wantAsync || asyncDevice_ != &device) return;
    j->submitted = true;   // one attempt per batch
    if (!orcaAsync_) orcaAsync_.reset(new nav::OrcaGpuBatch());
    auto slot = std::make_shared<nav::OrcaGpuBatch::AsyncResult>();
    if (orcaAsync_->submit(device, compute_.profiler, j->packed, j->table, j->k, j->invTH, j->invDt, j->id, slot)) {
        j->slot = std::move(slot);
        ++asyncStats_.submitted;
    } else if (!orcaAsync_->ready(device) && compute_.policy) {
        compute_.policy->setGpuAvailable(kOrcaTwin, computeDevice_ && nav::GpuOrca::supported(*computeDevice_));   // kernels refused
    }
}

void GameCore::collectAvoidance(Simulation& sim) {
    if (!avoidanceJob_) return;
    std::unique_ptr<AvoidanceJob, AvoidanceJobDeleter> job = std::move(avoidanceJob_);
    // a load or a state restore since the batch was recorded: its Mobile::plan came with the restored state
    if (job->applyTick != sim.tick() || job->restoreSerial != sim.stateRestoreSerial()) return;
    const uint32_t S = uint32_t(job->entities.size());
    std::vector<Vec2> v;
    if (job->slot && job->slot->done && job->slot->ok && job->slot->id == job->id && job->slot->velocities.size() >= S) {
        v.assign(job->slot->velocities.begin(), job->slot->velocities.begin() + S);
        ++asyncStats_.gpuApplied;
    } else if (job->wantBlocking && computeDevice_) {
        if (!orcaGpu_) orcaGpu_.reset(new nav::OrcaGpuBatch());
        if (orcaGpu_->run(*computeDevice_, compute_.profiler, job->packed, job->table, job->k, job->invTH, job->invDt, v)) v.resize(S);
        else { v.clear(); if (compute_.policy) compute_.policy->setGpuAvailable(kOrcaTwin, false); }
    }
    if (v.size() != S) {
        const auto t0 = std::chrono::steady_clock::now();
        v.resize(S);
        std::vector<Line> lines;
        for (uint32_t s = 0; s < S; ++s) {
            const AvoidanceJob::Body& a = job->bodies[s];
            const uint32_t* row = job->table.data() + size_t(s) * (job->k + 1);
            lines.clear();
            for (uint32_t i = 0; i < row[0]; ++i) {
                const AvoidanceJob::Body& b = job->bodies[row[1 + i] & 0x7fffffffu];
                const Real resp = (row[1 + i] & 0x80000000u) ? kHalf : kOne;
                lines.push_back(nav::orcaAgentLine(a.p, a.v, a.r, b.p, b.v, b.r, job->invTH, job->invDt, resp));
            }
            v[s] = nav::orcaSolve(lines, a.speed, a.pref);
        }
        ++asyncStats_.cpuSolved;
        if (compute_.profiler)
            compute_.profiler->addCall(kOrcaTwin, compute::ComputePath::Cpu,
                                       uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()));
    }
    World& w = sim.world();
    for (uint32_t s = 0; s < S; ++s)
        if (Mobile* m = w.alive(job->entities[s]) ? w.tryGet<Mobile>(job->entities[s]) : nullptr) {
            m->plan = v[s];
            m->planTick = job->applyTick;
        }
}

void GameCore::moveAgents(Simulation& sim) {
    World& w = sim.world();
    GameState& gs = state(sim);
    MapGrid& g = gs.grid;
    const Real dt = sim.dt();
    const uint32_t tick = sim.tick();
    const Real invTH = kOne / fxMax(rules_.movement.timeHorizon, Real::fromRatio(1, 10));
    const Real invDt = kOne / dt;
    const int K = rules_.movement.neighbors;
    const bool pipelined = rules_.movement.pipelinedAvoidance;
    if (pipelined) collectAvoidance(sim);   // last tick's batch: velocities for this tick (Mobile::plan)
    // ORCA solve path ("nav.orca"): the policy picks CPU or the GPU twin; both give bit-identical velocities. On the
    // GPU each moving agent records its neighbour list (agents, then static colliders appended as zero-velocity
    // pseudo agents) instead of solving, and one batch solves them all after the loop.
    const uint32_t orcaK = uint32_t(std::max(0, 2 * K));
    bool orcaOnGpu = computeDevice_ && compute_.policy && orcaK > 0 && orcaK <= nav::kGpuOrcaMaxNeighbours;
    std::vector<uint32_t> orcaSolveList;                  // agents solved this tick, in loop order
    std::vector<uint32_t> orcaNb;                         // per solved agent: count + orcaK entries
    std::vector<std::pair<Vec2, Real>> orcaStatics;      // static colliders seen (position, radius)
    uint64_t orcaCpuNs = 0;

    #include "PedestrianVehicles.inc"
    struct Agent { Entity e; Vec2 p, v, pref, nv; Real r, speed; uint8_t layer, owner; bool moving, idle; int32_t goal = -1, arrived = -1; };
    std::vector<Agent> agents;
    std::vector<int32_t> byIndex;
    w.each<Mobile, Unit, Transform>([&](Entity e, Mobile& m, Unit& u, Transform& tr) {
        if (u.flags & kUnitOffMap) return;
        if (u.flags & kUnitPossessed) {   // directly controlled heroes (DirectControl.cpp) are moving obstacles; other possessed units are ignored
            Vec3 hv;
            if (!directControl_ || !directControl_->active() || !directControl_->heroVelocity(sim, e, hv)) return;
            if (byIndex.size() <= e.index) byIndex.resize(e.index + 1, -1);
            byIndex[e.index] = int32_t(agents.size());
            agents.push_back(Agent{e, tr.pos.xz(), hv.xz(), {}, {}, rules_.types[u.type].radius, Real{}, rules_.types[u.type].layer, w.get<Owner>(e).player, false, false});
            return;
        }
        if (rules_.lanes.enabled && w.has<LaneWalker>(e)) return;
        const UnitType& t = rules_.types[u.type];
        Agent a{e, tr.pos.xz(), m.vel.xz(), {}, {}, t.radius, Real{}, t.layer, w.get<Owner>(e).player, false, false};
        auto* b = w.tryGet<Buffs>(e);
        const bool stunned = (b && b->stunUntil > tick) || (rules_.advancedEffects && (statusFlags(sim, e) & (kStStun | kStRoot)));
        if (m.moving && !stunned && !m.pathWait) {
            if (m.goalRadius > Real{} && dist2D(tr.pos, m.goal) <= m.goalRadius) { m.moving = false; m.path.clear(); }
            Real speed = stat(sim, e, Stat::Speed);
            int cx, cy; g.cellXY(tr.pos, cx, cy);
            if (rules_.roadNetwork.enabled && g.inside(cx, cy) && (g.flags[size_t(g.index(cx, cy))] & kCellRoad)) speed = speed * rules_.roadNetwork.speed;
            a.speed = speed;
            while (m.moving && m.pathPos < m.path.size()) {
                Vec2 d = (m.path[m.pathPos] - tr.pos).xz();
                Real len = d.length();
                if (len > Real::fromRatio(1, 20)) {
                    if (g.hf && (t.layer & kLayerGround)) a.speed = speed = speed * slopeSpeed(sim, tr.pos, d / len); // uphill slower
                    a.pref = d / len * fxMin(speed, len * invDt);
                    break;
                }
                if (++m.pathPos >= m.path.size()) { m.moving = false; m.path.clear(); }
            }
            if (m.pathPos >= m.path.size() && m.moving) { m.moving = false; m.path.clear(); }
            a.moving = m.moving;
        }
        if (auto* cw = traffic_ && traffic_->active() ? w.tryGet<CrossingWait>(e) : nullptr) cw->reason = 0;
        if(a.moving && !vehicleBodies.empty()){   // (no vehicles: nothing to walk round)
            const Vec2 goal=m.pathPos<m.path.size()?m.path[m.pathPos].xz():m.goal.xz();
            const Vec2 waypoint=vehicleDetour(e,a.p,goal,a.r);
            if(waypoint!=goal){auto delta=waypoint-a.p;a.pref=q16(delta.lengthSq())?normalize(delta)*fxMin(a.speed,delta.length()*invDt):Vec2{};}
            if(vehicleCrossingWait(e,a.p,a.pref,a.r)){a.pref={};a.speed={};a.v={};}
        }
        if (!a.moving) { m.vel = {}; a.v = {}; }
        if (a.moving && m.flow) a.goal = m.flowGoalCell;   // flow-field crowds (movement.flowField only)
        if (!a.moving) a.arrived = m.flowArrived;
        auto* ord = w.tryGet<Orders>(e);
        a.idle = !a.moving && (!ord || ord->queue.empty()) && !(u.flags & kUnitHold) && !(w.tryGet<Combat>(e) && w.alive(w.get<Combat>(e).target));
        if (byIndex.size() <= e.index) byIndex.resize(e.index + 1, -1);
        byIndex[e.index] = int32_t(agents.size());
        agents.push_back(a);
    });

    for(const auto&v:vehicleBodies)for(int i=-1;i<=1;++i){
        const Real extent=fxMax(Real{},v.length-v.width);
        agents.push_back(Agent{v.e,v.pos+v.axis*(extent*i),{}, {}, {},v.width+Real::fromRatio(4,100),Real{},kLayerGround,0,false,false});
    }
    struct YieldReq { Entity who, mover; Vec2 moverPos, dir; Real clear; };
    std::vector<YieldReq> yields;
    std::vector<Line> lines;
    std::vector<std::pair<Real, int32_t>> nb;
    // Neighbour lookup: a one-cell grid over the agents (exactly the spatial-hash candidates within `reach`: the
    // hash query covers at least `reach` around the agent), and the distance order is sorted only as far as it
    // is read (the order is total: ties by entity index).
    const bool cellGrid = !genericSeparation;
    thread_local spatial::DenseCellLists cells;   // SPATIUM one-cell grid (members in ascending agent index)
    const int gw = std::max(1, g.w), gh = std::max(1, g.h);
    if (cellGrid)
        cells.build(gw, gh, agents.size(), [&](size_t i) {
            return spatial::DenseCellLists::clampedCell(agents[i].p.x.floorInt(), agents[i].p.y.floorInt(), gw, gh);
        });
    bool gpuChosen = false;
    if (compute_.policy)   // the policy also learns the batch size from this call
        gpuChosen = compute_.choose(kOrcaTwin, {uint32_t(agents.size()), false, true}) == compute::ComputePath::Gpu;
    orcaOnGpu = gpuChosen && orcaOnGpu;
    // pipelined: every tick records the batch (neighbour rows, as for the GPU) and applies last tick's velocities
    const bool orcaBatch = orcaOnGpu || (pipelined && orcaK > 0);
    std::vector<uint32_t> orcaRow;   // neighbour entries of the agent being processed (GPU path)
    auto nearer = [&](const std::pair<Real, int32_t>& x, const std::pair<Real, int32_t>& y) {
        return x.first != y.first ? x.first < y.first : agents[size_t(x.second)].e.index < agents[size_t(y.second)].e.index;
    };
    for (auto& a : agents) {
        a.nv = a.pref;
        if (!a.moving) continue;
        const bool air = a.layer & kLayerAir;
        Real reach = a.speed * rules_.movement.timeHorizon + a.r + Real::fromRatio(3, 2);
        nb.clear();
        size_t sorted = 0;
        if (cellGrid) {
            const Real reachSq = reach * reach;
            const auto window = cells.clampedRect((a.p.x - reach).floorInt(), (a.p.y - reach).floorInt(),
                                                  (a.p.x + reach).floorInt(), (a.p.y + reach).floorInt());
            cells.visit(window, [&](size_t j) {
                const Agent& b = agents[j];
                if (b.e == a.e) return;
                if (!(b.layer & a.layer) && !((b.layer | a.layer) == (kLayerGround | kLayerSandOnly))) return;
                if (a.goal >= 0 && b.goal == a.goal && b.owner == a.owner) return;   // same flow crowd: skipped below anyway
                Real d2 = (b.p - a.p).lengthSq();
                if (d2 > reachSq) return;
                nb.push_back({d2, int32_t(j)});
            });
            sorted = std::min(nb.size(), size_t(2 * K + 8));
            std::partial_sort(nb.begin(), nb.begin() + std::ptrdiff_t(sorted), nb.end(), nearer);
        } else {
            gs.hash.query({a.p.x, Real{}, a.p.y}, reach, [&](Entity o) {
                if (o == a.e || o.index >= byIndex.size() || byIndex[o.index] < 0) return;
                const Agent& b = agents[size_t(byIndex[o.index])];
                if (!(b.layer & a.layer) && !((b.layer | a.layer) == (kLayerGround | kLayerSandOnly))) return;
                if (a.goal >= 0 && b.goal == a.goal && b.owner == a.owner) return;
                Real d2 = (b.p - a.p).lengthSq();
                if (d2 > reach * reach) return;
                nb.push_back({d2, byIndex[o.index]});
            });
            std::sort(nb.begin(), nb.end(), nearer);
            sorted = nb.size();
        }
        lines.clear();
        orcaRow.clear();
        Vec2 dir = normalize(a.pref);
        int used = 0;
        for (size_t ni = 0; ni < nb.size(); ++ni) {
            if (used >= K) break;
            if (ni == sorted) { std::sort(nb.begin() + std::ptrdiff_t(sorted), nb.end(), nearer); sorted = nb.size(); }
            const int32_t bi = nb[ni].second;
            const Agent& b = agents[size_t(bi)];
            const bool ally = b.owner == a.owner || (b.owner != 0 && a.owner != 0 && b.owner != kHostileNeutral && a.owner != kHostileNeutral && sim.allied(a.owner, b.owner));
            // same flow-field goal: no velocity obstacle between followers (they move the same way; separation keeps
            // bodies apart), and those that already arrived are not asked to yield (arrival contagion stops the mover)
            if (a.goal >= 0 && ally && b.goal == a.goal) continue;
            if (a.goal >= 0 && ally && b.arrived == a.goal) {   // settled part of the crowd: a static obstacle to go around
                ++used;
                if (orcaBatch) orcaRow.push_back(uint32_t(bi));
                else lines.push_back(nav::orcaAgentLine(a.p, a.v, a.r, b.p, b.v, b.r, invTH, invDt, kOne));
                continue;
            }
            if (ally && b.idle && !air) {
                // idle ally in the way: ask it to step aside, push through meanwhile (separation)
                Vec2 rel = b.p - a.p;
                Real ahead = rel.dot(dir), side = fxAbs(det(dir, rel)), clear = a.r + b.r;
                if (ahead > Real{} && ahead < clear + fxMax(kHalf, a.speed) && side < clear && (tick + a.e.index) % 5 == 0)
                    yields.push_back({b.e, a.e, a.p, dir, clear});
                continue;
            }
            ++used;
            Real resp = b.moving ? kHalf : kOne;   // standing units don't dodge: take the whole avoidance
            if (orcaBatch) orcaRow.push_back(uint32_t(bi) | (b.moving ? 0x80000000u : 0u));
            else lines.push_back(nav::orcaAgentLine(a.p, a.v, a.r, b.p, b.v, b.r, invTH, invDt, resp));
        }
        // static colliders (Colliders.h) on the swept path: obstacles that never move, so the walker takes the
        // whole avoidance. The sweep (the "ray" along the wish over the time horizon, widened by both radii) skips
        // the circles beside or behind the path; with none on it there is nothing to add.
        if (!gs.colliders.empty() && !air) {
            const Vec2 ray = a.pref * rules_.movement.timeHorizon;
            const Real rayLenSq = ray.lengthSq();
            int added = 0;
            Real nearestAhead = Real::fromInt(-1);
            Vec2 aside{};
            gs.colliders.query(a.p, reach, a.layer, [&](size_t, const StaticColliders::Item& c) {
                if (added >= K) return;
                const Vec2 rel = c.p - a.p;
                Real along = rayLenSq > Real{} ? rel.dot(ray) / rayLenSq : Real{};
                along = fxClamp(along, Real{}, kOne);
                const Vec2 off = rel - ray * along;
                const Real clear = a.r + c.r + Real::fromRatio(1, 8);
                if (off.lengthSq() > clear * clear) return;
                if (orcaBatch) {   // pseudo agent index resolved after the loop (statics follow the agents)
                    orcaRow.push_back(uint32_t(orcaStatics.size()) | 0x40000000u);
                    orcaStatics.push_back({c.p, c.r});
                } else {
                    lines.push_back(nav::orcaAgentLine(a.p, a.v, a.r, c.p, Vec2{}, c.r, invTH, invDt, kOne));
                }
                ++added;
                // the nearest circle ahead decides the side to pass it on: away from its centre, the right-hand side
                // when it is dead ahead (ORCA alone only slows a walker aimed at the centre of a static circle)
                const Real ahead = rel.dot(dir);
                if (ahead <= Real{} || (nearestAhead >= Real{} && ahead >= nearestAhead)) return;
                nearestAhead = ahead;
                const Vec2 lateral = rel - dir * ahead;   // from the path to the centre
                const Real side = lateral.length();
                const Vec2 away = side > Real::fromRatio(1, 64) ? Vec2{} - lateral / side : Vec2{dir.y, Real{} - dir.x};
                aside = away * (a.speed * fxMax(Real{}, kOne - side / clear));
            });
            if (nearestAhead > Real{} && (aside.x != Real{} || aside.y != Real{})) {
                const Real want = a.pref.length();
                const Vec2 turned = a.pref + aside;
                if (turned.lengthSq() > Real{}) a.pref = normalize(turned) * want;
                a.nv = a.pref;
            }
        }
        if (orcaBatch ? orcaRow.empty() : lines.empty()) continue;
        if (orcaBatch) {
            orcaSolveList.push_back(uint32_t(&a - agents.data()));
            orcaNb.push_back(uint32_t(orcaRow.size()));
            orcaNb.insert(orcaNb.end(), orcaRow.begin(), orcaRow.end());
            orcaNb.resize(orcaNb.size() + (orcaK - orcaRow.size()), 0u);
            continue;
        }
        const auto t0 = compute_.profiler ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        a.nv = nav::orcaSolve(lines, a.speed, a.pref);
        if (compute_.profiler)
            orcaCpuNs += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    }
    if (pipelined && !orcaSolveList.empty()) {
        // record this tick's batch for the next tick, and apply the one recorded last tick (planTick == tick)
        auto job = std::unique_ptr<AvoidanceJob, AvoidanceJobDeleter>(new AvoidanceJob());
        const uint32_t S = uint32_t(orcaSolveList.size()), N = uint32_t(agents.size());
        auto target = [&](uint32_t e) { return (e & 0x40000000u) ? S + N + (e & 0x3fffffffu) : S + (e & 0x3fffffffu); };
        job->applyTick = tick + 1;
        job->restoreSerial = sim.stateRestoreSerial();
        job->id = ++avoidanceJobSeq_;
        job->k = orcaK;
        job->invTH = invTH;
        job->invDt = invDt;
        job->wantAsync = gpuChosen && asyncDevice_ && orcaK <= nav::kGpuOrcaMaxNeighbours;
        job->wantBlocking = !job->wantAsync && orcaOnGpu;
        job->bodies.reserve(size_t(S) + N + orcaStatics.size());
        for (uint32_t i : orcaSolveList) {
            const Agent& a = agents[i];
            job->entities.push_back(a.e);
            job->bodies.push_back({a.p, a.v, a.pref, a.r, a.speed});
        }
        for (const Agent& a : agents) job->bodies.push_back({a.p, a.v, a.pref, a.r, a.speed});
        for (const auto& [p, r] : orcaStatics) job->bodies.push_back({p, Vec2{}, Vec2{}, r, Real{}});
        job->table.assign(job->bodies.size() * (orcaK + 1), 0u);
        for (uint32_t s = 0; s < S; ++s) {
            const uint32_t* row = orcaNb.data() + size_t(s) * (orcaK + 1);
            uint32_t* out = job->table.data() + size_t(s) * (orcaK + 1);
            out[0] = row[0];
            for (uint32_t j = 0; j < row[0]; ++j) out[1 + j] = target(row[1 + j] & 0x7fffffffu) | (row[1 + j] & 0x80000000u);
        }
        if (job->wantAsync || job->wantBlocking) {
            job->packed.reserve(job->bodies.size());
            for (const auto& b : job->bodies) job->packed.push_back(nav::packGpuOrcaAgent(b.p, b.v, b.r, b.speed, b.pref));
        }
        for (uint32_t i : orcaSolveList) {
            Agent& a = agents[i];
            if (const Mobile* m = w.tryGet<Mobile>(a.e); m && m->planTick == tick) a.nv = m->plan;
        }
        avoidanceJob_ = std::move(job);
        ++asyncStats_.batches;
    } else if (!orcaSolveList.empty()) {
        // GPU batch: entries [0, S) are the solved agents with their lists, then every agent (S + i) and every static
        // collider (S + N + j) as list-less neighbours; entry bit 0x80000000 = responsibility 1/2 as on the CPU.
        const uint32_t S = uint32_t(orcaSolveList.size()), N = uint32_t(agents.size()), M = uint32_t(orcaStatics.size());
        auto target = [&](uint32_t e) { return (e & 0x40000000u) ? S + N + (e & 0x3fffffffu) : S + (e & 0x3fffffffu); };
        std::vector<nav::GpuOrcaAgent> packed;
        packed.reserve(size_t(S) + N + M);
        for (uint32_t i : orcaSolveList) { const Agent& a = agents[i]; packed.push_back(nav::packGpuOrcaAgent(a.p, a.v, a.r, a.speed, a.pref)); }
        for (const Agent& a : agents) packed.push_back(nav::packGpuOrcaAgent(a.p, a.v, a.r, a.speed, a.pref));
        for (const auto& [p, r] : orcaStatics) packed.push_back(nav::packGpuOrcaAgent(p, Vec2{}, r, Real{}, Vec2{}));
        std::vector<uint32_t> table(packed.size() * (orcaK + 1), 0u);
        for (uint32_t s = 0; s < S; ++s) {
            const uint32_t* row = orcaNb.data() + size_t(s) * (orcaK + 1);
            uint32_t* out = table.data() + size_t(s) * (orcaK + 1);
            out[0] = row[0];
            for (uint32_t j = 0; j < row[0]; ++j) out[1 + j] = target(row[1 + j] & 0x7fffffffu) | (row[1 + j] & 0x80000000u);
        }
        if (!orcaGpu_) orcaGpu_.reset(new nav::OrcaGpuBatch());
        std::vector<Vec2> solved;
        if (orcaGpu_->run(*computeDevice_, compute_.profiler, packed, table, orcaK, invTH, invDt, solved)) {
            for (uint32_t s = 0; s < S; ++s) agents[orcaSolveList[s]].nv = solved[s];
        } else {
            // the device refused the batch: same lines on the CPU (identical result), and no GPU until the host says so
            compute_.policy->setGpuAvailable(kOrcaTwin, false);
            for (uint32_t s = 0; s < S; ++s) {
                Agent& a = agents[orcaSolveList[s]];
                const uint32_t* row = orcaNb.data() + size_t(s) * (orcaK + 1);
                lines.clear();
                for (uint32_t j = 0; j < row[0]; ++j) {
                    const uint32_t e = row[1 + j] & 0x7fffffffu;
                    const Real resp = (row[1 + j] & 0x80000000u) ? kHalf : Real::fromInt(1);
                    if (e & 0x40000000u) {
                        const auto& [p, r] = orcaStatics[e & 0x3fffffffu];
                        lines.push_back(nav::orcaAgentLine(a.p, a.v, a.r, p, Vec2{}, r, invTH, invDt, resp));
                    } else {
                        const Agent& b = agents[e];
                        lines.push_back(nav::orcaAgentLine(a.p, a.v, a.r, b.p, b.v, b.r, invTH, invDt, resp));
                    }
                }
                a.nv = nav::orcaSolve(lines, a.speed, a.pref);
            }
        }
    }
    else if (orcaCpuNs && compute_.profiler) compute_.profiler->addCall(kOrcaTwin, compute::ComputePath::Cpu, orcaCpuNs);

    // integrate with the grid (slide along walls), advance waypoints, detect being stuck
    for (auto& a : agents) {
        if (!a.moving) continue;
        Mobile& m = w.get<Mobile>(a.e);
        Transform& tr = w.get<Transform>(a.e);
        Unit& u = w.get<Unit>(a.e);
        const UnitType& t = rules_.types[u.type];
        const bool ignoreGrid = ((t.layer & kLayerAir) && !g.airSolid) || (gs.roadsOnly && t.entersGarrison);
        Vec3 step{a.nv.x * dt, Real{}, a.nv.y * dt};
        auto ok = [&](Vec3 np) {
            // never a step into a static collider; one already overlapping may step out
            if (!gs.colliders.empty() && !ignoreGrid && gs.colliders.overlaps(np.xz(), a.r, a.layer) && !gs.colliders.overlaps(tr.pos.xz(), a.r, a.layer)) return false;
            for(const auto&v:vehicleBodies)if(v.e!=a.e){
                // Let an already overlapping person escape; never take another step into a body.
                if(!vehicleSegment(v,tr.pos.xz(),tr.pos.xz(),a.r)&&vehicleSegment(v,tr.pos.xz(),np.xz(),a.r))return false;
            }
            if (ignoreGrid) return true;
            int cx0, cy0, cx, cy; g.cellXY(tr.pos, cx0, cy0); g.cellXY(np, cx, cy);
            if (cx == cx0 && cy == cy0) return true;
            if (!g.passable(cx0, cy0, t.pathLayer)) return true; // leaving a blocked cell
            if (cx != cx0 && cy != cy0) return g.canStep(cx0, cy0, cx, cy0, t.pathLayer) && g.canStep(cx, cy0, cx, cy, t.pathLayer) && g.canStep(cx0, cy0, cx, cy, t.pathLayer);
            return g.canStep(cx0, cy0, cx, cy, t.pathLayer);
        };
        Vec3 np = tr.pos + step;
        if (!ok(np)) {
            Vec3 sx = tr.pos + Vec3{step.x, Real{}, Real{}}, sz = tr.pos + Vec3{Real{}, Real{}, step.z};
            np = ok(sx) ? sx : ok(sz) ? sz : tr.pos;
        }
        Vec3 moved = np - tr.pos;
        if (moved.length() > Real{}) u.facing = moved / moved.length();
        tr.pos = np;
        m.vel = moved * invDt;
        // waypoint reached?
        if (m.pathPos < m.path.size()) {
            Vec2 d = (m.path[m.pathPos] - tr.pos).xz();
            // passed it: against the wish (games without vehicles: unchanged, their checksums are a baseline); among
            // vehicle bodies a person steps round them, so against where he was before the step
            const bool passed = vehicleBodies.empty() ? d.dot(a.pref) < Real{} : d.dot(d + moved.xz()) < Real{};
            if (d.length() <= fxMax(a.speed * dt, Real::fromRatio(1, 10)) || passed) {
                if (++m.pathPos >= m.path.size()) { m.moving = false; m.path.clear(); m.vel = {}; }
            }
        }
        // stuck behind something that doesn't yield: re-path around standing units
        if (moved.length() * invDt < a.pref.length() / 5) m.stuck += dt;
        else m.stuck = fxMax(Real{}, m.stuck - dt);
        if (m.stuck > Real::fromRatio(3, 2) && m.moving) {
            m.stuck = Real{};
            // on a flow field: re-sample it (crowds clear by themselves; the field already holds the way around the
            // obstacles). Only a unit stuck over and over (a new wall the field can't see yet) falls back to A*.
            if (m.flow && ++m.flowStuck < 6) { m.path.clear(); m.pathPos = 0; m.path.push_back(m.goal); }
            else {
            m.flow = false;
            unitPath(sim, a.e, m, t, tr.pos, 40000, MapGrid::clearanceFor(t.radius), true, 0);
            m.moving = !m.path.empty() || m.pathWait;
            }
        }
    }

    // yield: step to a free side cell away from the mover's line, come back later
    std::sort(yields.begin(), yields.end(), [](const YieldReq& x, const YieldReq& y) { return x.who.index != y.who.index ? x.who.index < y.who.index : x.mover.index < y.mover.index; });
    Entity last;
    for (auto& y : yields) {
        if (y.who == last || !w.alive(y.who)) continue;
        last = y.who;
        Mobile& m = w.get<Mobile>(y.who);
        if (m.yieldUntil > tick || m.moving) continue;
        if (m.flowArrived >= 0) continue;   // settled flow-field crowd: a soft obstacle (pushed by separation), never yields
        Vec3 p = w.get<Transform>(y.who).pos;
        int cx, cy; g.cellXY(p, cx, cy);
        const UnitType& t = rules_.types[w.get<Unit>(y.who).type];
        int best = -1;
        Real bestScore{};
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
                int x = cx + dx, z = cy + dy;
                if ((dx == 0 && dy == 0) || !g.passable(x, z, t.pathLayer)) continue;
                size_t i = size_t(g.index(x, z));
                if (g.soft[i]) continue;                                   // someone stands there
                Vec2 c = g.cellCenter(x, z).xz();
                Real side = fxAbs(det(y.dir, c - y.moverPos));
                Real score = fxMin(side, y.clear + kHalf) * 4 - (c - p.xz()).length() - (y.dir.dot(c - y.moverPos) < Real{} ? kOne : Real{});
                if (best < 0 || score > bestScore) { best = int(i); bestScore = score; }
            }
        if (best < 0) continue;
        if (!m.yielded) m.yieldHome = flat(p);
        m.yielded = true;
        m.yieldUntil = tick + 2 * sim.tickRate();
        moveTo(sim, y.who, g.cellCenter(best % g.w, best / g.w), Real::fromRatio(1, 5));
        if (byIndex.size() > y.who.index && byIndex[y.who.index] >= 0) g.markSoft(best % g.w, best / g.w);
    }
    // walk back to where they stood once the way is clear
    if (tick % 10 == 0)
        for (auto& a : agents) {
            if(!w.has<Mobile>(a.e))continue; // vehicle obstacle has no pedestrian state
            Mobile& m = w.get<Mobile>(a.e);
            if (!m.yielded || m.moving || tick < m.yieldUntil) continue;
            auto* ord = w.tryGet<Orders>(a.e);
            if (ord && !ord->queue.empty()) { m.yielded = false; continue; }
            bool busy = false;
            for (auto& b : agents) if (b.moving && (b.p - m.yieldHome.xz()).length() < b.r + a.r + kHalf) busy = true;
            if (busy) { m.yieldUntil = tick + sim.tickRate(); continue; }
            m.yielded = false;
            moveTo(sim, a.e, m.yieldHome, Real::fromRatio(1, 5));
        }
}

} // namespace aiverse::game
