    // Pedestrians and vehicle bodies: parked/possessed cars are not Mobile agents.
    struct VehicleBody { Entity e; Vec2 pos,axis,velocity; Real length,width; };
    std::vector<VehicleBody> vehicleBodies;
    if(driving_&&driving_->active()) w.each<Unit,Transform>([&](Entity e,const Unit&u,const Transform&t){
        if(u.hp <= Real{}||(u.flags&kUnitOffMap))return;
        for(const auto&v:driving_->rules().vehicles)if(v.type==u.type){
            Vec2 axis=normalize(u.facing.xz());if(!q16(axis.lengthSq()))axis={kOne,Real{}};
            Vec2 velocity{};if(auto*c=driving_->car(sim,e))velocity=c->controller.velocity.xz()/driving_->rules().metersPerCell;
            vehicleBodies.push_back({e,t.pos.xz(),axis,velocity,v.length/2,v.width/2});break;
        }
    });
    auto vehicleSegment=[&](const VehicleBody&v,Vec2 a,Vec2 b,Real radius){
        Vec2 side{-v.axis.y,v.axis.x},start=a-v.pos,delta=b-a;
        Real lo{},hi=kOne;
        auto slab=[&](Real at,Real step,Real bound){
            if(!q16(step))return fxAbs(at)<bound;
            Real first=(-bound-at)/step,last=(bound-at)/step;if(first>last)std::swap(first,last);
            lo=fxMax(lo,first);hi=fxMin(hi,last);return lo<hi;
        };
        return slab(start.dot(v.axis),delta.dot(v.axis),v.length+radius)&&slab(start.dot(side),delta.dot(side),v.width+radius)&&hi>Real{}&&lo<kOne;
    };
    auto vehicleDetour=[&](Entity self,Vec2 start,Vec2 goal,Real radius){
        const Real pad=radius+Real::fromRatio(8,100);
        std::vector<const VehicleBody*> near;
        for(const auto&v:vehicleBodies)if(v.e!=self&&(v.pos-start).lengthSq()<Real::fromInt(25))near.push_back(&v);
        bool blocked=false;for(auto*v:near)blocked=blocked||vehicleSegment(*v,start,goal,pad);
        if(!blocked)return goal;
        std::stable_sort(near.begin(),near.end(),[&](auto*a,auto*b){return (a->pos-start).lengthSq()<(b->pos-start).lengthSq();});
        if(near.size()>12)near.resize(12);
        std::vector<Vec2> points{start,goal};
        for(auto*v:near){Vec2 side{-v->axis.y,v->axis.x};Real l=v->length+pad+Real::fromRatio(12,100),b=v->width+pad+Real::fromRatio(12,100);
            for(int i:{-1,1})for(int j:{-1,1}){auto corner=v->pos+v->axis*(l*i)+side*(b*j);bool clear=true;
                for(auto*o:near)if(vehicleSegment(*o,corner,corner,pad)){clear=false;break;}
                if(clear)points.push_back(corner);
            }
        }
        auto visible=[&](size_t i,size_t j){for(auto*v:near){
            if((i==0||j==0)&&vehicleSegment(*v,start,start,pad))continue;
            if(vehicleSegment(*v,points[i],points[j],pad))return false;
        }return true;};
        const Real inf=Real::fromInt(1000000);std::vector<Real> cost(points.size(),inf);std::vector<int> next(points.size(),-1);std::vector<bool> done(points.size(),false);cost[1]={};
        // A small visibility graph handles rows of parked cars as a single detour.
        for(size_t n=0;n<points.size();++n){int best=-1;for(size_t i=0;i<points.size();++i)if(!done[i]&&cost[i]<inf&&(best<0||cost[i]<cost[best]))best=int(i);
            if(best<0||best==0)break;done[best]=true;
            for(size_t i=0;i<points.size();++i)if(!done[i]&&visible(i,size_t(best))){auto c=cost[best]+(points[i]-points[best]).length();if(c<cost[i]){cost[i]=c;next[i]=best;}}
        }
        return next[0]>=0?points[size_t(next[0])]:start;
    };

    CrossingWait crossingScratch;   // a game without traffic keeps no waiting state (CrossingWait is not registered)
    auto vehicleCrossingWait=[&](Entity person,Vec2 pos,Vec2 preferred,Real radius){
        const bool keep=traffic_&&traffic_->active();
        auto wait=[&]()->CrossingWait&{if(!keep){crossingScratch={};return crossingScratch;}if(!w.has<CrossingWait>(person))w.add<CrossingWait>(person);return w.get<CrossingWait>(person);};
        if(auto*cw=traffic_&&traffic_->active()?w.tryGet<CrossingWait>(person):nullptr)cw->reason=0;
        if(!q16(preferred.lengthSq()))return false;
        bool danger=false,occluded=false;
        for(const auto&v:vehicleBodies){if(v.e==person)continue;
            const auto relative=pos-v.pos;const auto reach=v.velocity.length()*Real::fromInt(3)+v.length+Real::fromInt(3);
            if(relative.lengthSq()>reach*reach)continue;
            if(v.velocity.length()>Real::fromRatio(8,100)){
                if(vehicleSegment(v,pos,pos,radius))continue; // let someone already exposed escape
                const auto horizon=fxClamp((v.width*2+radius*2)/fxMax(preferred.length(),Real::fromRatio(1,5))+Real::fromRatio(1,2),Real::fromInt(1),Real::fromInt(3));
                if(lib::sweptBoxCircle(relative,preferred-v.velocity,v.axis,v.length,v.width,radius+Real::fromRatio(1,5),horizon).hit)danger=true;
            }else if(v.length>Real::fromRatio(3,2)){
                const Vec2 side{-v.axis.y,v.axis.x};
                occluded=occluded||(fxAbs(relative.dot(v.axis))<v.length+Real::fromRatio(3,5)&&fxAbs(relative.dot(side))<v.width+Real::fromRatio(4,5)&&fxAbs(preferred.dot(side))>preferred.length()/2);
            }
        }
        if(danger){auto&cw=wait();cw.reason=1;cw.clearUntil=tick+sim.tickRate()/2;return true;}
        auto*cw=keep?w.tryGet<CrossingWait>(person):nullptr;
        if(cw&&cw->clearUntil>tick){cw->reason=1;return true;}
        if(occluded&&!(cw&&cw->peeked)){auto&n=wait();n.peeked=true;n.peekUntil=tick+sim.tickRate();cw=keep?&n:nullptr;}
        if(!occluded&&cw)cw->peeked=false;
        if(cw&&cw->peekUntil>tick){cw->reason=2;return true;}
        return false;
    };
