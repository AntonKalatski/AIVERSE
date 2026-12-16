#pragma once
#include "engine/data/Json.h"
#include "libraries/include/aiverselib/BehaviorAdaptive.h"
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <string_view>

namespace aiverse::editor::difficulty {
// Percent of first attempts lost at successive tenths of the campaign.
// Profile observations are editable examples, never measured outcomes.
inline const Json& catalog() {
    static const Json data=Json::parse(R"catalog({
      "templates":[
        {"id":"intro","en":"Tutorial","ru":"Обучение","values":[2,3,4,6,8,10,12,14,16,18,20],
         "descriptionEn":"Small steps leave room to learn each new action.","descriptionRu":"Маленькие шаги дают время освоить каждое новое действие."},
        {"id":"story","en":"Story","ru":"Сюжет","values":[5,7,9,11,13,15,17,20,23,26,30],
         "descriptionEn":"Few retries keep the story moving, even near the end.","descriptionRu":"Редкие повторы сохраняют темп истории даже ближе к финалу."},
        {"id":"classic","en":"Classic","ru":"Классика","values":[10,14,18,22,26,30,34,38,42,46,50],
         "descriptionEn":"A steady climb for a campaign with regular unlocks.","descriptionRu":"Равномерный рост для кампании с регулярным открытием навыков."},
        {"id":"waves","en":"Waves","ru":"Волны","values":[10,25,15,30,20,35,25,45,30,50,55],
         "descriptionEn":"Alternate tests with easier recovery levels.","descriptionRu":"После испытаний идут лёгкие уровни для передышки."},
        {"id":"stairs","en":"Steps","ru":"Ступени","values":[10,10,10,20,20,30,30,40,40,50,50],
         "descriptionEn":"Practice at each plateau before the next jump.","descriptionRu":"На каждой ступени есть время закрепить навык перед скачком."},
        {"id":"exponential","en":"Accelerating","ru":"Ускорение","values":[5,6,8,11,15,20,26,34,44,58,75],
         "descriptionEn":"Slow opening, steep finale as builds mature.","descriptionRu":"Плавное начало и резкий рост к финалу, когда сборка героя уже сложилась."},
        {"id":"hardcore","en":"Hardcore","ru":"Хардкор","values":[30,35,40,45,50,55,60,65,70,75,80],
         "descriptionEn":"Experienced players face frequent retries from the start.","descriptionRu":"Для опытных игроков, готовых к повторам с первых уровней."},
        {"id":"boss","en":"Boss peaks","ru":"Боссы","values":[10,15,20,50,15,25,60,20,30,40,75],
         "descriptionEn":"Three encounter peaks with a reset after each chapter.","descriptionRu":"Три пика на боссах с передышкой в начале следующей главы."},
        {"id":"fair","en":"Even contest","ru":"Равные шансы","values":[50,50,50,50,50,50,50,50,50,50,50],
         "descriptionEn":"Equal odds throughout. For ranked games use matchmaking only.","descriptionRu":"Постоянные равные шансы. В рейтинговой игре только подбор соперников."},
        {"id":"survival","en":"Survival","ru":"Выживание","values":[5,10,16,23,31,40,50,61,73,85,95],
         "descriptionEn":"Late waves push the limits of endurance.","descriptionRu":"Последние волны проверяют, как долго удастся продержаться."}
      ],
      "profiles":[
        {"id":"novice","en":"Novice","ru":"Новичок","ai":{"preset":"easy","thinkTicks":45},"observation":{"performance":250,"wins":3,"failures":5,"ratingGap":-300}},
        {"id":"casual","en":"Casual","ru":"Любитель","ai":{"preset":"easy"},"observation":{"performance":400,"wins":5,"ratingGap":-100}},
        {"id":"average","en":"Average","ru":"Средний","ai":{"preset":"normal"},"observation":{"performance":500,"wins":6}},
        {"id":"experienced","en":"Experienced","ru":"Опытный","ai":{"preset":"hard","thinkTicks":8},"observation":{"performance":700,"wins":8,"ratingGap":150}},
        {"id":"expert","en":"Expert","ru":"Эксперт","ai":{"preset":"hard","thinkTicks":3},"observation":{"performance":900,"wins":9,"ratingGap":350}},
        {"id":"cautious","en":"Cautious","ru":"Осторожный","ai":{"preset":"defender"},"observation":{"performance":550,"wins":6,"pressure":200}},
        {"id":"aggressive","en":"Aggressive","ru":"Агрессивный","ai":{"preset":"rush"},"observation":{"performance":650,"wins":7,"pressure":850}},
        {"id":"economist","en":"Economist","ru":"Экономист","ai":{"preset":"economist"},"observation":{"performance":600,"wins":6,"powerPercent":120}},
        {"id":"max","en":"High progression","ru":"Макс. прокачка","ai":{"preset":"hard","workersPerBase":24},"observation":{"levelPercent":150,"powerPercent":160,"wins":8}},
        {"id":"min","en":"Low progression","ru":"Мин. прокачка","ai":{"preset":"easy","workersPerBase":6},"observation":{"levelPercent":60,"powerPercent":50,"wins":3}}
      ],
      "opponents":["easy","normal","hard"]
    })catalog");
    return data;
}

inline void fields(const Json& j, std::initializer_list<std::string_view> allowed) {
    if (!j.isObject()) throw std::runtime_error("Expected an object");
    for (auto& [key,v]:j.members())
        if (std::find(allowed.begin(),allowed.end(),key)==allowed.end())
            throw std::runtime_error("Unexpected option: "+key);
}
inline int integer(const Json& j, int low, int high) {
    auto s=j.dump(-1);
    int v=0;
    auto [end,error]=std::from_chars(s.data(),s.data()+s.size(),v);
    if (error!=std::errc{} || end!=s.data()+s.size() || v<low || v>high)
        throw std::runtime_error("Expected an integer in "+std::to_string(low)+".."+std::to_string(high));
    return v;
}
inline int option(const Json& j,const char* key,int value,int low=0,int high=1000) {
    return j.has(key)?integer(j[key],low,high):value;
}
inline bool flag(const Json& j,const char* key) {
    if (j.has(key) && j[key].type()!=Json::Type::Bool) throw std::runtime_error("Expected boolean");
    return j.getBool(key);
}

// Bounded authoring choices. The array order is also the maxStep order.
// Serpentine enumeration keeps adjacent configurations one setting apart.
inline Json candidates(const Json& tuning) {
    fields(tuning,{"hpPercent","thinkTicks","waveCountPercent","waveIntervalPercent","rewardPercent"});
    Json rows=Json::array();
    rows.push(Json::object());
    for (const char* key:{"hpPercent","thinkTicks","waveCountPercent","waveIntervalPercent","rewardPercent"}) {
        if (!tuning.has(key)) continue;
        const auto& values=tuning[key];
        if (!values.isArray() || !values.size() || values.size()>32/rows.size())
            throw std::runtime_error("Choose 2 to 32 combinations");
        const bool ticks=std::string_view(key)=="thinkTicks";
        Json next=Json::array();
        std::vector<int> seen;
        for (const auto& value:values.items()) {
            int v=integer(value,ticks?1:10,ticks?3600:300);
            if (std::find(seen.begin(),seen.end(),v)!=seen.end())
                throw std::runtime_error("Duplicate parameter value");
            seen.push_back(v);
            for (size_t k=0;k<rows.size();++k) {
                Json row=rows[seen.size()%2?k:rows.size()-1-k];
                row.set(key,value);
                next.push(std::move(row));
            }
        }
        rows=std::move(next);
    }
    if (rows.size()<2) throw std::runtime_error("Choose at least two combinations");
    Json result=Json::object();
    for (size_t i=0;i<rows.size();++i) result.set("variant"+std::to_string(i+1),rows[i]);
    return result;
}

inline int buildPower(const Json& build) {
    fields(build,{"equipment","skills","team","economy","form"});
    lib::DifficultyPower input;
    size_t i=0;
    for (auto key:{"equipment","skills","team","economy","form"}) {
        const auto& metric=build[key];
        if (!metric.isArray() || metric.size()!=2)
            throw std::runtime_error("Provide [actual, reference] for every power metric");
        input.metrics[i++]={integer(metric[size_t(0)],0,1000000000),integer(metric[size_t(1)],1,1000000000)};
    }
    return lib::difficultyPowerPercent(input).value();
}

inline lib::DifficultyPolicy policy(const Json& spec, int levels) {
    lib::DifficultyPolicy p;
    if (!spec.has("policy")) return p;
    const auto& j=spec["policy"];
    fields(j,{"mode","ease","harden","step","minGames","powerShare","weights","excluded"});
    constexpr std::array<std::string_view,9> modes{
        "off","level","power","winRate","rating","assistance","performance","director","smart"};
    auto mode=std::find(modes.begin(),modes.end(),j.getStr("mode"));
    if (mode==modes.end()) throw std::runtime_error("Unknown difficulty mode");
    p.mode=lib::DifficultyMode(mode-modes.begin());
    p.ease=option(j,"ease",p.ease,0,500);
    p.harden=option(j,"harden",p.harden,0,500);
    p.step=option(j,"step",p.step,1,500);
    p.minGames=option(j,"minGames",p.minGames,1);
    p.powerShare=option(j,"powerShare",p.powerShare);
    if (j.has("weights")) {
        if (!j["weights"].isArray() || j["weights"].size()!=5) throw std::runtime_error("Expected five weights");
        for (size_t i=0;i<5;++i) p.weights[i]=integer(j["weights"][i],0,100);
    }
    if (!lib::validDifficultyPolicy(p)) throw std::runtime_error("Weights must total 100");
    if (j.has("excluded")) {
        if (!j["excluded"].isArray() || j["excluded"].size()>1024) throw std::runtime_error("Expected excluded levels");
        for (auto& level:j["excluded"].items()) integer(level,1,levels);
    }
    return p;
}

inline Json evaluate(const Json& spec,const Json& report,const Json& args) {
    fields(args,{"spec","arm","level","observation","state","checkpoint"});
    const auto& j=args["observation"];
    fields(j,{"levelPercent","build","powerPercent","ratingGap","performance","pressure","wins","games","failures","ranked"});
    int count=int(report["levels"].size());
    int level=integer(args["level"],1,count);
    auto p=policy(spec,count);
    lib::DifficultyObservation o{
        option(j,"levelPercent",100),option(j,"powerPercent",100),option(j,"ratingGap",0,-10000,10000),
        option(j,"performance",500),option(j,"pressure",500),option(j,"wins",0,0,1000000),
        option(j,"games",0,0,1000000),option(j,"failures",0,0,1000000),false,flag(j,"ranked")};
    if (j.has("build")) {
        if (j.has("powerPercent")) throw std::runtime_error("Choose either build or powerPercent");
        o.powerPercent=buildPower(j["build"]);
    }
    for (const auto& n:spec["policy"]["excluded"].items()) o.excluded|=n.integer()==level;
    lib::AiDirectorState state;
    if (args.has("state")) {
        const auto& s=args["state"];
        fields(s,{"lastTick","lastCueTick","difficulty","initialized","issuedCue"});
        state={uint32_t(integer(s["lastTick"],0,INT32_MAX)),uint32_t(integer(s["lastCueTick"],0,INT32_MAX)),
               integer(s["difficulty"],0,1000),flag(s,"initialized"),flag(s,"issuedCue")};
    }
    const Json& row=report["levels"][size_t(level-1)];
    const Json& band=row["target"];
    int base=int(std::lround(500*(band[size_t(0)].toDouble()+band[size_t(1)].toDouble())));
    auto advice=lib::adviseDifficulty(p,state,o,base,option(args,"checkpoint",1,1,INT32_MAX));
    if (!advice) throw std::runtime_error("Check observations, state and increasing checkpoint");
    const auto& a=*advice;
    Json out=Json::object(), s=Json::object();
    auto number=[](int64_t n){return Json::number(n);};
    s.set("lastTick",number(state.lastTick));
    s.set("lastCueTick",number(state.lastCueTick));
    s.set("difficulty",number(state.difficulty));
    s.set("initialized",Json::fromBool(state.initialized));
    s.set("issuedCue",Json::fromBool(state.issuedCue));
    out.set("state",s);
    out.set("powerPercent",number(o.powerPercent));
    out.set("base",number(base));
    out.set("target",number(a.target));
    out.set("offset",number(a.offset));
    out.set("cue",Json::string(a.cue==lib::AiDirectorCue::Rest?"rest":a.cue==lib::AiDirectorCue::Challenge?"challenge":"none"));
    out.set("hint",Json::fromBool(a.hint));
    out.set("resource",Json::fromBool(a.resource));
    out.set("offerEasy",Json::fromBool(a.offerEasy));
    out.set("calibrated",Json::fromBool(a.calibrated));
    out.set("matchmakingOnly",Json::fromBool(o.ranked));
    out.set("excluded",Json::fromBool(o.excluded));
    out.set("basePreset",row["preset"]);
    Json selected=row["preset"];
    if (o.ranked) selected=Json{};
    if (selected.isString() && a.offset) {
        const Json* samples=&spec["presets"];
        for (auto& stage:spec["cohorts"].items())
            if (stage.getInt("from")<=level) samples=&stage["presets"];
        const auto& rows=samples->items();
        int start=0;
        for (int i=0;i<int(rows.size());++i) if (rows[i].getStr("id")==selected.str()) start=i;
        const double current=row["lossRate"].toDouble()*1000;
        double best=std::abs(current-a.target);
        for (int i=0;i<int(rows.size());++i) {
            if (std::abs(i-start)>report.getInt("maxStep")) continue;
            const double rate=1000.0*rows[i].getInt("losses")/rows[i].getInt("matches");
            if ((rate-current)*a.offset<=0 || std::abs(rate-current)>std::abs(a.offset)+1e-8) continue;
            if (std::abs(rate-a.target)+1e-8<best) {
                selected=rows[i]["id"];
                best=std::abs(rate-a.target);
            }
        }
    }
    out.set("preset",selected);
    if (selected.isString() && report.has("settings"))
        out.set("settings",report["settings"][selected.str()]);
    return out;
}
} // namespace aiverse::editor::difficulty
