// rules lastStanding (legacy royale): last-standing package wiring (insertion, phased zone, supply drops, standings, saves, snapshots).
void lastStanding() {
    auto rules=Json::parse(R"({"actor":{"tickRate":20,"mode":"lastStanding","worldLimit":2000,"roundTicks":20000,
      "mechanics":{"enabled":true,"knockdown":true},
      "lastStanding":{"bounds":{"min":[-200,-200],"max":[200,200]},
        "zone":{"radius":300,"startTick":600,"phases":[{"wait":20,"shrink":40,"radius":100,"damage":5,"interval":5},{"wait":10,"shrink":20,"radius":0,"damage":50,"interval":5}]},
        "flight":{"speed":4,"altitude":100,"margin":20,"crossRadius":0,"doorOpen":5},
        "drop":{"autoDeployHeight":30,"minDeployHeight":10},
        "supplyDrops":{"firstTick":10,"interval":100,"maxDrops":1,"fall":20,"altitude":50}}}})");
    auto map=Json::parse(R"({"players":[{"team":1,"bot":true},{"team":1,"bot":true},{"team":2,"bot":true},{"team":2,"bot":true}],
      "spawns":[[-50,0.01,-50],[-40,0.01,-50],[50,0.01,50],[40,0.01,50]],"colliders":[{"id":1,"min":[-1000,-2,-1000],"max":[1000,0,1000]}]})");
    auto bad=rules;bad.member("actor").set("mode",Json::string("deathmatch"));
    try{actor::readConfig(bad);CHECK(false);}catch(const JsonError& e){CHECK(std::string(e.what()).find("actor.lastStanding: requires")!=std::string::npos);}
    // Legacy names (mode "battleRoyale", block "royale") load to the same simulation; both block names at once fail.
    auto legacyText=rules.dump(-1);
    for(auto [from,to]:{std::pair{"\"lastStanding\":{","\"royale\":{"},std::pair{"\"mode\":\"lastStanding\"","\"mode\":\"battleRoyale\""}}){
        auto at=legacyText.find(from);CHECK(at!=std::string::npos);if(at!=std::string::npos)legacyText.replace(at,std::string(from).size(),to);}
    auto legacy=Json::parse(legacyText);
    {   // the content hash covers the rules text, so compare the run itself instead of the checksum
        auto a=simulation(rules,map),b=simulation(legacy,map);CHECK(actor::host(*b).config().mode=="lastStanding");
        for(int i=0;i<200;++i){a->step();b->step();}
        for(uint32_t slot=1;slot<=4;++slot){
            CHECK(actor::host(*a).lastStandingView(*a,slot)==actor::host(*b).lastStandingView(*b,slot));
            CHECK(character(*a,slot).pos==character(*b,slot).pos&&character(*a,slot).health==character(*b,slot).health);}
    }
    auto both=legacy;both.member("actor").set("lastStanding",rules["actor"]["lastStanding"]);
    try{actor::readConfig(both);CHECK(false);}catch(const JsonError& e){CHECK(std::string(e.what()).find("keep one of them")!=std::string::npos);}
    auto sim=simulation(rules,map),twin=simulation(rules,map);
    auto& s=state(*sim);CHECK(s.lastStanding.enabled&&s.lastStanding.divers.size()==4&&character(*sim,1).pos.y==100_fx);
    auto& module=actor::host(*sim);
    auto view=module.lastStandingView(*sim,1);CHECK(view.enabled&&view.divePhase==0&&view.alive==4&&view.teamsIn==2&&view.target.radius==300_fx);
    // snapshot round trip carries the lastStanding view
    net::authority::Snapshot snap;snap.tick=1;snap.localSlot=1;snap.characters={fpsModule(*sim).snapshot(*sim,1)};snap.lastStanding=view;
    net::authority::Snapshot back;CHECK(net::authority::decodeSnapshot(net::authority::encodeSnapshot(snap),back)&&back.lastStanding==view);
    size_t loot=lootOf(*sim).size();bool landedAny=false,crate=false;uint32_t restoreAt=40;
    for(uint32_t t=0;t<20000&&!sim->result();++t){
        sim->step();twin->step();CHECK(sim->checksum()==twin->checksum());
        for(const auto& d:s.lastStanding.divers)landedAny|=d.phase==lib::mechanics::SkydivePhase::Landed;
        if(lootOf(*sim).size()>loot)crate=true;
        for(const auto& a:fpsModule(*sim).snapshots(*sim))if(!(s.lastStanding.divers[a.slot-1].phase==lib::mechanics::SkydivePhase::Landed))CHECK(a.pos.y>=Fixed{});
        if(sim->tick()==restoreAt){
            auto bytes=sim->serialize();auto copy=simulation(rules,map);CHECK(copy->deserialize(bytes)&&copy->checksum()==sim->checksum());
            auto probe=simulation(rules,map);CHECK(probe->deserialize(bytes));
            for(int i=0;i<200;++i){probe->step();copy->step();CHECK(probe->checksum()==copy->checksum());}
        }
    }
    CHECK(landedAny&&crate&&sim->result()!=0);
    const auto& st=s.lastStanding.standings;CHECK(st.finished&&(st.winner==sim->result()||(st.winner==-1&&sim->result()==-1)));
    for(const auto& a:fpsModule(*sim).snapshots(*sim)){auto life=st.players.at(a.slot).life;CHECK((a.health<=0)==(life==lib::mechanics::LastStandingLife::Out));}
    if(st.winner>0)CHECK(st.teams.at(st.winner).placement==1);
    std::printf("lastStanding: winner %d after %u ticks\n",sim->result(),sim->tick());
}
