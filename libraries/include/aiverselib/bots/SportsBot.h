#pragma once
// Sports positioning bot (sports-rules): one decision step per team per tick. Off the ball every player holds its
// formation slot (sportsSlotTarget for the attack / defend / neutral phase); without the ball the nearest player
// presses the holder and tackles in range, the next one marks the most dangerous opponent between it and the goal;
// a free ball is chased by the player with the earliest interception (sportsInterceptPoint). The holder shoots
// inside shootRange with an open lane, passes to the teammate with the best progress-minus-pressure score along an
// open lane, or dribbles toward goal away from pressure. Returns player-equivalent orders: a move target for the
// owner's movement and an optional mechanics::SportsAction for stepSports. RNG only through the passed Random.
#include "../mechanics/SportsFormation.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>
namespace aiverse::lib::bots {
enum class SportsBotIntent:uint8_t{Formation,Press,Mark,Chase,Support,Dribble,Pass,Shoot,Restart};
struct SportsBotConfig{
    Real shootRange=Real::fromInt(12),laneWidth=Real::fromRatio(9,10),pressureRadius=Real::fromRatio(25,10),passMinGain=Real::fromInt(2);
    Real markDistance=Real::fromRatio(15,10),keeperRange=Real::fromInt(3),runSpeed=Real::fromInt(6),aimFraction=Real::fromRatio(6,10),pressureWeight=Real::fromInt(2);
    int64_t tackleMilli=300,passPowerMilli=650,shotPowerMilli=1000;
    uint32_t decisionTicks=6,reactionTicks=6;
};
struct SportsBotState{std::map<int64_t,int64_t> slots;int64_t holder=0;uint32_t holderSince=0,nextDecision=0,lastTick=0;mechanics::SportsTeamPhase phase=mechanics::SportsTeamPhase::Neutral;bool initialized=false;};
struct SportsBotOrder{int64_t player=0;Vec2 moveTo{};bool sprint=false;mechanics::SportsAction action{};SportsBotIntent intent=SportsBotIntent::Formation;};

namespace sportsBotDetail {
inline Vec2 unit(Vec2 v){return mechanics::sportsDetail::unit(v);}
// True when no opponent stands within width of the segment from a to b (endpoints excluded by 0.5 m).
inline bool laneOpen(Vec2 a,Vec2 b,int64_t team,std::span<const mechanics::SportsPlayer> players,Real width){
    auto ab=b-a;auto l=ab.lengthSq();if(l<=Real{})return true;
    for(const auto& p:players){
        if(p.team==team||!p.active)continue;auto t=(p.position-a).dot(ab)/l;if(t<=Real{}||t>=1_fx)continue;
        if((a+ab*t-p.position).length()<=width)return false;
    }
    return true;
}
inline Real nearestOpponent(Vec2 at,int64_t team,std::span<const mechanics::SportsPlayer> players){
    Real best=Real::fromInt(1000);for(const auto& p:players)if(p.team!=team&&p.active)best=fxMin(best,(p.position-at).length());return best;
}
}
inline bool valid(const SportsBotConfig& c){
    using mechanics::sportsDetail::sportsNonneg;using mechanics::sportsDetail::sportsMilli;
    return sportsNonneg(c.shootRange,Real::fromInt(1000))&&sportsNonneg(c.laneWidth,Real::fromInt(100))&&sportsNonneg(c.pressureRadius,Real::fromInt(100))&&fxAbs(c.passMinGain)<=Real::fromInt(1000)
        &&sportsNonneg(c.markDistance,Real::fromInt(100))&&sportsNonneg(c.keeperRange,Real::fromInt(100))&&mechanics::sportsDetail::sportsPositive(c.runSpeed,mechanics::kSportsMaxSpeed)&&sportsNonneg(c.aimFraction,1_fx)&&sportsNonneg(c.pressureWeight,Real::fromInt(100))
        &&sportsMilli(c.tackleMilli)&&sportsMilli(c.passPowerMilli)&&sportsMilli(c.shotPowerMilli)&&c.decisionTicks>=1&&c.decisionTicks<=3600&&c.reactionTicks<=3600;
}
inline bool valid(const SportsBotState& s){
    if(s.slots.size()>mechanics::kSportsMaxSlots||s.holder<0||uint8_t(s.phase)>uint8_t(mechanics::SportsTeamPhase::Neutral))return false;
    for(auto [slot,player]:s.slots)if(slot<=0||player<=0)return false;return true;
}

// roster: this team's players with their preferred roles; players: every player on the field (as given to stepSports).
inline std::optional<std::vector<SportsBotOrder>> stepSportsBot(const SportsBotConfig& c,const mechanics::SportsRulesConfig& rules,const mechanics::SportsField& field,
    const mechanics::SportsFormation& formation,SportsBotState& s,uint32_t tick,Real dt,int64_t team,std::span<const mechanics::SportsSlotPlayer> roster,
    std::span<const mechanics::SportsPlayer> players,const mechanics::SportsState& match,Random& rng){
    using namespace sportsBotDetail;using mechanics::SportsTeamPhase;using mechanics::SportsActionKind;
    if(!valid(c)||!valid(rules)||!valid(field)||!valid(formation)||!valid(s)||!valid(match)||dt<=Real{}||dt>1_fx||roster.size()>mechanics::kSportsMaxPlayers||players.size()>mechanics::kSportsMaxPlayers
        ||mechanics::sportsDetail::teamIndex(match,team)<0||(s.initialized&&tick<=s.lastTick))return {};
    std::map<int64_t,const mechanics::SportsPlayer*> byId;for(const auto& p:players)if(!byId.emplace(p.id,&p).second)return {};
    for(const auto& r:roster){auto it=byId.find(r.id);if(it==byId.end()||it->second->team!=team)return {};}
    auto next=s;const int dir=mechanics::sportsAttackDirection(rules,match,team);
    const Vec2 goal{field.halfLength*int64_t(dir),Real{}},ownGoal{-goal.x,Real{}};
    const auto& ball=match.ball;
    // Possession changes are perceived after reactionTicks.
    if(!next.initialized||ball.owner!=next.holder){next.holder=ball.owner;next.holderSince=tick;}
    SportsTeamPhase seen=SportsTeamPhase::Neutral;
    if(ball.owner){seen=byId.contains(ball.owner)&&byId.at(ball.owner)->team==team?SportsTeamPhase::Attack:SportsTeamPhase::Defend;}
    if(!next.initialized||tick>=next.holderSince+c.reactionTicks||seen==SportsTeamPhase::Attack)next.phase=seen;
    std::vector<mechanics::SportsSlotPlayer> current(roster.begin(),roster.end());for(auto& r:current)r.position=byId.at(r.id)->position;
    next.slots=mechanics::sportsAssignSlots(field,formation,dir,current,next.slots);
    std::map<int64_t,Vec2> home;
    for(const auto& slot:formation.slots){auto it=next.slots.find(slot.id);if(it!=next.slots.end())home[it->second]=mechanics::sportsSlotTarget(field,slot,dir,next.phase,ball.position);}
    std::vector<SportsBotOrder> orders;
    for(const auto& r:roster){SportsBotOrder o;o.player=r.id;auto h=home.find(r.id);o.moveTo=h!=home.end()?h->second:byId.at(r.id)->position;orders.push_back(o);}
    std::sort(orders.begin(),orders.end(),[](const auto& a,const auto& b){return a.player<b.player;});
    // Keeper: off the ball it guards the line between the ball and the goal centre, at most keeperRange out.
    for(const auto& sl:formation.slots){
        auto it=next.slots.find(sl.id);if(sl.role!=mechanics::SportsRole::Keeper||it==next.slots.end()||next.phase==SportsTeamPhase::Attack)continue;
        auto to=ball.position-ownGoal;auto d=to.length();auto& o=*std::find_if(orders.begin(),orders.end(),[&](const auto& x){return x.player==it->second;});
        o.moveTo=ownGoal+unit(to)*fxMin(c.keeperRange,fxMax(Real{},d-1_fx));o.moveTo.x=fxClamp(o.moveTo.x,-field.halfLength,field.halfLength);
    }
    auto order=[&](int64_t id)->SportsBotOrder&{return *std::find_if(orders.begin(),orders.end(),[&](const auto& o){return o.player==id;});};
    auto nearestOwn=[&](Vec2 at,int64_t skip,int64_t skip2=0)->int64_t{int64_t best=0;Real bd{};for(const auto& r:roster){if(r.id==skip||r.id==skip2||!byId.at(r.id)->active)continue;auto d=(byId.at(r.id)->position-at).lengthSq();if(!best||d<bd){best=r.id;bd=d;}}return best;};
    if(match.phase==mechanics::SportsPhase::Dead){
        if(match.restartTeam==team||match.restartTeam==0){auto taker=nearestOwn(match.restartSpot,0);if(taker){auto& o=order(taker);o.moveTo=match.restartSpot;o.sprint=true;o.intent=SportsBotIntent::Restart;}}
    }else if(match.phase==mechanics::SportsPhase::Live&&next.phase==SportsTeamPhase::Attack&&byId.contains(ball.owner)&&byId.at(ball.owner)->team==team){
        const auto& holder=*byId.at(ball.owner);auto& o=order(holder.id);
        auto pressure=nearestOpponent(holder.position,team,players);
        for(auto& x:orders)if(x.player!=holder.id)x.intent=SportsBotIntent::Support;
        // Dribble toward goal, sidestepping the nearest pressure.
        auto toGoal=unit(goal-holder.position);o.moveTo=holder.position+toGoal*Real::fromInt(4);o.sprint=true;o.intent=SportsBotIntent::Dribble;
        if(pressure<c.pressureRadius){
            for(const auto& p:players)if(p.team!=team&&p.active&&(p.position-holder.position).length()==pressure){auto away=unit(holder.position-p.position);o.moveTo=holder.position+unit(toGoal*Real::fromInt(2)+away)*Real::fromInt(4);break;}
        }
        if(tick>=next.nextDecision){
            next.nextDecision=tick+c.decisionTicks;
            auto aimY=field.goalHalfWidth*c.aimFraction;
            Vec2 left{goal.x,aimY},right{goal.x,-aimY};
            bool leftOpen=laneOpen(holder.position,left,team,players,c.laneWidth),rightOpen=laneOpen(holder.position,right,team,players,c.laneWidth);
            if((goal-holder.position).length()<=c.shootRange&&(leftOpen||rightOpen)){
                Vec2 aim=leftOpen&&rightOpen?(rng.below(2)?left:right):leftOpen?left:right;
                o.action={holder.id,SportsActionKind::Shoot,aim,0,c.shotPowerMilli};o.intent=SportsBotIntent::Shoot;
            }else{
                int64_t best=0;Real bestScore{};
                for(const auto& r:roster){
                    if(r.id==holder.id)continue;const auto& mate=*byId.at(r.id);if(!mate.active)continue;
                    if(!laneOpen(holder.position,mate.position,team,players,c.laneWidth))continue;
                    auto gain=(mate.position.x-holder.position.x)*int64_t(dir);auto free=nearestOpponent(mate.position,team,players);
                    auto score=gain-fxMax(Real{},c.pressureRadius-free)*c.pressureWeight;
                    if(!best||score>bestScore){best=r.id;bestScore=score;}
                }
                if(best&&(bestScore>=c.passMinGain||(pressure<c.pressureRadius&&bestScore> -c.passMinGain*2))){o.action={holder.id,SportsActionKind::Pass,{},best,c.passPowerMilli};o.intent=SportsBotIntent::Pass;}
            }
        }
    }else if(match.phase==mechanics::SportsPhase::Live&&next.phase==SportsTeamPhase::Defend&&ball.owner&&byId.contains(ball.owner)){
        const auto& holder=*byId.at(ball.owner);auto presser=nearestOwn(holder.position,0);
        if(presser){
            auto& o=order(presser);o.moveTo=holder.position+holder.velocity*Real::fromRatio(3,10);o.sprint=true;o.intent=SportsBotIntent::Press;
            if((byId.at(presser)->position-holder.position).length()<=rules.tackleRange&&tick>=ball.ownedSince+rules.possessionLockTicks&&mechanics::sportsDetail::roll(rng,c.tackleMilli))
                o.action={presser,SportsActionKind::Tackle,holder.position,0,0};
            const mechanics::SportsPlayer* danger=nullptr;Real bd{};
            for(const auto& p:players)if(p.team!=team&&p.active&&p.id!=holder.id){auto d=(p.position-ownGoal).lengthSq();if(!danger||d<bd||(d==bd&&p.id<danger->id)){danger=&p;bd=d;}}
            int64_t keeper=0;for(const auto& sl:formation.slots){auto it=next.slots.find(sl.id);if(it!=next.slots.end()&&sl.role==mechanics::SportsRole::Keeper)keeper=it->second;}
            if(danger){auto marker=nearestOwn(danger->position,presser,keeper);if(marker){auto& m=order(marker);m.moveTo=danger->position+unit(ownGoal-danger->position)*c.markDistance;m.intent=SportsBotIntent::Mark;}}
        }
    }else if(match.phase==mechanics::SportsPhase::Live&&!ball.owner){
        int64_t chaser=0;uint32_t bestTicks=0;Vec2 point{};
        for(const auto& r:roster){
            const auto& p=*byId.at(r.id);if(!p.active)continue;auto it=mechanics::sportsInterceptPoint(rules,ball,p.position,c.runSpeed,dt);
            auto ticks=it.found?it.ticks:UINT32_MAX;if(!chaser||ticks<bestTicks){chaser=r.id;bestTicks=ticks;point=it.point;}
        }
        if(chaser){auto& o=order(chaser);o.moveTo=point;o.sprint=true;o.intent=SportsBotIntent::Chase;}
    }
    next.lastTick=tick;next.initialized=true;s=std::move(next);return orders;
}
}
