#pragma once
#include "engine/mechanics/Namespace.h"
// Pre-match lobby: players gather until `fillPlayers` joined or `maxWaitTicks` passed with at least
// `minPlayers`; then a countdown of `countdownTicks` runs and the match starts. If the count drops below
// minPlayers during the countdown it is cancelled. The owner adds bots to fill empty seats on Start when
// it wants full matches (botFill tells how many). Join / leave validation stays with the session owner.
#include "engine/mechanics/laststanding/Common.h"
namespace aiverse::lib::mechanics {
struct LastStandingLobbyDef{uint32_t minPlayers=2,fillPlayers=100,maxPlayers=100,maxWaitTicks=1800,countdownTicks=300;bool fillWithBots=true;};
enum class LastStandingLobbyStage:uint8_t{Gathering,Countdown,Started};
struct LastStandingLobbyState{LastStandingLobbyStage stage=LastStandingLobbyStage::Gathering;uint32_t opened=0,countdownFrom=0,lastTick=0;bool initialized=false;bool operator==(const LastStandingLobbyState&)const=default;};
enum class LastStandingLobbyEventKind:uint8_t{CountdownStarted,CountdownCancelled,Started};
struct LastStandingLobbyEvent{LastStandingLobbyEventKind kind{};uint32_t players=0,botFill=0;bool operator==(const LastStandingLobbyEvent&)const=default;};
using LastStandingLobbyEvents=std::vector<LastStandingLobbyEvent>;
inline bool valid(const LastStandingLobbyDef& d){return d.minPlayers>=1&&d.minPlayers<=d.fillPlayers&&d.fillPlayers<=d.maxPlayers&&d.maxPlayers<=kLastStandingMaxCompetitors&&d.maxWaitTicks<=kLastStandingMaxTicks&&d.countdownTicks<=kLastStandingMaxTicks;}
inline bool valid(const LastStandingLobbyState& s){return uint8_t(s.stage)<=uint8_t(LastStandingLobbyStage::Started)&&s.opened<=s.lastTick&&(s.initialized||!s.lastTick);}
inline uint32_t lastStandingLobbyTicksLeft(const LastStandingLobbyDef& d,const LastStandingLobbyState& s,uint32_t tick){auto end=s.countdownFrom+d.countdownTicks;return s.stage==LastStandingLobbyStage::Countdown&&end>tick?end-tick:0;}
inline std::optional<LastStandingLobbyEvents> stepLastStandingLobby(const LastStandingLobbyDef& d,LastStandingLobbyState& state,uint32_t players,uint32_t tick){
    using K=LastStandingLobbyEventKind;
    if(!valid(d)||!valid(state)||players>d.maxPlayers||!lastStandingDetail::nextTick(state.initialized,state.lastTick,tick))return {};
    auto s=state;if(!s.initialized){s.initialized=true;s.opened=tick;}s.lastTick=tick;LastStandingLobbyEvents events;
    if(s.stage==LastStandingLobbyStage::Gathering&&players>=d.minPlayers&&(players>=d.fillPlayers||tick>=s.opened+d.maxWaitTicks)){
        s.stage=LastStandingLobbyStage::Countdown;s.countdownFrom=tick;events.push_back({K::CountdownStarted,players,0});
    }else if(s.stage==LastStandingLobbyStage::Countdown&&players<d.minPlayers){s.stage=LastStandingLobbyStage::Gathering;events.push_back({K::CountdownCancelled,players,0});}
    if(s.stage==LastStandingLobbyStage::Countdown&&tick>=s.countdownFrom+d.countdownTicks){
        s.stage=LastStandingLobbyStage::Started;events.push_back({K::Started,players,d.fillWithBots&&players<d.fillPlayers?d.fillPlayers-players:0});
    }
    state=s;return events;
}
}
