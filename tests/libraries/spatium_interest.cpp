// SPATIUM interest management: exact radius relevance with hysteresis.
#include "engine/spatial/InterestManagement.h"
#include <cstdlib>
#include <iostream>
#include <map>
#include <random>
#include <set>

using namespace aiverse::lib::algorithms;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM interest failure: "<<what<<"\n";std::exit(1);}}
using IM=InterestManager<2,uint32_t>;
int main(){
    std::mt19937_64 rng(8);
    IM im(64);
    std::vector<IM::Entity> ents;
    for(uint32_t i=0;i<3000;++i)ents.push_back({i,{int64_t(rng()%5000),int64_t(rng()%5000)}});
    std::vector<IM::Observer> obs;
    for(uint32_t i=0;i<3000;i+=50)obs.push_back({i,{},200,260});
    std::map<uint32_t,std::set<uint32_t>> prev;
    size_t enters=0,leaves=0;
    for(int frame=0;frame<25;++frame){
        for(auto& e:ents)for(auto& c:e.position)c+=int64_t(rng()%41)-20;
        for(auto& o:obs)o.position=ents[o.id].position;
        if(frame==12)obs.pop_back(); // an observer disconnects
        im.update(obs,ents);
        std::map<uint32_t,std::set<uint32_t>> now;
        std::vector<IM::Event> expect;
        for(const auto& o:obs){
            auto& s=now[o.id];
            for(const auto& e:ents){
                if(e.id==o.id)continue;
                const int64_t dx=e.position[0]-o.position[0],dy=e.position[1]-o.position[1],d=dx*dx+dy*dy; // |coords| < 2^20 in this scene
                const bool before=prev[o.id].count(e.id);
                if(d<=int64_t(o.enterRadius)*o.enterRadius||(before&&d<=int64_t(o.leaveRadius)*o.leaveRadius))s.insert(e.id);
            }
            check(std::vector<uint32_t>(s.begin(),s.end())==im.relevant(o.id),"relevant set equals brute force with hysteresis");
        }
        for(auto& [o,s]:now){for(auto e:s)if(!prev[o].count(e))expect.push_back({o,e,true});for(auto e:prev[o])if(!s.count(e))expect.push_back({o,e,false});}
        for(auto& [o,s]:prev)if(!now.count(o))for(auto e:s)expect.push_back({o,e,false});
        std::sort(expect.begin(),expect.end());
        check(expect.size()==im.events().size(),"event count");
        for(size_t i=0;i<expect.size();++i)check(expect[i].observer==im.events()[i].observer&&expect[i].entity==im.events()[i].entity&&expect[i].entered==im.events()[i].entered,"events");
        for(auto& e:expect)(e.entered?enters:leaves)++;
        prev=now;
    }
    check(enters>100&&leaves>100,"non-trivial churn");
    std::cout<<"SPATIUM interest management PASS ("<<enters<<" enters, "<<leaves<<" leaves)\n";
}
