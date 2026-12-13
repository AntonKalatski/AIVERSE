#pragma once
#include "engine/mechanics/Namespace.h"
// Versioned save records and checksum hashing for last-standing state. Record kinds 120..127 are reserved
// for this package (120..126 used). Definitions (SafeZoneDef, InsertionFlightDef, ...) are not saved: bind
// lastStandingDataHash (Data.h) of the loaded JSON in the owner's save envelope.
#include "engine/mechanics/laststanding/Bombardment.h"
#include "engine/mechanics/laststanding/Insertion.h"
#include "engine/mechanics/laststanding/Lobby.h"
#include "engine/mechanics/laststanding/Standings.h"
#include "engine/mechanics/laststanding/SupplyDrops.h"
#include "engine/mechanics/laststanding/SafeZone.h"
#include "engine/core/Archive.h"
#include "engine/core/Hash.h"
#include <string>
namespace aiverse::lib::mechanics {
inline void io(Archive& a,LastStandingCircle& c){a(c.center.x,c.center.y,c.radius);}
inline void io(Archive& a,LastStandingRng& r){a(r.state,r.inc);}
inline void io(Archive& a,SafeZoneState& s){a(s.stage,s.phase,s.stageStart,s.lastTick,s.from,s.to,s.rng,s.initialized);}
inline void io(Archive& a,BombardmentState& s){a(s.stage,s.strikes,s.activeFrom,s.lastTick,s.initialized,s.area,s.rng);}
inline void io(Archive& a,SupplyDrop& d){a(d.id,d.announced,d.lands,d.point.x,d.point.y,d.landed);}
inline void io(Archive& a,SupplyDropState& s){a(s.dropped,s.lastTick,s.falling,s.rng,s.initialized);}
inline void io(Archive& a,InsertionFlight& s){a(s.start,s.end,s.startTick,s.durationTicks,s.initialized);}
inline void io(Archive& a,SkydiverState& s){a(s.phase,s.position,s.velocity,s.phaseTick,s.lastTick,s.initialized);}
inline void io(Archive& a,LastStandingCompetitor& c){a(c.team,c.life,c.kills,c.knocks,c.revives,c.outTick,c.damage,c.knockedBy,c.knockedWeapon);}
inline void io(Archive& a,KillFeedEvent& e){a(e.kind,e.subject,e.actor,e.value,e.tick);}
inline void io(Archive& a,LastStandingTeamStanding& t){a(t.placement,t.outTick);}
inline void io(Archive& a,LastStandingStandings& s){a(s.players,s.teams,s.winner,s.started,s.finished,s.lastTick);}
inline void io(Archive& a,LastStandingLobbyState& s){a(s.stage,s.opened,s.countdownFrom,s.lastTick,s.initialized);}
inline uint16_t lastStandingKind(const SafeZoneState&){return 120;}
inline uint16_t lastStandingKind(const BombardmentState&){return 121;}
inline uint16_t lastStandingKind(const SupplyDropState&){return 122;}
inline uint16_t lastStandingKind(const InsertionFlight&){return 123;}
inline uint16_t lastStandingKind(const SkydiverState&){return 124;}
inline uint16_t lastStandingKind(const LastStandingStandings&){return 125;}
inline uint16_t lastStandingKind(const LastStandingLobbyState&){return 126;}
template<class State> concept LastStandingRecord=requires(Archive& a,State& s){lastStandingKind(s);io(a,s);valid(s);};
inline constexpr uint32_t kLastStandingRecordVersion=1;
template<LastStandingRecord State> std::string lastStandingSave(State s){
    if(!valid(s))return {};
    std::string bytes;Archive a(&bytes);uint32_t version=kLastStandingRecordVersion;auto kind=lastStandingKind(s);a(version,kind,s);return bytes;
}
// Rejects other kinds / versions, truncated or trailing bytes and states that fail validation.
template<LastStandingRecord State> bool lastStandingLoad(const std::string& bytes,State& state){
    if(bytes.size()>4*1024*1024)return false;
    Archive a(bytes);uint32_t version=0;uint16_t kind=0;State copy;a(version,kind);
    if(!a.ok()||version!=kLastStandingRecordVersion||kind!=lastStandingKind(copy))return false;
    a(copy);if(!a.ok()||a.remaining()||!valid(copy)||lastStandingSave(copy)!=bytes)return false;
    state=std::move(copy);return true;
}
template<LastStandingRecord State> void hashLastStanding(Hasher& h,const State& s){std::string bytes;Archive a(&bytes);auto copy=s;auto kind=lastStandingKind(copy);a(kind,copy);h.str(bytes);}
template<LastStandingRecord State> uint64_t lastStandingHash(const State& s){Hasher h;hashLastStanding(h,s);return h.value();}
}
