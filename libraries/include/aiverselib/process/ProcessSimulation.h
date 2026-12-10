#pragma once
#include <aiverselib/algorithms/Random.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <queue>
#include <set>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace aiverse::lib::process {
// Isolated analytical scenario, never an authoritative live simulation world.
// All timestamps and durations use the same caller-selected integer unit.
using Time = std::int64_t;
using Id = std::uint32_t;
inline constexpr Time maxTime = 366LL * 24 * 60 * 60 * 1000;
struct CapacityChange { Time at; std::uint32_t capacity; };
struct Pool { Id id; std::uint32_t capacity; std::vector<CapacityChange> calendar{}; };
struct Step { Id pool; Time duration; Time jitter = 0; std::vector<Id> additionalPools{}; std::uint32_t sampleKey = 0; };
struct Job { Id id; Time arrival; std::vector<Step> steps; std::vector<Id> retainedPools{}; std::uint32_t priority = 0; };
struct Scenario { Time horizon; std::vector<Pool> pools; std::vector<Job> jobs; };
enum class State { queued, inService, completed };
struct JobResult {
    Id id;
    State state;
    Time observedWait;
    Time completedAt; // -1 if censored by horizon
    std::uint32_t priority = 0;
    bool operator==(const JobResult&) const = default;
};
struct PoolResult {
    Id id;
    std::uint32_t capacity;
    Time busyTime; // sum over slots, clipped to horizon
    std::uint32_t maxQueue, queuedAtEnd, inServiceAtEnd; // occupied slots, including retained leases
    Time availableSlotTime = 0, overCapacitySlotTime = 0;
    std::uint32_t availableAtEnd = 0;
    bool operator==(const PoolResult&) const = default;
};
struct Result {
    std::uint32_t completed = 0, queued = 0, inService = 0;
    Time meanObservedWait = 0; // includes elapsed wait of unfinished jobs
    std::vector<JobResult> jobs;
    std::vector<PoolResult> pools;
    bool operator==(const Result&) const = default;
};
inline std::size_t validate(const Scenario& s) {
    if (s.horizon <= 0 || s.horizon > maxTime || s.pools.empty() ||
        s.pools.size() > 4096 || s.jobs.size() > 100000)
        throw std::invalid_argument("process scenario limits");
    std::set<Id> pools, jobs;
    std::size_t work = 0;
    for (const auto& p : s.pools) {
        if (!p.id || !p.capacity || p.capacity > 100000 || !pools.insert(p.id).second ||
            p.calendar.size() > 1024)
            throw std::invalid_argument("invalid or duplicate pool");
        Time previous = -1;
        for (const auto& c : p.calendar) {
            if (c.at <= previous || c.at < 0 || c.at >= s.horizon || c.capacity > p.capacity)
                throw std::invalid_argument("invalid capacity calendar");
            previous = c.at;
        }
        work += p.calendar.size();
        if (work > 1000000) throw std::invalid_argument("process calendar budget");
    }
    std::set<Id> transient, retained;
    for (const auto& j : s.jobs) {
        if (!j.id || !jobs.insert(j.id).second || j.arrival < 0 ||
            j.arrival >= s.horizon || j.steps.empty() || j.steps.size() > 1024 ||
            j.retainedPools.size() > 16 || j.priority > 100)
            throw std::invalid_argument("invalid or duplicate job");
        std::set<Id> held;
        for (Id id : j.retainedPools) {
            if (!pools.contains(id) || !held.insert(id).second)
                throw std::invalid_argument("invalid or duplicate retained pool");
            retained.insert(id);
        }
        work += held.size();
        std::set<std::size_t> sampleKeys;
        std::size_t stepIndex = 0;
        for (const auto& k : j.steps) {
            const auto key = k.sampleKey ? std::size_t(k.sampleKey - 1) : stepIndex;
            ++stepIndex;
            if (k.jitter && !sampleKeys.insert(key).second)
                throw std::invalid_argument("duplicate stochastic step key");
            if (!pools.contains(k.pool) || k.duration <= 0 || k.duration > maxTime ||
                k.jitter < 0 || k.jitter >= k.duration || k.jitter > maxTime - k.duration ||
                k.additionalPools.size() > 16)
                throw std::invalid_argument("invalid process step");
            std::set<Id> bundle{k.pool};
            for (Id id : k.additionalPools)
                if (!pools.contains(id) || !bundle.insert(id).second)
                    throw std::invalid_argument("invalid or duplicate step pool");
            transient.insert(bundle.begin(), bundle.end());
            work += bundle.size();
            if (work > 1000000) throw std::invalid_argument("process claim budget");
        }
    }
    // A held resource is never requested mid-job, even by another job.
    // Atomic transient bundles + disjoint retained pools prevent hold-and-wait cycles.
    for (Id id : retained)
        if (transient.contains(id)) throw std::invalid_argument("retained and step pools must be disjoint");
    return work;
}
inline Time sampledDuration(const Step& step, std::uint64_t seed, Id job, std::size_t index) {
    if (!step.jitter) return step.duration;
    // Keyed draws: unaffected by event order or resource capacities.
    algorithms::Pcg32 rng(algorithms::deriveSeed(seed, job, step.sampleKey ? step.sampleKey - 1 : index));
    return step.duration - step.jitter + Time(*rng.below(std::uint64_t(2 * step.jitter + 1)));
}
inline Result run(const Scenario& s, std::uint64_t seed = 0) {
    validate(s);
    using Key = std::tuple<std::uint32_t, Time, Id, std::size_t>;
    struct Cursor {
        std::size_t step = 0;
        State state = State::queued;
        Time queuedAt = 0, wait = 0, completedAt = -1;
        Id blocked = 0;
        std::vector<Id> requested;
    };
    struct PoolState {
        PoolResult metrics;
        Time lastChange = 0;
        std::set<Key> waiting; // only the requests currently blocked on this pool
    };
    struct Event {
        Time at;
        bool arrival;
        Id id;
        std::size_t index;
    };
    auto later = [](const Event& a, const Event& b) {
        return std::tie(a.at, a.arrival, a.id) > std::tie(b.at, b.arrival, b.id);
    };
    std::priority_queue<Event, std::vector<Event>, decltype(later)> events(later);
    std::map<Id, PoolState> pools;
    std::map<Time, std::vector<std::pair<Id,std::uint32_t>>> calendar;
    for (const auto& p : s.pools) {
        pools.emplace(p.id, PoolState{PoolResult{p.id, p.capacity, 0, 0, 0, 0, 0, 0, p.capacity}, 0, {}});
        for (const auto& c : p.calendar) calendar[c.at].emplace_back(p.id,c.capacity);
    }
    std::vector<Cursor> cursors(s.jobs.size());
    std::set<Key> candidates;
    std::set<Id> touched;
    auto available = [](const PoolState& p) {
        return p.metrics.inServiceAtEnd < p.metrics.availableAtEnd;
    };
    auto offer = [&](Id id) {
        auto& p = pools.at(id);
        if (available(p) && !p.waiting.empty()) candidates.insert(*p.waiting.begin());
    };
    auto account = [](PoolState& p, Time now) {
        const auto dt = now - p.lastChange;
        auto& m = p.metrics;
        m.busyTime += dt * m.inServiceAtEnd;
        m.availableSlotTime += dt * m.availableAtEnd;
        if (m.inServiceAtEnd > m.availableAtEnd)
            m.overCapacitySlotTime += dt * (m.inServiceAtEnd - m.availableAtEnd);
        p.lastChange = now;
    };
    auto release = [&](Id id, Time now) {
        auto& p = pools.at(id);
        account(p, now);
        --p.metrics.inServiceAtEnd;
        offer(id);
    };
    for (std::size_t i = 0; i < s.jobs.size(); ++i)
        events.push(Event{s.jobs[i].arrival, true, s.jobs[i].id, i});
    std::size_t attempts = 0;
    while (!events.empty() || !calendar.empty()) {
        const Time nextEvent = events.empty() ? s.horizon + 1 : events.top().at;
        const Time nextCalendar = calendar.empty() ? s.horizon + 1 : calendar.begin()->first;
        const Time now = std::min(nextEvent,nextCalendar);
        if (now > s.horizon) break;
        // Calendar changes are effective before dispatch at this timestamp.
        // Running work is never interrupted: excess occupancy becomes over-capacity time.
        if (nextCalendar == now) {
            for (const auto& [id,capacity] : calendar.begin()->second) {
                auto& p = pools.at(id);
                account(p, now);
                p.metrics.availableAtEnd = capacity;
                offer(id);
            }
            calendar.erase(calendar.begin());
        }
        // Release all completions and enqueue arrivals before any dispatch.
        while (!events.empty() && events.top().at == now) {
            const Event e = events.top();
            events.pop();
            auto& c = cursors[e.index];
            const auto& job = s.jobs[e.index];
            if (!e.arrival) {
                const auto& step = job.steps[c.step];
                release(step.pool, now);
                for (Id id : step.additionalPools) release(id, now);
                if (++c.step == job.steps.size()) {
                    for (Id id : job.retainedPools) release(id, now);
                    c.state = State::completed;
                    c.completedAt = now;
                    continue;
                }
            }
            c.state = State::queued;
            c.queuedAt = now;
            const auto& step = job.steps[c.step];
            c.requested = step.additionalPools;
            c.requested.push_back(step.pool);
            if (!c.step) c.requested.insert(c.requested.end(), job.retainedPools.begin(), job.retainedPools.end());
            std::sort(c.requested.begin(), c.requested.end());
            for (Id id : c.requested) {
                ++pools.at(id).metrics.queuedAtEnd;
                touched.insert(id);
            }
            candidates.emplace(100 - job.priority, now, job.id, e.index);
        }
        // Highest priority eligible request wins, then queue time and stable ID. A blocked
        // request is indexed by one unavailable pool; release wakes its head.
        // No partial acquisition. A blocked request cannot idle unrelated pools.
        while (now < s.horizon && !candidates.empty()) {
            if (++attempts > 20000000) throw std::invalid_argument("process dispatch budget");
            const auto key = *candidates.begin();
            candidates.erase(candidates.begin());
            const auto i = std::get<3>(key);
            auto& c = cursors[i];
            const auto& job = s.jobs[i];
            if (c.blocked) {
                const Id old = c.blocked;
                pools.at(old).waiting.erase(key);
                c.blocked = 0;
                offer(old);
            }
            for (Id id : c.requested)
                if (!available(pools.at(id))) { c.blocked = id; break; }
            if (c.blocked) {
                pools.at(c.blocked).waiting.insert(key);
                continue;
            }
            for (Id id : c.requested) {
                auto& p = pools.at(id);
                account(p, now);
                ++p.metrics.inServiceAtEnd;
                --p.metrics.queuedAtEnd;
                touched.insert(id);
            }
            c.requested.clear();
            c.wait += now - c.queuedAt;
            c.state = State::inService;
            const Time duration = sampledDuration(job.steps[c.step], seed, job.id, c.step);
            events.push(Event{now + duration, false, job.id, i});
        }
        for (Id id : touched) {
            auto& m = pools.at(id).metrics;
            m.maxQueue = std::max(m.maxQueue, m.queuedAtEnd);
        }
        touched.clear();
    }
    for (auto& [id, p] : pools) account(p, s.horizon);
    Result out;
    Time waitSum = 0;
    for (std::size_t i = 0; i < s.jobs.size(); ++i) {
        auto& c = cursors[i];
        if (c.state == State::queued) { ++out.queued; c.wait += s.horizon - c.queuedAt; }
        else if (c.state == State::inService) ++out.inService;
        else ++out.completed;
        waitSum += c.wait;
        out.jobs.push_back({s.jobs[i].id, c.state, c.wait, c.completedAt, s.jobs[i].priority});
    }
    if (!s.jobs.empty()) out.meanObservedWait = waitSum / Time(s.jobs.size());
    std::sort(out.jobs.begin(), out.jobs.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    for (const auto& [id, p] : pools) out.pools.push_back(p.metrics);
    return out;
}
struct PairedRun {
    std::uint64_t seed;
    Time baselineWait, variantWait;
    std::int64_t baselineCompleted, variantCompleted;
    bool operator==(const PairedRun&) const = default;
};
struct Comparison {
    std::vector<PairedRun> runs;
    Time meanWaitDelta = 0, p05WaitDelta = 0, p95WaitDelta = 0;
    std::int64_t meanCompletedDelta = 0;
    bool operator==(const Comparison&) const = default;
};
inline Comparison compare(const Scenario& baseline, const Scenario& variant,
                          std::uint32_t repeats, std::uint64_t seed) {
    const auto work = validate(baseline) + validate(variant);
    if (!repeats || repeats > 1000 || work > 2000000 / repeats ||
        baseline.horizon != variant.horizon || baseline.jobs.size() != variant.jobs.size())
        throw std::invalid_argument("comparison horizon, population or budget");
    std::map<Id, Time> arrivals;
    for (const auto& j : baseline.jobs) arrivals.emplace(j.id, j.arrival);
    for (const auto& j : variant.jobs)
        if (!arrivals.contains(j.id) || arrivals.at(j.id) != j.arrival)
            throw std::invalid_argument("comparison requires matching arrivals");
    Comparison out;
    std::vector<Time> deltas;
    for (std::uint32_t i = 0; i < repeats; ++i) {
        const auto key = algorithms::deriveSeed(seed, 0, i);
        const auto b = run(baseline, key), v = run(variant, key);
        out.runs.push_back({key, b.meanObservedWait, v.meanObservedWait, b.completed, v.completed});
        const Time delta = v.meanObservedWait - b.meanObservedWait;
        deltas.push_back(delta);
        out.meanWaitDelta += delta;
        out.meanCompletedDelta += std::int64_t(v.completed) - b.completed;
    }
    std::sort(deltas.begin(), deltas.end());
    out.meanWaitDelta /= repeats;
    out.meanCompletedDelta /= repeats;
    out.p05WaitDelta = deltas[(repeats * 5 + 99) / 100 - 1];
    out.p95WaitDelta = deltas[(repeats * 95 + 99) / 100 - 1];
    return out;
}
} // namespace aiverse::lib::process
