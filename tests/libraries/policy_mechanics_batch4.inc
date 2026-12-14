// Batch 4 of policy_mechanics_tests.cpp: watercraft, secret-state (with engine/net transport and SHA-256 commitments),
// lip-sync, touch-accessibility.
#include <aiverselib/mechanics/Watercraft.h>
#include <aiverselib/mechanics/SecretState.h>
#include <aiverselib/animation/LipSync.h>
#include <aiverselib/gameplay/TouchAccessibility.h>
#include <cmath>

inline void watercraft(){
    std::vector<HullBlock> blocks;int64_t id=1;for(int x=-1;x<=1;++x)for(int z=-2;z<=2;++z)blocks.push_back({id++,{Real::fromInt(x),{},Real::fromInt(z)},100_fx,Real::fromRatio(1,4)});
    auto hull=assembleHull(blocks);CHECK(hull&&hull->mass==1500_fx&&hull->points.size()==15);
    BoatConfig c;BoatState s;s.position={{},2_fx,{}};auto calm=[](Vec3){return WaterSample{};};
    for(uint32_t t=1;t<=1200;++t)CHECK(stepBoat(c,*hull,s,{},t,dt,calm));
    CHECK(fxAbs(s.velocity.y)<Real::fromRatio(1,2)&&s.position.y<1_fx&&s.position.y> -1_fx&&!s.sunk);     // floats near the surface
    BoatInput go{1_fx,Real::fromRatio(1,2)};auto yaw0=s.yaw;for(uint32_t t=1201;t<=1800;++t)stepBoat(c,*hull,s,go,t,dt,calm);
    CHECK(s.velocity.length()>1_fx&&s.yaw!=yaw0);roundtrip(s);
    auto heavy=blocks;for(auto& b:heavy)b.mass=1000_fx;auto sinker=assembleHull(heavy);BoatState d;d.position={};bool sunk=false;
    for(uint32_t t=1;t<=600&&!sunk;++t)sunk=stepBoat(c,*sinker,d,{},t,dt,calm)->sunk;CHECK(sunk);
    AircraftConfig ac;AircraftState a;a.position={{},500_fx,{}};a.velocity={{},{},50_fx};AircraftInput cruise{Real::fromRatio(7,10),Real::fromRatio(1,20)};
    for(uint32_t t=1;t<=120;++t)CHECK(stepAircraft(ac,a,cruise,t,dt));auto r=stepAircraft(ac,a,cruise,121,dt);CHECK(r&&r->lift>Real{}&&!r->stalled&&r->airspeed>20_fx);
    AircraftInput pullUp{{},1_fx};bool stall=false;for(uint32_t t=122;t<=900&&!stall;++t)stall=stepAircraft(ac,a,pullUp,t,dt)->stalled;CHECK(stall);roundtrip(a);
}
inline void secrets(){
    SecretState s;s.secret=0x1234;CHECK(addZone(s,{1,1,Visibility::Owner,{},true}));CHECK(addZone(s,{2,0,Visibility::Nobody,{},true}));CHECK(addZone(s,{3,0,Visibility::Everyone,{},true}));
    for(int64_t c=1;c<=5;++c)CHECK(placeObject(s,c,2));CHECK(shuffleZone(s,2,99));
    std::vector<RevealEvent> rev;std::array<int32_t,2> seats{1,2};auto drawn=s.zoneObjects[2].back();CHECK(placeObject(s,drawn,1,&rev,seats));
    CHECK(rev.size()==1&&rev[0].seat==1&&rev[0].object==drawn);
    auto v1=projectForSeat(s,1),v2=projectForSeat(s,2);
    CHECK(v1.zones[0].objects[0].object==drawn&&v2.zones[0].objects[0].object==0&&v2.zones[0].objects[0].handle!=v1.zones[0].objects[0].handle);
    for(auto& o:v2.zones[1].objects)CHECK(o.object==0);                                   // the deck is hidden from both
    auto h=v1.zones[0].objects[0].handle;CHECK(resolveHandle(s,1,1,h)==drawn&&!resolveHandle(s,2,1,h));
    auto before=projectForSeat(s,2).zones[1].objects;CHECK(shuffleZone(s,2,100));auto after=projectForSeat(s,2).zones[1].objects;
    for(auto& a:after)for(auto& b:before)CHECK(a.handle!=b.handle);                         // re-keyed: cards cannot be followed
    CHECK(placeObject(s,drawn,3,&rev,seats));CHECK(rev.back().seat==2&&rev.back().object==drawn);roundtrip(s);CHECK(snapshotForSeat(s,2).version==s.version);
    CommitRound round{{1,2},{},{},100,-1};CHECK(submitCommit(round,1,fnvCommit(7,11))==CommitResult::Accepted);
    CHECK(submitReveal(round,1,7,11)==CommitResult::Rejected);                              // not everyone committed yet
    CHECK(submitCommit(round,2,fnvCommit(3,5))==CommitResult::Accepted);CHECK(submitReveal(round,2,4,5)==CommitResult::BadReveal);
    CHECK(submitReveal(round,1,7,11)==CommitResult::Accepted);CHECK(!resolveRound(round,50));auto res=resolveRound(round,100);CHECK(res&&res->at(1)==7&&res->at(2)==-1);roundtrip(round);
}
// K2 acceptance: a card match sent through engine/net snapshot-delta. Every client (two players, one observer) decodes
// exactly its own projection; no packet carries a card id the receiving seat cannot see; reconnect gets the full snapshot
// and changes neither the RNG input nor the deck order; SHA-256 zone and decision commitments verify on reveal.
inline bool sameView(const SeatView& a,const SeatView& b){auto x=seatViewRecords(a),y=seatViewRecords(b);return x&&y&&*x==*y;}
inline bool packetHasId(const std::string& packet,int64_t id){std::string le(8,'\0');for(int i=0;i<8;++i)le[size_t(i)]=char(uint8_t(uint64_t(id)>>(8*i)));return packet.find(le)!=std::string::npos;}
inline void secretTransport(){
    CHECK(aiverse::pack::toHex(aiverse::pack::sha256("abc",3).data(),32)=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    constexpr int64_t kCard=7000000;                                      // ids that cannot collide with counts or versions in the bytes
    constexpr int32_t P1=1,P2=2,OBS=99;const std::array<int32_t,3> seats{P1,P2,OBS};
    // Server state and a control copy that sees the same match without any transport or reconnect.
    SecretState s;s.secret=0x5eed5eed12345678ull;
    CHECK(addZone(s,{10,P1,Visibility::Nobody,{},true}));CHECK(addZone(s,{11,P1,Visibility::Owner,{},true}));
    CHECK(addZone(s,{20,P2,Visibility::Nobody,{},true}));CHECK(addZone(s,{21,P2,Visibility::Owner,{},false}));
    CHECK(addZone(s,{30,0,Visibility::Everyone,{},true}));CHECK(addZone(s,{40,0,Visibility::Seats,{P1},true}));
    for(int64_t c=1;c<=10;++c){CHECK(placeObject(s,kCard+c,10));CHECK(placeObject(s,kCard+100+c,20));}
    CHECK(shuffleZone(s,10,0xA1));CHECK(shuffleZone(s,20,0xB2));
    auto deck1Opening=revealZone(s,10);CHECK(deck1Opening);           // server keeps the opening of the shuffled deck
    auto ctrl=s;
    auto visibleTo=[&](int32_t seat){std::set<int64_t> ids;for(auto& [zid,z]:s.zones)if(canSee(z,seat))for(auto o:s.zoneObjects.at(zid))ids.insert(o);return ids;};
    auto hiddenFrom=[&](int32_t seat){std::set<int64_t> ids;for(auto& [o,z]:s.objectZone)if(!canSee(s.zones.at(z),seat))ids.insert(o);return ids;};
    SecretSeatSender server;std::map<int32_t,SecretSeatReceiver> clients;for(auto seat:seats)clients.emplace(seat,SecretSeatReceiver(seat));
    std::map<int32_t,bool> online{{P1,true},{P2,true},{OBS,true}};std::size_t packets=0,deltas=0;
    // One network tick: the server sends each seat its own packet; an online client decodes, checks and acks.
    auto send=[&](uint32_t tick){
        for(auto seat:seats){auto packet=server.packet(s,seat);CHECK(!packet.empty());++packets;deltas+=server.lastWasFull(seat)?0:1;
            for(auto id:hiddenFrom(seat))CHECK(!packetHasId(packet,id));          // no hidden card in any packet, delta or full
            if(!online[seat]||(seat==P1&&tick%3==0))continue;                     // offline, or a lost latest-only packet
            uint32_t seq=0;auto view=clients.at(seat).receive(packet,&seq);CHECK(view);
            CHECK(sameView(*view,projectForSeat(s,seat)));                        // exactly its own projection
            auto allowed=visibleTo(seat);for(auto& z:view->zones)for(auto& o:z.objects)if(o.visible)CHECK(allowed.contains(o.object));
            for(auto& z:view->zones)CHECK(z.commitment.empty()==canSee(s.zones.at(z.zone),seat));
            server.acknowledge(seat,seq);}
    };
    auto both=[&](auto&& op){op(s);op(ctrl);};
    auto draw=[&](int64_t deck,int64_t hand){return [=](SecretState& st){std::vector<RevealEvent> rev;CHECK(placeObject(st,st.zoneObjects.at(deck).back(),hand,&rev,seats));CHECK(rev.size()==1);};};
    send(1);auto deck1Seen=clients.at(P2).view()->zones[0].commitment;                  // seat 2's commitment to seat 1's deck
    CHECK(clients.at(P2).view()->zones[0].zone==10&&verifyZoneReveal(deck1Seen,*deck1Opening));
    for(uint32_t t=2;t<=7;++t){both(draw(10,11));both(draw(20,21));send(t);}
    CHECK(deltas>0);
    // Seat 2 drops. The match goes on: a card moves to the board, deck 2 is reshuffled (seed from the server only).
    online[P2]=false;auto beforeDrop=*clients.at(P2).view();
    both([&](SecretState& st){CHECK(placeObject(st,st.zoneObjects.at(11).front(),30));});both([](SecretState& st){CHECK(shuffleZone(st,20,0xC3));});
    both(draw(10,11));send(8);send(9);
    CHECK(sameView(*clients.at(P2).view(),beforeDrop));                                // the offline client saw nothing new
    // Reconnect: a fresh client; the server forgets its baselines. Projection must not touch the state.
    auto hashBefore=policyHash(s);auto versionBefore=s.version;
    clients.erase(P2);clients.emplace(P2,SecretSeatReceiver(P2));server.reconnect(P2);online[P2]=true;
    auto full=server.packet(s,P2);CHECK(server.lastWasFull(P2));
    CHECK(!SecretSeatReceiver(P1).receive(full));                                      // another seat's packet is refused
    for(auto id:hiddenFrom(P2))CHECK(!packetHasId(full,id));
    uint32_t seq=0;auto snap=clients.at(P2).receive(full,&seq);CHECK(snap&&sameView(*snap,snapshotForSeat(s,P2)));server.acknowledge(P2,seq);
    CHECK(policyHash(s)==hashBefore&&s.version==versionBefore&&policyHash(s)==policyHash(ctrl)&&s.zoneObjects==ctrl.zoneObjects);
    for(auto& z:snap->zones)if(!z.commitment.empty()){auto open=revealZone(s,z.zone);CHECK(open&&verifyZoneReveal(z.commitment,*open));}
    // Same state, reconnect again: the full snapshot is byte-identical to the view the client already had.
    server.reconnect(P2);auto again=server.packet(s,P2);SecretSeatReceiver fresh(P2);auto snap2=fresh.receive(again);CHECK(snap2&&sameView(*snap2,*snap));
    for(uint32_t t=10;t<=13;++t){both(draw(20,21));send(t);}
    // The RNG input and deck order are those of the control match that never reconnected.
    CHECK(policyHash(s)==policyHash(ctrl)&&s.zoneObjects==ctrl.zoneObjects&&s.zoneEpoch==ctrl.zoneEpoch);
    both([](SecretState& st){CHECK(shuffleZone(st,10,0xD4));});CHECK(s.zoneObjects.at(10)==ctrl.zoneObjects.at(10));
    // End of match: the deck opening verifies against what seat 2 was sent; tampering fails; draws followed it.
    CHECK(verifyZoneReveal(deck1Seen,*deck1Opening));
    auto forged=*deck1Opening;std::swap(forged.objects[0],forged.objects[1]);CHECK(!verifyZoneReveal(deck1Seen,forged));
    forged=*deck1Opening;forged.salt.bytes[0]^=1;CHECK(!verifyZoneReveal(deck1Seen,forged));CHECK(!verifyZoneReveal(CommitDigest{},*deck1Opening));
    std::vector<int64_t> drawnFromDeck1;for(auto zone:{11,30})for(auto o:ctrl.zoneObjects.at(zone))if(o<kCard+100)drawnFromDeck1.push_back(o);
    auto& order=deck1Opening->objects;CHECK(drawnFromDeck1.size()==7);
    for(std::size_t i=0;i<7;++i)CHECK(std::find(order.end()-7,order.end(),drawnFromDeck1[i])!=order.end());   // the top 7 of the committed order
    CHECK(packets==13*3&&clients.at(OBS).view()->zones.size()==6);
    for(auto& z:clients.at(OBS).view()->zones)for(auto& o:z.objects)CHECK(!o.visible||z.zone==30);   // observer sees the board only
    // Malformed input is refused without crashing.
    CHECK(!SecretSeatReceiver(P1).receive(std::string("\xD5\x01\x00\x01\x00",5)));CHECK(!SecretSeatReceiver(P1).receive(""));
    // SHA-256 commit/reveal for simultaneous decisions, bound to round and seat.
    SecureCommitRound r{77,{P1,P2},{},{},100,-1};CommitSalt salt1,salt2;for(uint8_t i=0;i<32;++i){salt1.bytes[i]=uint8_t(i*7+1);salt2.bytes[i]=uint8_t(255-i);}
    auto c1=sha256Commit(77,P1,4,salt1);CHECK(c1!=sha256Commit(78,P1,4,salt1)&&c1!=sha256Commit(77,P2,4,salt1)&&c1!=sha256Commit(77,P1,5,salt1));
    CHECK(submitCommit(r,P1,CommitDigest{})==CommitResult::Rejected);CHECK(submitCommit(r,P1,c1)==CommitResult::Accepted);
    CHECK(submitReveal(r,P1,4,salt1)==CommitResult::Rejected);                          // not everyone committed yet
    CHECK(submitCommit(r,P2,c1)==CommitResult::Accepted);                               // seat 2 copies seat 1's commitment...
    CHECK(submitReveal(r,P1,4,salt1)==CommitResult::Accepted);
    CHECK(submitReveal(r,P2,4,salt1)==CommitResult::BadReveal);                         // ...but cannot open it as its own
    roundtrip(r);CHECK(!resolveRound(r,50));auto res=resolveRound(r,100);CHECK(res&&res->at(P1)==4&&res->at(P2)==-1);
    SecureCommitRound honest{78,{P1,P2},{},{},100,0};CHECK(submitCommit(honest,P1,sha256Commit(78,P1,3,salt1))==CommitResult::Accepted);
    CHECK(submitCommit(honest,P2,sha256Commit(78,P2,9,salt2))==CommitResult::Accepted);CHECK(submitReveal(honest,P2,8,salt2)==CommitResult::BadReveal);
    CHECK(submitReveal(honest,P2,9,salt2)==CommitResult::Accepted&&submitReveal(honest,P1,3,salt1)==CommitResult::Accepted);
    auto both2=resolveRound(honest,1);CHECK(both2&&both2->at(P1)==3&&both2->at(P2)==9);
    std::cout<<"secret-state transport: "<<packets<<" packets, "<<deltas<<" deltas\n";
}
inline void lipSync(){
    using namespace aiverse::lib::animation;const int rate=16000;std::vector<float> pcm;
    auto tone=[&](float seconds,float freq,float amp){for(int i=0;i<int(seconds*rate);++i)pcm.push_back(amp*std::sin(6.2831853f*freq*float(i)/rate));};
    auto noise=[&](float seconds,float amp){uint32_t x=1;for(int i=0;i<int(seconds*rate);++i){x=x*1664525u+1013904223u;pcm.push_back(amp*(float(x>>8)/float(1<<24)*2-1));}};
    tone(0.2f,0,0);tone(0.3f,180,0.5f);tone(0.04f,0,0);tone(0.3f,150,0.5f);noise(0.2f,0.3f);tone(0.2f,0,0);
    auto keys=analyseSpeech(pcm,rate);CHECK(keys.size()>4);bool open=false,closed=false,fric=false;
    for(auto& k:keys){open|=(k.viseme==LipViseme::Aa||k.viseme==LipViseme::Oh)&&k.weight>0.2f;closed|=k.viseme==LipViseme::Mbp;fric|=k.viseme==LipViseme::Fv;}
    CHECK(open&&closed&&fric);CHECK(keys.back().viseme==LipViseme::Silence);
    auto w=sampleVisemes(keys,0.05f);CHECK(w[0]>0.9f);
    auto txt=visemesFromText("Hello, my friend",1.5f);CHECK(txt.size()>5&&txt.back().time==1.5f);bool mbp=false;for(auto& k:txt)mbp|=k.viseme==LipViseme::Mbp;CHECK(mbp);
    float sum=0;for(float x:sampleVisemes(txt,0.7f))sum+=x;CHECK(std::abs(sum-1)<1e-3f);
}
inline void touchAccess(){
    namespace t=aiverse::lib::gameplay::touch;namespace a=aiverse::lib::gameplay::accessibility;
    t::Layout l;l.sticks.push_back({"move",100,500,80,0.15f,true,0,300,400,700});l.buttons.push_back({"jump",900,600,50,false});l.buttons.push_back({"crouch",800,600,40,true});
    t::TouchState s;std::vector<t::Touch> f1{{1,150,520},{2,900,600}};auto fr=t::updateTouch(l,s,f1,0.016f);
    CHECK(fr.sticks[0].active&&std::abs(fr.sticks[0].x)<0.01f&&fr.buttons[0].pressed&&fr.buttons[0].held);
    std::vector<t::Touch> f2{{1,230,520},{2,900,600}};fr=t::updateTouch(l,s,f2,0.016f);CHECK(fr.sticks[0].x>0.9f&&!fr.buttons[0].pressed&&fr.buttons[0].held);
    std::vector<t::Touch> f3{{1,230,520,false},{2,900,600,false}};fr=t::updateTouch(l,s,f3,0.016f);CHECK(fr.buttons[0].released);
    fr=t::updateTouch(l,s,{},0.016f);CHECK(!fr.sticks[0].active);
    std::vector<t::Touch> c1{{3,800,600}},c2{{3,800,600,false}};t::updateTouch(l,s,c1,0.016f);fr=t::updateTouch(l,s,c2,0.016f);fr=t::updateTouch(l,s,{},0.016f);CHECK(fr.buttons[1].held);   // toggle on
    std::vector<t::Touch> tap1{{4,600,100}},tap2{{4,600,100,false}};t::updateTouch(l,s,tap1,0.016f);fr=t::updateTouch(l,s,tap2,0.05f);CHECK(!fr.gestures.empty()&&fr.gestures[0].kind==t::GestureKind::Tap);
    std::vector<t::Touch> tap3{{5,602,101}},tap4{{5,602,101,false}};t::updateTouch(l,s,tap3,0.05f);fr=t::updateTouch(l,s,tap4,0.05f);CHECK(fr.gestures[0].kind==t::GestureKind::DoubleTap);
    std::vector<t::Touch> sw1{{6,500,100}},sw2{{6,700,110}},sw3{{6,700,110,false}};t::updateTouch(l,s,sw1,0.5f);t::updateTouch(l,s,sw2,0.05f);fr=t::updateTouch(l,s,sw3,0.05f);
    CHECK(fr.gestures[0].kind==t::GestureKind::Swipe&&fr.gestures[0].dx>150);
    std::vector<t::Touch> p1{{7,500,100},{8,600,100}},p2{{7,450,100},{8,650,100}};t::updateTouch(l,s,p1,0.05f);fr=t::updateTouch(l,s,p2,0.05f);
    bool pinch=false;for(auto& g:fr.gestures)pinch|=g.kind==t::GestureKind::Pinch&&g.scale>1.9f;CHECK(pinch);
    a::Settings st;CHECK(!a::validate(st));st.textScale=5;CHECK(a::validate(st)=="textScale");st.textScale=1;
    CHECK(a::rebind(st,"jump",0,"Space")&&a::rebind(st,"dash",0,"Space")&&a::rebind(st,"jump",1,"A"));auto cf=a::bindingConflicts(st);CHECK(cf.size()==1&&cf[0].first=="Space");
    st.reducedMotion=true;CHECK(a::shakeScale(st)==0&&a::flashScale(st)<=0.3f);
    auto red=a::compensate(a::ColorVision::Deuteranopia,{1,0,0});auto green=a::compensate(a::ColorVision::Deuteranopia,{0,1,0});
    CHECK(red[2]>0.3f&&green[2]==0&&red[1]>0);                                            // the red/green error moves into blue and green
    auto same=a::compensate(a::ColorVision::Normal,{0.2f,0.4f,0.6f});CHECK(same[0]==0.2f&&same[2]==0.6f);
}
inline void policyBatch4(){watercraft();secrets();secretTransport();lipSync();touchAccess();}
