// Real RollbackSession parity with incremental COW snapshots OFF and ON.
// Build via tests/run_ecs_experiment_suite.sh.
#include "engine/net/Rollback.h"
#include "tests/AlwaysCheck.h"
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <vector>
using namespace aiverse;
using namespace aiverse::net;
struct Position {int64_t x=0;};
struct Velocity {int64_t v=1;};
struct Score {int64_t points=0;};
class Toy : public GameModule {
public:
    std::string name() const override{return "cow-rollback";}
    void setup(Simulation& sim,const Json&,const Json&) override {
        for(uint32_t i=0;i<1024;++i) {
            auto e=sim.world().create();
            sim.world().add<Position>(e,Position{int64_t(i)});
            sim.world().add<Velocity>(e,Velocity{int64_t(i%4+1)});
        }
        sim.world().setResource<Score>();
        sim.addSystem("update",[](Simulation& sim){
            auto& w=sim.world();
            w.each<Position,Velocity>([](Entity,Position& p,Velocity& v){p.x+=v.v;});
            w.resource<Score>()->points+=1;
        });
    }
    void applyCommand(Simulation& sim,const Command& cmd) override {
        sim.world().resource<Score>()->points+=cmd.param;
    }
    void hashState(Simulation& sim,Hasher& h) override {
        sim.world().each<Position,Velocity>([&](Entity e,Position& p,Velocity& v){
            h.u64(e.packed());h.i64(p.x);h.i64(v.v);
        });
        h.i64(sim.world().resource<Score>()->points);
    }
    int result(Simulation&) override{return 0;}
};
struct Result {uint64_t hash;uint32_t tick,rollbacks;};
static void checkPresentation(bool incremental) {
    Simulation sim({99,20,1,true},std::make_unique<Toy>());
    sim.setup(Json::object(),Json::object());
    SessionConfig cfg;
    cfg.rollbackWindow=1;
    cfg.incrementalWorldSnapshots=incremental;
    RollbackSession session(sim,cfg,{1},
        [](uint32_t,const std::vector<Command>&){}, [](uint32_t,uint64_t){});
    auto fraction=[&](double expected) {
        const double alpha=session.renderAlpha();
        AIVERSE_TEST_CHECK(std::abs(alpha-expected)<1e-9);
    };
    // Two intermediate frames per tick at 60 Hz. Rendering must not advance the world.
    const auto initial=sim.checksum();
    fraction(0);
    AIVERSE_TEST_CHECK(session.update(1.0/60,16)==0);
    fraction(1.0/3);
    AIVERSE_TEST_CHECK(session.update(1.0/60,33)==0);
    fraction(2.0/3);
    AIVERSE_TEST_CHECK(sim.checksum()==initial);
    AIVERSE_TEST_CHECK(session.update(1.0/60,50)==1);
    fraction(0);
    // A full prediction window holds the latest state until confirmation arrives.
    AIVERSE_TEST_CHECK(session.update(0.06,110)==0);
    fraction(1);
    AIVERSE_TEST_CHECK(sim.tick()==1);
    // A long frame hits the step budget. Never extrapolate, even with multiple ticks queued.
    session.confirm(0,20,{});
    AIVERSE_TEST_CHECK(session.update(0.6,710)==8);
    fraction(1);
    session.setStopTick(sim.tick());
    AIVERSE_TEST_CHECK(session.update(0.05,760)==0);
    fraction(1);
    session.setStopTick(UINT32_MAX);
    AIVERSE_TEST_CHECK(session.update(0,760)==1);
    fraction(0);
    session.clockRate(sim.tick(),32768,0,760);
    AIVERSE_TEST_CHECK(session.update(0.05,810)==0);
    fraction(0.5);
}

static Result run(bool incremental) {
    Simulation sim({99,20,1,true},std::make_unique<Toy>());
    sim.setup(Json::object(),Json::object());
    SessionConfig cfg;
    cfg.rollbackWindow=8;
    cfg.inputDelay=1;
    cfg.incrementalWorldSnapshots=incremental;
    {
        RollbackSession session(sim,cfg,{1},
            [](uint32_t,const std::vector<Command>&){},
            [](uint32_t,uint64_t){});
        AIVERSE_TEST_CHECK(sim.world().cowSnapshotsEnabled()==incremental);
        for(int i=0;i<5;++i)session.update(0.05,uint64_t(i*50));
        AIVERSE_TEST_CHECK(sim.tick()==5);
        Command delayed;
        delayed.tick=2;delayed.player=2;delayed.seq=1;delayed.type=1;delayed.param=37;
        session.update(0.0125,250);
        session.confirm(0,3,{delayed});
        // Update with zero seconds still applies correction and replay.
        session.update(0.0,250);
        AIVERSE_TEST_CHECK(session.stats().rollbacks>=1);
        AIVERSE_TEST_CHECK(std::abs(session.renderAlpha()-0.25)<1e-9);
        for(int i=5;i<8;++i)session.update(0.05,uint64_t(i*50));
        return {sim.checksum(),sim.tick(),session.stats().rollbacks};
    }
}
int main(){
    checkPresentation(false);
    checkPresentation(true);
    const auto deep=run(false),cow=run(true);
    AIVERSE_TEST_CHECK(deep.hash==cow.hash);
    AIVERSE_TEST_CHECK(deep.tick==cow.tick && deep.rollbacks==cow.rollbacks);
    std::cout<<"PASS RollbackSession deep-vs-incremental COW parity including late confirmations\n";
}
