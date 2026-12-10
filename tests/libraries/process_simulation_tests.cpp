#include <aiverselib/process/ProcessSimulation.h>
#include <iostream>
using namespace aiverse::lib::process;
#define CHECK(x) do { if (!(x)) { std::cerr << "check failed at " << __LINE__ << '\n'; return 1; } } while (false)
int main() {
    Scenario s{20, {{1,1},{2,1}}, {{2,0,{{1,5},{2,3}}},{1,0,{{1,5},{2,3}}},{3,2,{{1,5},{2,3}}}}};
    const auto r = run(s);
    CHECK(r.completed == 3 && r.queued == 0 && r.inService == 0);
    CHECK(r.jobs[0].id == 1 && r.jobs[0].completedAt == 8 && r.jobs[0].observedWait == 0);
    CHECK(r.jobs[1].completedAt == 13 && r.jobs[1].observedWait == 5);
    CHECK(r.jobs[2].completedAt == 18 && r.jobs[2].observedWait == 8);
    CHECK(r.meanObservedWait == 4 && r.pools[0].busyTime == 15 && r.pools[0].maxQueue == 2);
    std::reverse(s.jobs.begin(), s.jobs.end());
    std::reverse(s.pools.begin(), s.pools.end());
    CHECK(run(s) == r);
    Scenario shortRun{6, {{1,1}}, {{1,0,{{1,5}}},{2,0,{{1,5}}},{3,0,{{1,5}}}}};
    const auto c = run(shortRun);
    CHECK(c.completed == 1 && c.inService == 1 && c.queued == 1);
    CHECK(c.jobs[2].observedWait == 6 && c.pools[0].busyTime == 6 && c.pools[0].queuedAtEnd == 1);
    Scenario boundary{5, {{1,1}}, {{1,0,{{1,5},{1,1}}},{2,0,{{1,1}}}}};
    const auto edge = run(boundary);
    CHECK(edge.completed == 0 && edge.inService == 0 && edge.queued == 2);
    Scenario base{100, {{1,1}}, {{1,0,{{1,10,3}}},{2,0,{{1,10,3}}},{3,0,{{1,10,3}}}}};
    auto variant = base;
    variant.pools[0].capacity = 3;
    const auto paired = compare(base, variant, 32, 99);
    CHECK(paired == compare(base, variant, 32, 99));
    CHECK(paired.meanWaitDelta < 0 && paired.p95WaitDelta < 0);
    for (const auto& p : paired.runs) CHECK(p.variantWait == 0 && p.baselineCompleted == 3 && p.variantCompleted == 3);
    const auto same = compare(base, base, 32, 99);
    CHECK(same.meanWaitDelta == 0 && same.p05WaitDelta == 0 && same.p95WaitDelta == 0);
    bool rejected = false;
    variant.jobs[0].arrival = 1;
    try { (void)compare(base, variant, 1, 0); } catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected);
    rejected = false;
    base.jobs[0].steps[0].duration = 0;
    try { (void)run(base); } catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected);
    // Atomic bundles: job 2 cannot reserve pool 1 while pool 2 is occupied.
    Scenario bundle{30, {{1,1},{2,1},{3,1}}, {
        {1,0,{{2,10}}}, {2,1,{{1,5,0,{2,3}}}}, {3,2,{{1,3}}}
    }};
    const auto br = run(bundle);
    CHECK(br.jobs[0].completedAt == 10 && br.jobs[1].completedAt == 15 && br.jobs[2].completedAt == 5);
    CHECK(br.jobs[1].observedWait == 9 && br.jobs[2].observedWait == 0);
    CHECK(br.pools[0].busyTime == 8 && br.pools[1].busyTime == 15 && br.pools[2].busyTime == 5);
    // Retain pool 4 across service, waiting for another pool and cleanup.
    Scenario beds{40, {{1,1},{2,1},{3,1},{4,1}}, {
        {1,0,{{1,2},{2,4,0,{3}},{1,3}},{4}},
        {2,1,{{1,2},{2,4,0,{3}},{1,3}},{4}},
        {3,0,{{2,10}}}
    }};
    const auto held = run(beds);
    CHECK(held.jobs[0].completedAt == 17 && held.jobs[0].observedWait == 8);
    CHECK(held.jobs[1].completedAt == 26 && held.jobs[1].observedWait == 16);
    CHECK(held.pools[3].busyTime == 26 && held.pools[3].inServiceAtEnd == 0);
    auto clipped = beds; clipped.horizon = 5;
    const auto censor = run(clipped);
    CHECK(censor.jobs[0].state == State::queued && censor.pools[3].inServiceAtEnd == 1);
    CHECK(censor.pools[3].busyTime == 5 && censor.pools[3].queuedAtEnd == 1);
    auto expanded = beds; expanded.pools[3].capacity = 2;
    CHECK(compare(beds, expanded, 8, 77).meanWaitDelta < 0);
    std::reverse(beds.jobs.begin(), beds.jobs.end());
    std::reverse(beds.pools.begin(), beds.pools.end());
    CHECK(run(beds) == held);
    // Reject a pool used both as retained and transient, and duplicate claims.
    auto invalid = beds; invalid.jobs[0].steps[0].additionalPools.push_back(4);
    rejected = false;
    try { (void)run(invalid); } catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected);
    invalid = bundle; invalid.jobs[1].steps[0].additionalPools.push_back(1);
    rejected = false;
    try { (void)run(invalid); } catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected);
    // Calendar wakes blocked work even when no service completion is pending.
    Scenario shift{20, {{1,1,{{0,0},{5,1},{8,0},{12,1}}}}, {
        {1,0,{{1,5}}}, {2,1,{{1,2}}}, {3,6,{{1,2}}, {}, 10}
    }};
    const auto sr = run(shift);
    CHECK(sr.jobs[0].completedAt == 10 && sr.jobs[0].observedWait == 5);
    CHECK(sr.jobs[1].completedAt == 16 && sr.jobs[2].completedAt == 14);
    CHECK(sr.pools[0].busyTime == 9 && sr.pools[0].availableSlotTime == 11);
    CHECK(sr.pools[0].overCapacitySlotTime == 2 && sr.pools[0].availableAtEnd == 1);
    // Priorities do not preempt running service. Equal priority retains FIFO.
    Scenario urgent{20, {{1,1}}, {{1,0,{{1,6}}},{2,1,{{1,2}}},{3,2,{{1,2}},{},100},{4,3,{{1,2}}}}};
    const auto ur = run(urgent);
    CHECK(ur.jobs[0].completedAt == 6 && ur.jobs[2].completedAt == 8);
    CHECK(ur.jobs[1].completedAt == 10 && ur.jobs[3].completedAt == 12);
    CHECK(ur.jobs[2].priority == 100);
    // All resources of a bundle must be open at the same time.
    Scenario windows{25, {{1,1,{{0,0},{4,1},{9,0}}},{2,1,{{0,0},{6,1}}}}, {{1,0,{{1,5,0,{2}}}}}};
    const auto wr = run(windows);
    CHECK(wr.jobs[0].completedAt == 11 && wr.jobs[0].observedWait == 6);
    CHECK(wr.pools[0].overCapacitySlotTime == 2 && wr.pools[1].overCapacitySlotTime == 0);
    // No demand: still account full scheduled capacity and changes.
    Scenario empty{20, {{1,2,{{0,0},{5,2},{10,1}}}}, {}};
    CHECK(run(empty).pools[0].availableSlotTime == 20);
    Scenario closed{20, {{1,1,{{0,0}}}}, {{1,0,{{1,1}}}}};
    const auto cr = run(closed);
    CHECK(cr.queued == 1 && cr.jobs[0].observedWait == 20 && cr.pools[0].availableSlotTime == 0);
    CHECK(cr.pools[0].availableAtEnd == 0 && cr.pools[0].busyTime == 0);
    auto open = closed; open.pools[0].calendar.clear();
    CHECK(compare(closed,open,3,8).meanCompletedDelta == 1);
    auto badCalendar = shift; badCalendar.pools[0].calendar.push_back({12,1});
    rejected = false;
    try { (void)run(badCalendar); } catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected);
    badCalendar = shift; badCalendar.pools[0].calendar[0].capacity = 2;
    rejected = false;
    try { (void)run(badCalendar); } catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected);
    std::reverse(urgent.jobs.begin(),urgent.jobs.end());
    CHECK(run(urgent) == ur);
    std::cout << "process simulation deterministic contention, bundles, leases, calendars and priorities PASS\n";
}
