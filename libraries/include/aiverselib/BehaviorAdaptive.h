#pragma once
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace aiverse::lib {

// Integer milli-units; observations are supplied by existing gameplay owners.
struct AiDirectorConfig {
    std::int32_t minimum{0}, maximum{1000}, target{500}, deadband{50}, slew{25};
    std::int32_t restAt{800}, challengeAt{200};
    std::uint32_t interval{10}, cooldown{60};
};
enum class AiDirectorCue : std::uint8_t { None, Rest, Challenge };
struct AiDirectorState {
    std::uint32_t lastTick{}, lastCueTick{};
    std::int32_t difficulty{500};
    bool initialized{}, issuedCue{};
};
struct AiDirectorSample {std::int32_t performance{}, pressure{};};
struct AiDirectorDecision {std::int32_t difficulty{};AiDirectorCue cue{};};
inline bool validDirectorConfig(const AiDirectorConfig& c) {
    return c.minimum>=0 && c.maximum<=1000 && c.minimum<=c.maximum &&
        c.target>=0 && c.target<=1000 && c.deadband>=0 && c.deadband<=1000 &&
        c.slew>0 && c.slew<=1000 && c.challengeAt>=0 && c.restAt<=1000 &&
        c.challengeAt<c.restAt && c.interval && c.cooldown;
}
inline bool validDirectorState(const AiDirectorState& s) {
    return s.difficulty>=0 && s.difficulty<=1000 &&
        (s.initialized || (!s.lastTick && !s.issuedCue)) &&
        (s.issuedCue ? s.lastCueTick<=s.lastTick : s.lastCueTick==0);
}
// Rest/challenge are suggestions, never direct spawning, damage or economy edits.
inline std::optional<AiDirectorDecision> stepAiDirector(const AiDirectorConfig& c,
    AiDirectorState& s,AiDirectorSample sample,std::uint32_t tick) {
    if (!validDirectorConfig(c) || !validDirectorState(s) ||
        s.difficulty<c.minimum || s.difficulty>c.maximum ||
        sample.performance<0 || sample.performance>1000 ||
        sample.pressure<0 || sample.pressure>1000 ||
        (s.initialized && tick<=s.lastTick)) return {};
    if (s.initialized && tick-s.lastTick<c.interval)
        return AiDirectorDecision{s.difficulty,AiDirectorCue::None};
    s.initialized=true;s.lastTick=tick;
    const auto error=sample.performance-c.target;
    if (error>c.deadband) s.difficulty=std::min(c.maximum,s.difficulty+c.slew);
    else if (error < -c.deadband) s.difficulty=std::max(c.minimum,s.difficulty-c.slew);
    AiDirectorCue cue=AiDirectorCue::None;
    if (!s.issuedCue || tick-s.lastCueTick>=c.cooldown) {
        if (sample.pressure>=c.restAt) cue=AiDirectorCue::Rest;
        else if (sample.pressure<=c.challengeAt) cue=AiDirectorCue::Challenge;
        if (cue!=AiDirectorCue::None) {s.issuedCue=true;s.lastCueTick=tick;}
    }
    return AiDirectorDecision{s.difficulty,cue};
}

// Frozen integer linear policy, trained offline by bounded imitation learning.
// A simulation reads a pinned model; never updates weights in gameplay ticks.
inline constexpr std::size_t aiFeatureCount=8;
using AiFeatures=std::array<std::int32_t,aiFeatureCount>;
struct AiLearnedAction {
    std::uint32_t id{};
    AiFeatures weights{};
};
struct AiFrozenPolicy {
    std::uint32_t version{1};
    std::vector<AiLearnedAction> actions;
};
struct AiTrainingSample {
    std::uint64_t id{};
    AiFeatures features{};
    std::uint32_t demonstrated{};
};
inline bool validFeatures(const AiFeatures& f) {
    return std::all_of(f.begin(),f.end(),[](auto n){return n>=-1000 && n<=1000;});
}
inline bool validFrozenPolicy(const AiFrozenPolicy& p) {
    if (p.version!=1 || p.actions.empty() || p.actions.size()>32) return false;
    std::uint32_t previous=0;
    for (const auto& a:p.actions) {
        if (a.id<=previous) return false;
        previous=a.id;
        for (auto w:a.weights) if (w < -1000000 || w > 1000000) return false;
    }
    return true;
}
inline std::int64_t learnedScore(const AiLearnedAction& a,const AiFeatures& f) {
    std::int64_t score=0;
    for (std::size_t i=0;i<f.size();++i) score+=std::int64_t(a.weights[i])*f[i];
    return score;
}
// Eligibility is provided by the command owner; no legal action means no intent.
template<class Eligible>
std::optional<std::uint32_t> chooseLearnedAction(const AiFrozenPolicy& p,
    const AiFeatures& features,Eligible eligible) {
    if (!validFrozenPolicy(p) || !validFeatures(features)) return {};
    const AiLearnedAction* best=nullptr;
    std::int64_t bestScore=0;
    for (const auto& a:p.actions) {
        if (!eligible(a.id)) continue;
        const auto score=learnedScore(a,features);
        if (!best || score>bestScore) {best=&a;bestScore=score;}
    }
    if (!best) return {};
    return best->id;
}
// Offline multiclass perceptron, stable sample IDs and integer clamping.
// Samples are demonstrations, not guarantees of successful play or convergence.
inline std::optional<AiFrozenPolicy> trainAiImitation(AiFrozenPolicy p,
    std::span<const AiTrainingSample> samples,std::uint32_t epochs,std::int32_t rate) {
    if (!validFrozenPolicy(p) || samples.empty() || samples.size()>4096 ||
        !epochs || epochs>16 || rate<=0 || rate>100) return {};
    std::vector<AiTrainingSample> rows(samples.begin(),samples.end());
    std::sort(rows.begin(),rows.end(),[](const auto& a,const auto& b){return a.id<b.id;});
    const auto find=[&](std::uint32_t id) {
        return std::lower_bound(p.actions.begin(),p.actions.end(),id,
            [](const auto& a,std::uint32_t key){return a.id<key;});
    };
    std::uint64_t previous=0;
    for (const auto& row:rows) {
        const auto it=find(row.demonstrated);
        if (row.id<=previous || !validFeatures(row.features) ||
            it==p.actions.end() || it->id!=row.demonstrated) return {};
        previous=row.id;
    }
    for (std::uint32_t epoch=0;epoch<epochs;++epoch) for (const auto& row:rows) {
        const auto predicted=chooseLearnedAction(p,row.features,[](auto){return true;});
        if (!predicted) return {};
        if (*predicted==row.demonstrated) continue;
        auto good=find(row.demonstrated),bad=find(*predicted);
        for (std::size_t i=0;i<row.features.size();++i) {
            const auto delta=rate*row.features[i];
            good->weights[i]=std::clamp(good->weights[i]+delta,-1000000,1000000);
            bad->weights[i]=std::clamp(bad->weights[i]-delta,-1000000,1000000);
        }
    }
    return p;
}

} // namespace aiverse::lib

namespace aiverse::lib {

// Host policy at a checkpoint. The project owns observations, authorization
// and per-player state. Never write into a live match from the editor.
// The director's difficulty is a signed offset centred on 500, in thousandths.
enum class DifficultyMode : std::uint8_t {
    Off, Level, Power, WinRate, Rating, Assistance, Performance, Director, Smart
};
struct DifficultyPolicy {
    DifficultyMode mode{DifficultyMode::Off};
    int ease{250}, harden{200}, step{50}, minGames{10}, powerShare{600};
    // Base (zero correction), power, performance, wins, retries.
    std::array<int,5> weights{40,20,20,15,5};
};
// Five project-owned metrics in the same units as their respective benchmarks.
// Equipment including upgrades, learned skills and talents, party, economy, form.
struct DifficultyPower {
    struct Metric { int value{}, reference{}; };
    std::array<Metric,5> metrics{};
};

inline std::optional<int> difficultyPowerPercent(const DifficultyPower& build) {
    constexpr std::array<int,5> weight{30,20,25,15,10};
    std::int64_t sum=0;
    for (size_t i=0;i<weight.size();++i) {
        const auto [v,ref]=build.metrics[i];
        if (v<0 || ref<=0 || v>1000000000 || ref>1000000000) return {};
        const auto ratio=std::min<std::int64_t>(10000,(1000LL*v+ref/2)/ref);
        sum+=ratio*weight[i];
    }
    return int((sum+500)/1000);
}
struct DifficultyObservation {
    int levelPercent{100}, powerPercent{100}, ratingGap{}, performance{500}, pressure{500};
    int wins{}, games{}, failures{};
    bool excluded{}, ranked{};
};
struct DifficultyAdvice {
    int target{}, offset{};
    AiDirectorCue cue{};
    bool hint{}, resource{}, offerEasy{}, calibrated{};
};

inline bool validDifficultyPolicy(const DifficultyPolicy& p) {
    int sum=0;
    for (int w:p.weights) { if (w<0 || w>100) return false; sum+=w; }
    return sum==100 && p.mode<=DifficultyMode::Smart && p.ease>=0 && p.ease<=500 &&
           p.harden>=0 && p.harden<=500 && p.step>=1 && p.step<=500 &&
           p.minGames>=1 && p.minGames<=1000 && p.powerShare>=0 && p.powerShare<=1000;
}

// Constant-size control around the existing director. The caller supplies
// comparable recent games and the authoritative rating gap, never raw input.
inline std::optional<DifficultyAdvice> adviseDifficulty(const DifficultyPolicy& p,
    AiDirectorState& state, const DifficultyObservation& o, int baseLoss, std::uint32_t checkpoint) {
    if (!validDifficultyPolicy(p) || !validDirectorState(state) || baseLoss<0 || baseLoss>1000 ||
        o.levelPercent<0 || o.levelPercent>1000 || o.powerPercent<0 || o.powerPercent>1000 ||
        o.ratingGap < -10000 || o.ratingGap>10000 || o.performance<0 || o.performance>1000 ||
        o.pressure<0 || o.pressure>1000 || o.wins<0 || o.wins>o.games || o.games>1000000 ||
        o.failures<0 || o.failures>1000000 || (state.initialized && checkpoint<=state.lastTick)) return {};
    DifficultyAdvice a;
    a.target=baseLoss;
    a.calibrated=o.games>=p.minGames;
    if (p.mode==DifficultyMode::Off || o.ranked || o.excluded) return a;
    const int gap=a.calibrated ? int(std::int64_t(o.wins)*1000/o.games)-(1000-baseLoss) : 0;
    const int wins=gap>=200?100:gap>=100?50:gap<=-200?-100:gap<=-100?-50:0;
    const int power=std::clamp((o.powerPercent-100)*p.powerShare/100,-500,500);
    const int performance=std::abs(o.performance-500)<=50?0:(o.performance-500)/2;
    const int help=o.failures>=10?-200:o.failures>=7?-100:o.failures>=5?-50:0;
    int desired=0;
    switch (p.mode) {
    case DifficultyMode::Level: desired=(o.levelPercent-100)*5; break;
    case DifficultyMode::Power: desired=power; break;
    case DifficultyMode::WinRate: desired=wins; break;
    case DifficultyMode::Rating: desired=o.ratingGap/2; break;
    case DifficultyMode::Assistance: desired=help; break;
    case DifficultyMode::Performance: desired=performance; break;
    case DifficultyMode::Director:
        desired=o.pressure>=800?-100:o.pressure<=200?100:performance;
        break;
    case DifficultyMode::Smart:
        desired=(p.weights[1]*power+p.weights[2]*performance+p.weights[3]*wins+p.weights[4]*help)/100;
        break;
    case DifficultyMode::Off: break;
    }
    const bool assist=p.mode==DifficultyMode::Assistance ||
                      (p.mode==DifficultyMode::Smart && p.weights[4]>0);
    a.hint=assist && o.failures>=3;
    a.resource=assist && o.failures>=4;
    a.offerEasy=assist && o.failures>=10;
    auto next=state;
    AiDirectorConfig config;
    config.minimum=500-p.ease;
    config.maximum=500+p.harden;
    config.interval=1;
    config.cooldown=3;
    config.deadband=0;
    next.difficulty=std::clamp(next.difficulty,config.minimum,config.maximum);
    const int delta=std::clamp(desired,-p.ease,p.harden)-(next.difficulty-500);
    config.slew=std::max(1,std::min(p.step,std::abs(delta)));
    auto decision=stepAiDirector(config,next,{500+std::clamp(delta,-500,500),
        p.mode==DifficultyMode::Director?o.pressure:500},checkpoint);
    if (!decision) return {};
    state=next;
    a.cue=decision->cue;
    a.target=std::clamp(baseLoss+decision->difficulty-500,0,1000);
    a.offset=a.target-baseLoss;
    return a;
}
} // namespace aiverse::lib
