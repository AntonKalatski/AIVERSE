#pragma once
#include "engine/mechanics/Namespace.h"
// secret-state: hidden information for authoritative multiplayer (cards, fog-of-war objects, sealed bids, simultaneous
// orders). The server keeps the true state; clients only receive projections.
// - Secret zones: every object (card, tile, token) lives in a zone with a visibility rule (owner only, everyone,
//   nobody, a list of seats). projectForSeat returns per-seat opaque handles instead of ids for hidden objects, and
//   reshuffling a zone re-keys the handles, so a client cannot follow a card through a shuffle; reveal events tell each
//   seat what became visible. Every projection carries a version so a reconnecting client asks for a full snapshot of
//   its seat (`snapshotForSeat`) and then applies versions in order.
// - Commit/reveal rounds for simultaneous decisions: each seat submits a commitment (hash of value and salt); reveals
//   are checked against it; the round resolves when all seats revealed or the deadline passed (missing = default).
//   The default hash is FNV-1a (fine against curious clients under an authoritative server); when players must not
//   trust the server or each other use SecureCommitRound: SHA-256 over round id, seat, value and a 256-bit salt.
// - SHA-256 zone commitments: every projection carries, for each zone the seat cannot see, a commitment to the zone's
//   exact contents and order at that version (salt derived from the server secret, never sent). revealZone opens it
//   later (end of match, audit); verifyZoneReveal lets any client check that the server did not change the deck.
// - Transport (engine/net snapshot-delta): SecretSeatSender keeps one delta stream per seat and sends each seat only
//   its own projection; reconnect resets that seat's stream so the next packet is a full snapshotForSeat.
//   SecretSeatReceiver decodes on the client. Projections never touch SecretState, so reconnect cannot change the
//   shuffle RNG input, deck order or version. Acks and packet delivery go through the host's existing engine/net Conn.
// Integer ids, ascending order; record kinds 222 (SecretState), 223 (CommitRound) and 224 (SecureCommitRound).
#include "engine/mechanics/PolicyCommon.h"
#include "engine/core/SnapshotDelta.h"
#include "engine/pack/Sha256.h"
#include <array>
#include <string_view>
namespace aiverse::lib::mechanics {
enum class Visibility:uint8_t {Owner,Everyone,Nobody,Seats};
struct SecretZone {int64_t id=0,owner=0;Visibility visibility=Visibility::Owner;std::vector<int32_t> seats;bool ordered=true;};   // seats: for Visibility::Seats
struct SecretState {std::map<int64_t,SecretZone> zones;std::map<int64_t,int64_t> objectZone;std::map<int64_t,std::vector<int64_t>> zoneObjects;   // zone -> ordered objects
    std::map<int64_t,uint64_t> zoneEpoch;uint64_t secret=0,version=0;};          // secret: server-only key for handles (never sent)
struct SeatObject {uint64_t handle=0;int64_t object=0;bool visible=false;};       // object 0 when hidden
// 256-bit SHA-256 digest / salt. A zero digest means "no commitment".
struct CommitDigest {std::array<uint8_t,32> bytes{};bool operator==(const CommitDigest&)const=default;
    bool empty()const{return std::all_of(bytes.begin(),bytes.end(),[](uint8_t b){return b==0;});}};
struct CommitSalt {std::array<uint8_t,32> bytes{};bool operator==(const CommitSalt&)const=default;};
struct SeatZoneView {int64_t zone=0;std::vector<SeatObject> objects;std::size_t count=0;CommitDigest commitment;};   // commitment: hidden zones only
struct SeatView {int32_t seat=0;uint64_t version=0;std::vector<SeatZoneView> zones;};
struct RevealEvent {int32_t seat=0;int64_t object=0,zone=0;};
inline bool canSee(const SecretZone& z,int32_t seat){switch(z.visibility){case Visibility::Everyone:return true;case Visibility::Nobody:return false;
    case Visibility::Owner:return z.owner==seat;default:return std::find(z.seats.begin(),z.seats.end(),seat)!=z.seats.end();}}
inline uint64_t secretHandle(const SecretState& s,int64_t zone,int64_t object,int32_t seat){
    Hasher h;h.u64(s.secret);h.i64(zone);h.u64(s.zoneEpoch.contains(zone)?s.zoneEpoch.at(zone):0);h.i64(object);h.i32(seat);return h.value()|1;}
inline bool addZone(SecretState& s,SecretZone z){if(z.id<=0||s.zones.contains(z.id)||uint8_t(z.visibility)>3)return false;std::sort(z.seats.begin(),z.seats.end());s.zones[z.id]=z;s.zoneObjects[z.id];++s.version;return true;}
inline bool placeObject(SecretState& s,int64_t object,int64_t zone,std::vector<RevealEvent>* reveals=nullptr,std::span<const int32_t> seats={}){
    if(object<=0||!s.zones.contains(zone))return false;
    std::optional<int64_t> from;if(auto it=s.objectZone.find(object);it!=s.objectZone.end()){from=it->second;auto& v=s.zoneObjects[it->second];v.erase(std::find(v.begin(),v.end(),object));}
    s.objectZone[object]=zone;s.zoneObjects[zone].push_back(object);++s.version;
    if(reveals)for(auto seat:seats){bool before=from&&canSee(s.zones.at(*from),seat),after=canSee(s.zones.at(zone),seat);if(after&&!before)reveals->push_back({seat,object,zone});}
    return true;
}
// Deterministic shuffle from a server seed; re-keys the zone so old handles no longer match.
inline bool shuffleZone(SecretState& s,int64_t zone,uint64_t seed){auto it=s.zoneObjects.find(zone);if(it==s.zoneObjects.end())return false;Random r(seed);auto& v=it->second;
    for(std::size_t i=v.size();i>1;--i)std::swap(v[i-1],v[r.below(uint32_t(i))]);++s.zoneEpoch[zone];++s.version;return true;}
namespace secretDetail {
// Domain-separated SHA-256 over fixed-width little-endian fields (identical bytes on every platform).
struct Sha {pack::Sha256 h;
    explicit Sha(std::string_view domain){u64(domain.size());h.update(domain.data(),domain.size());}
    void u64(uint64_t v){uint8_t b[8];for(int i=0;i<8;++i)b[i]=uint8_t(v>>(8*i));h.update(b,8);}
    void i64(int64_t v){u64(uint64_t(v));}
    void raw(const std::array<uint8_t,32>& b){h.update(b.data(),b.size());}
    std::array<uint8_t,32> finish(){return h.finish();}};
}
// Opening of a zone commitment: exact contents and order of one zone at one state version.
struct ZoneReveal {int64_t zone=0;uint64_t epoch=0,version=0;std::vector<int64_t> objects;CommitSalt salt;};
// Salt for (zone, epoch, version), derived from the server-only secret: unique per commitment, never sent before reveal.
inline CommitSalt zoneSalt(const SecretState& s,int64_t zone,uint64_t epoch,uint64_t version){
    secretDetail::Sha h("aiverse-secret-zone-salt-v1");h.u64(s.secret);h.i64(zone);h.u64(epoch);h.u64(version);return {h.finish()};}
inline CommitDigest zoneCommitment(const ZoneReveal& r){
    secretDetail::Sha h("aiverse-secret-zone-v1");h.i64(r.zone);h.u64(r.epoch);h.u64(r.version);h.u64(r.objects.size());
    for(auto o:r.objects)h.i64(o);h.raw(r.salt.bytes);return {h.finish()};}
// Server: open a zone as it is now (store it when committing if the reveal comes later, e.g. the deck after a shuffle).
inline std::optional<ZoneReveal> revealZone(const SecretState& s,int64_t zone){auto it=s.zoneObjects.find(zone);if(it==s.zoneObjects.end())return std::nullopt;
    uint64_t epoch=s.zoneEpoch.contains(zone)?s.zoneEpoch.at(zone):0;return ZoneReveal{zone,epoch,s.version,it->second,zoneSalt(s,zone,epoch,s.version)};}
// Client: true when the opening matches the commitment this client received for that zone.
inline bool verifyZoneReveal(const CommitDigest& commitment,const ZoneReveal& r){return !commitment.empty()&&zoneCommitment(r)==commitment;}
inline CommitDigest currentZoneCommitment(const SecretState& s,int64_t zone){auto r=revealZone(s,zone);return r?zoneCommitment(*r):CommitDigest{};}
inline SeatView projectForSeat(const SecretState& s,int32_t seat){
    SeatView view{seat,s.version,{}};
    for(auto& [zid,z]:s.zones){SeatZoneView zv{zid,{},s.zoneObjects.at(zid).size(),{}};bool see=canSee(z,seat);
        if(!see)zv.commitment=currentZoneCommitment(s,zid);
        for(auto obj:s.zoneObjects.at(zid))zv.objects.push_back({secretHandle(s,zid,obj,seat),see?obj:0,see});
        if(!z.ordered&&!see)std::sort(zv.objects.begin(),zv.objects.end(),[](auto& a,auto& b){return a.handle<b.handle;});    // unordered hidden zones leak no order
        view.zones.push_back(std::move(zv));}
    return view;
}
inline SeatView snapshotForSeat(const SecretState& s,int32_t seat){return projectForSeat(s,seat);}
// Server-side lookup of a client's handle (a client plays "the card with handle H").
inline std::optional<int64_t> resolveHandle(const SecretState& s,int32_t seat,int64_t zone,uint64_t handle){auto it=s.zoneObjects.find(zone);if(it==s.zoneObjects.end())return std::nullopt;
    for(auto obj:it->second)if(secretHandle(s,zone,obj,seat)==handle)return obj;return std::nullopt;}
inline void io(Archive& a,SecretZone& z){a(z.id,z.owner,z.visibility,z.seats,z.ordered);}
inline void io(Archive& a,SecretState& s){a(s.zones,s.objectZone,s.zoneObjects,s.zoneEpoch,s.secret,s.version);}
inline uint16_t stateKind(const SecretState&){return 222;}
inline bool valid(const SecretState& s){for(auto& [o,z]:s.objectZone){auto it=s.zoneObjects.find(z);if(o<=0||it==s.zoneObjects.end()||std::find(it->second.begin(),it->second.end(),o)==it->second.end())return false;}
    std::size_t n=0;for(auto& [z,v]:s.zoneObjects){if(!s.zones.contains(z))return false;n+=v.size();}return n==s.objectZone.size();}

// ---- Commit / reveal.
namespace commitDetail {
template<class R> bool canCommit(const R& r,int32_t seat){return !r.resolved&&std::find(r.seats.begin(),r.seats.end(),seat)!=r.seats.end()&&!r.commits.contains(seat);}
// Reveals are accepted only after every seat committed (nobody can adapt to an early reveal).
template<class R> bool canReveal(const R& r,int32_t seat){return !r.resolved&&r.commits.size()==r.seats.size()&&r.commits.contains(seat)&&!r.reveals.contains(seat);}
template<class R> std::optional<std::map<int32_t,int64_t>> resolve(R& r,uint32_t tick){
    if(r.resolved)return std::nullopt;if(r.reveals.size()<r.seats.size()&&tick<r.deadline)return std::nullopt;
    std::map<int32_t,int64_t> out;for(auto seat:r.seats)out[seat]=r.reveals.contains(seat)?r.reveals.at(seat):r.defaultValue;r.resolved=true;return out;}
template<class R> bool validRound(const R& r){for(auto& [s,c]:r.commits)if(std::find(r.seats.begin(),r.seats.end(),s)==r.seats.end())return false;for(auto& [s,v]:r.reveals)if(!r.commits.contains(s))return false;return true;}
}
using CommitHash=uint64_t(*)(int64_t value,uint64_t salt);
inline uint64_t fnvCommit(int64_t value,uint64_t salt){Hasher h;h.str("aiverse-commit");h.i64(value);h.u64(salt);return h.value();}
struct CommitRound {std::vector<int32_t> seats;std::map<int32_t,uint64_t> commits;std::map<int32_t,int64_t> reveals;uint32_t deadline=0;int64_t defaultValue=0;bool resolved=false;};
enum class CommitResult:uint8_t {Accepted,Rejected,BadReveal,Resolved};
inline CommitResult submitCommit(CommitRound& r,int32_t seat,uint64_t commitment){if(!commitDetail::canCommit(r,seat))return CommitResult::Rejected;r.commits[seat]=commitment;return CommitResult::Accepted;}
inline CommitResult submitReveal(CommitRound& r,int32_t seat,int64_t value,uint64_t salt,CommitHash hash=fnvCommit){
    if(!commitDetail::canReveal(r,seat))return CommitResult::Rejected;
    if(hash(value,salt)!=r.commits.at(seat))return CommitResult::BadReveal;r.reveals[seat]=value;return CommitResult::Accepted;}
// Resolves when all seats revealed or the deadline passed; missing seats get defaultValue. Returns values by seat.
inline std::optional<std::map<int32_t,int64_t>> resolveRound(CommitRound& r,uint32_t tick){return commitDetail::resolve(r,tick);}
inline void io(Archive& a,CommitRound& r){a(r.seats,r.commits,r.reveals,r.deadline,r.defaultValue,r.resolved);}
inline uint16_t stateKind(const CommitRound&){return 223;}
inline bool valid(const CommitRound& r){return commitDetail::validRound(r);}

// SHA-256 commit/reveal for servers or peers that are not trusted. The commitment binds the round id and the seat, so a
// seat cannot copy another seat's commitment and echo its reveal, and a commitment from one round is useless in another.
// The salt is 32 bytes from a cryptographic source on the committing client (engine/net secureRandom).
inline CommitDigest sha256Commit(uint64_t round,int32_t seat,int64_t value,const CommitSalt& salt){
    secretDetail::Sha h("aiverse-commit-sha256-v1");h.u64(round);h.i64(seat);h.i64(value);h.raw(salt.bytes);return {h.finish()};}
struct SecureCommitRound {uint64_t id=0;std::vector<int32_t> seats;std::map<int32_t,CommitDigest> commits;std::map<int32_t,int64_t> reveals;uint32_t deadline=0;int64_t defaultValue=0;bool resolved=false;};
inline CommitResult submitCommit(SecureCommitRound& r,int32_t seat,const CommitDigest& commitment){
    if(commitment.empty()||!commitDetail::canCommit(r,seat))return CommitResult::Rejected;r.commits[seat]=commitment;return CommitResult::Accepted;}
inline CommitResult submitReveal(SecureCommitRound& r,int32_t seat,int64_t value,const CommitSalt& salt){
    if(!commitDetail::canReveal(r,seat))return CommitResult::Rejected;
    if(sha256Commit(r.id,seat,value,salt)!=r.commits.at(seat))return CommitResult::BadReveal;r.reveals[seat]=value;return CommitResult::Accepted;}
inline std::optional<std::map<int32_t,int64_t>> resolveRound(SecureCommitRound& r,uint32_t tick){return commitDetail::resolve(r,tick);}
inline void io(Archive& a,CommitDigest& d){for(auto& b:d.bytes)io(a,b);}
inline void io(Archive& a,CommitSalt& d){for(auto& b:d.bytes)io(a,b);}
inline void io(Archive& a,SecureCommitRound& r){a(r.id,r.seats,r.commits,r.reveals,r.deadline,r.defaultValue,r.resolved);}
inline uint16_t stateKind(const SecureCommitRound&){return 224;}
inline bool valid(const SecureCommitRound& r){for(auto& [s,c]:r.commits)if(c.empty())return false;return commitDetail::validRound(r);}

// ---- Transport through engine/net snapshot-delta (no second protocol).
// A SeatView becomes a delta::RecordSet: record 0 = header (seat, version), record <zone id> = that zone's view.
// Zone ids must fit 1..UINT32_MAX to travel. The server never puts another seat's view into a seat's stream.
inline constexpr uint32_t kSeatViewHeaderRecord=0;
inline constexpr std::size_t kSeatViewMaxObjects=65536;
inline void io(Archive& a,SeatObject& o){a(o.handle,o.object,o.visible);}
inline std::optional<delta::RecordSet> seatViewRecords(const SeatView& v){
    delta::RecordSet out;{std::string b;Archive a(&b);auto seat=v.seat;auto version=v.version;a(seat,version);out[kSeatViewHeaderRecord]=std::move(b);}
    for(const auto& z:v.zones){if(z.zone<=0||uint64_t(z.zone)>UINT32_MAX||z.objects.size()>kSeatViewMaxObjects)return std::nullopt;
        auto copy=z;uint64_t count=copy.count;std::string b;Archive a(&b);a(copy.zone,count,copy.objects,copy.commitment);out[uint32_t(z.zone)]=std::move(b);}
    return out;
}
// Client side: rejects malformed records (bad sizes, ids that do not match, a hidden object carrying its id).
inline std::optional<SeatView> seatViewFromRecords(const delta::RecordSet& records){
    auto head=records.find(kSeatViewHeaderRecord);if(head==records.end())return std::nullopt;
    SeatView v;{Archive a(head->second);a(v.seat,v.version);if(!a.ok()||a.remaining())return std::nullopt;}
    for(auto it=std::next(head);it!=records.end();++it){SeatZoneView z;uint64_t count=0;Archive a(it->second);a(z.zone,count,z.objects,z.commitment);
        if(!a.ok()||a.remaining()||z.zone!=int64_t(it->first)||count!=z.objects.size()||count>kSeatViewMaxObjects)return std::nullopt;
        for(const auto& o:z.objects)if(o.visible!=(o.object!=0)||o.object<0)return std::nullopt;
        z.count=std::size_t(count);v.zones.push_back(std::move(z));}
    return v;
}
// Server: one delta stream per seat over the host's latest-state channel (Conn::sendLatest); acks come back from the client.
class SecretSeatSender {
public:
    // Packet carrying only `seat`'s projection; a delta against the newest view that seat acknowledged, or the full
    // snapshot after reconnect/first send. Empty when the view cannot be encoded (send nothing).
    std::string packet(const SecretState& s,int32_t seat){auto records=seatViewRecords(projectForSeat(s,seat));if(!records)return {};
        auto& p=peers_[seat];if(p.sequence==UINT32_MAX)return {};auto out=p.sender.encode(p.sequence+1,std::move(*records));if(!out.empty())++p.sequence;return out;}
    void acknowledge(int32_t seat,uint32_t sequence){if(auto it=peers_.find(seat);it!=peers_.end())it->second.sender.acknowledge(sequence);}
    // The seat reconnected (new connection, empty client cache): forget its baselines, keep its sequence increasing.
    void reconnect(int32_t seat){if(auto it=peers_.find(seat);it!=peers_.end())it->second.sender.reset();}
    bool lastWasFull(int32_t seat)const{auto it=peers_.find(seat);return it==peers_.end()||it->second.sender.lastWasFull();}
    void forget(int32_t seat){peers_.erase(seat);}
private:
    struct Peer {delta::DeltaSender sender;uint32_t sequence=0;};
    std::map<int32_t,Peer> peers_;
};
// Client: decodes its own seat's stream. A packet for another seat or with an older version is rejected.
class SecretSeatReceiver {
public:
    explicit SecretSeatReceiver(int32_t seat):seat_(seat){}
    std::optional<SeatView> receive(std::string_view packet,uint32_t* sequenceOut=nullptr){
        uint32_t sequence=0;auto records=receiver_.decode(packet,&sequence);if(!records)return std::nullopt;
        auto view=seatViewFromRecords(*records);if(!view||view->seat!=seat_||(view_&&view->version<view_->version))return std::nullopt;
        view_=*view;if(sequenceOut)*sequenceOut=sequence;return view;}
    // New connection after a drop: the server sends a full snapshot next, which this receiver must accept.
    void reconnect(){receiver_.reset();}
    const std::optional<SeatView>& view()const{return view_;}
    int32_t seat()const{return seat_;}
private:
    int32_t seat_=0;delta::DeltaReceiver receiver_;std::optional<SeatView> view_;
};
}
