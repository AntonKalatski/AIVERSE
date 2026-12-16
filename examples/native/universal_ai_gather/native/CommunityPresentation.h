#pragma once
#include "CommunityInspector.h"

namespace ai_gather_demo {
// Public spectator read model for this authored, fog-free demonstration.
// Not the developer inspector: no private evidence, LLM payload or raw ECS
// traversal is exposed. Require the entire visible cast for aggregate data.
inline Json communityPresentation(g::GameCore& game,Simulation& sim,std::uint8_t viewer){
    if(viewer!=1)return Json();
    const World& w=sim.world();
    const auto& placed=g::mapPlaced(w);
    if(placed.size()<7)return Json();
    const auto base=placed[1];
    const auto* story=w.tryGetConst<CommunityStory>(base);
    const auto* evolution=w.tryGetConst<AiEvolutionComponent>(base);
    if(!story||!m::valid(story->quests)||!m::valid(story->narrative)||!communityDepot(w,base))return Json();
    std::array<Entity,3> actors{placed[2],placed[3],placed[4]};
    std::sort(actors.begin(),actors.end(),[](Entity a,Entity b){return a.packed()<b.packed();});
    const auto visible=[&](Entity e){
        const auto* tr=w.tryGetConst<Transform>(e);
        return w.alive(e)&&tr&&game.isVisible(sim,viewer,tr->pos)&&game.canSee(sim,e,viewer);
    };
    if(!visible(base))return Json();
    for(auto actor:actors)if(!visible(actor)||!aiGroupMember(w,base,actor)||
        !w.tryGetConst<GatherProgress>(actor))return Json();
    for(std::size_t i=5;i<7;++i)if(!visible(placed[i]))return Json();
    using community_inspect::num;
    using community_inspect::flag;
    using community_inspect::exact;
    auto out=Json::object();auto workers=Json::array();
    const auto tick=sim.tick();out.set("tick",num(tick));out.set("depot",exact(base.packed()));
    std::uint32_t delivered=0;
    if(const auto cfg=game.native().loadedConfiguration("ai_gather_lab")){
        const auto limit=(*cfg)["community"].getInt("deliveriesPerWorker",0);
        if(limit>0&&limit<=1000)out.set("deliveryTarget",num(limit));
    }
    const auto* org=w.tryGetConst<AiOrganizationComponent>(base);
    for(std::size_t i=0;i<actors.size();++i){
        const auto actor=actors[i];
        const auto* p=w.tryGetConst<GatherProgress>(actor);
        const auto* input=w.tryGetConst<AiPlanningInputComponent>(actor);
        const auto* orders=w.tryGetConst<g::Orders>(actor);
        auto row=Json::object();row.set("entity",exact(actor.packed()));
        row.set("definition",num(input?input->definition:0));
        row.set("delivered",num(p->delivered));row.set("accepted",num(p->accepted));
        delivered+=p->delivered;
        std::string action="Idle";
        if(orders&&!orders->queue.empty()){
            const auto& order=orders->queue.front();
            if(order.type==g::OrderType::Gather)action="Gather order";
            else if(order.type==g::OrderType::Return)action="Return order";
            else action="Other order";
        }
        row.set("action",Json::string(action));
        if(p->inFlight)row.set("node",num(p->key));
        std::string role="Member";
        if(org&&validAiOrganizationComponent(*org))for(const auto& office:org->organization.offices)
            if(office.filled&&office.occupant==actor.packed()){
                role=office.id==1?"Foreman":office.id==2?"Coordinator":"Worker";break;
            }
        row.set("role",Json::string(role));
        if(const auto* person=w.tryGetConst<AiPersonalityComponent>(actor))
            if(const auto affect=aiAffectAt(person->personality,tick)){
                auto values=Json::array();for(auto v:*affect)values.push(num(v));row.set("affect",std::move(values));
            }
        if(const auto* t=w.tryGetConst<AiEvolutionTrialComponent>(actor);t&&t->active&&validAiEvolutionTrial(*t)){
            row.set("genome",num(t->genome));row.set("generation",num(t->generation));
        }
        if(i==0&&story->narrative.inScene&&story->narrative.node==1)
            row.set("speech",Json::string("How should we review the deliveries?"));
        else if(i==0&&!story->narrative.inScene){
            for(const auto& [key,at]:story->narrative.taken){
                if(key.first!=1||at>tick||tick-at>80)continue;
                const char* text=key.second==1?"Delivery review acknowledged.":key.second==2?
                    "Node 1 has a successful delivery history.":key.second==3?
                    "Node 2 has a successful delivery history.":nullptr;
                if(text)row.set("speech",Json::string(text));
            }
        }
        workers.push(std::move(row));
    }
    out.set("workers",std::move(workers));out.set("delivered",num(delivered));
    auto contacts=Json::array();
    if(w.countExisting<society::Contact>()<=society::kMaxContacts){
        std::array<std::array<std::optional<std::uint16_t>,3>,3> trust{};
        w.eachExistingConst<society::Contact>([&](Entity id,const auto& c){
            if(!w.alive(id)||!c.enabled||!society::valid(c))return;
            for(std::size_t i=0;i<actors.size();++i)for(std::size_t j=0;j<actors.size();++j)
                if(i!=j&&c.source==actors[i]&&c.target==actors[j]&&
                   (!trust[i][j]||c.trust>*trust[i][j]))trust[i][j]=c.trust;
        });
        for(std::size_t i=0;i<actors.size();++i)for(std::size_t j=0;j<actors.size();++j)
            if(trust[i][j]){
                auto row=Json::object();row.set("from",num(i+1));row.set("to",num(j+1));
                row.set("trust",num(*trust[i][j]));contacts.push(std::move(row));
            }
    }
    out.set("contacts",std::move(contacts));
    const auto quest=story->quests.quests.find(communityQuest);
    if(quest!=story->quests.quests.end()){
        auto q=Json::object();q.set("status",num(static_cast<unsigned>(quest->second.status)));
        const auto it=quest->second.counters.find(1);q.set("count",num(it==quest->second.counters.end()?0:it->second));
        q.set("target",num(3));out.set("quest",std::move(q));
    }
    out.set("sceneActive",flag(story->narrative.inScene));
    out.set("scenesStarted",num(story->narrative.scenesStarted));
    if(evolution&&validAiEvolution(evolution->state)){
        const auto& s=evolution->state;out.set("generation",num(s.generation));
        auto genomes=Json::array();for(const auto& g:s.population){
            auto row=Json::object();row.set("id",num(g.id));row.set("samples",num(g.samples));
            row.set("target",num(s.config.trialsPerGenome));
            if(g.samples)row.set("fitness",num(g.fitnessSum/g.samples));
            genomes.push(std::move(row));
        }out.set("genomes",std::move(genomes));
    }
    // Merge recent committed events for presentation only. Stable tick sort
    // is not a claim about causal ordering between different owner journals.
    struct Timeline {std::uint32_t tick{},kind{};std::int64_t value{};};
    std::vector<Timeline> timeline;
    const auto& rows=story->quests.journal;
    for(std::size_t i=rows.size()>6?rows.size()-6:0;i<rows.size();++i)
        timeline.push_back({rows[i].tick,static_cast<std::uint32_t>(rows[i].kind),rows[i].value});
    if(const auto* events=w.tryGetConst<AiEmergentStoryComponent>(base);events&&validAiEmergentStory(*events)){
        const auto& history=events->history.events;
        for(std::size_t i=history.size()>6?history.size()-6:0;i<history.size();++i)
            if(history[i].kind==1&&history[i].object==base.packed())timeline.push_back({history[i].tick,8,0});
    }
    for(const auto& [key,at]:story->narrative.taken)
        if(key.first==1&&key.second>=1&&key.second<=3)timeline.push_back({at,9,key.second});
    std::stable_sort(timeline.begin(),timeline.end(),[](const auto& a,const auto& b){return a.tick<b.tick;});
    auto journal=Json::array();
    for(std::size_t i=timeline.size()>6?timeline.size()-6:0;i<timeline.size();++i){
        const auto& e=timeline[i];auto row=Json::object();row.set("tick",num(e.tick));
        row.set("kind",num(e.kind));row.set("value",num(e.value));journal.push(std::move(row));
    }
    out.set("journal",std::move(journal));
    return out;
}
} // namespace ai_gather_demo
