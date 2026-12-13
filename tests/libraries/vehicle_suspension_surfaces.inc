// V1 acceptance (vehicle-controllers): per-wheel spring/damper suspension, surfaces passed by the host, brake / skid /
// suspension telemetry, fixed-timestep stability (30 / 60 / 120 Hz and a stiff setup at 20 Hz), save-replay and
// rollback re-simulation, the shared car-pair collision rule and the JSON readers. Included by
// vehicles_sports_tests.cpp (same CHECK / roundtrip helpers).

VehicleControllerDef suspendedCar(Fixed antiRoll=Fixed::fromInt(8000)){
    VehicleControllerDef d;auto& s=d.wheeled.suspension;s.stiffness=Fixed::fromInt(40000);s.damping=Fixed::fromInt(4000);s.antiRoll=antiRoll;return d;
}
Fixed totalLoad(const VehicleTelemetry& t){Fixed s{};for(uint32_t i=0;i<t.wheelCount;++i)s+=t.wheels[i].load;return s;}
Fixed frontLoad(const VehicleTelemetry& t){return t.wheels[0].load+t.wheels[1].load;}   // default wheels: 0,1 front (left, right), 2,3 rear
Fixed rearLoad(const VehicleTelemetry& t){return t.wheels[2].load+t.wheels[3].load;}
Fixed leftLoad(const VehicleTelemetry& t){return t.wheels[0].load+t.wheels[2].load;}
Fixed rightLoad(const VehicleTelemetry& t){return t.wheels[1].load+t.wheels[3].load;}
uint64_t telemetryHash(const VehicleTelemetry& t){return vehicleHash(t);}

void suspensionAtRest(){
    auto def=suspendedCar();auto s=makeVehicleState(def,{},0_fx);
    const auto sag=vehicleStaticSag(def.wheeled);CHECK(sag>Fixed::fromRatio(7,100)&&sag<Fixed::fromRatio(8,100));   // 1200*9.81/4/40000 = 0.0736 m
    CHECK(vehicleBody(s).heave==sag);
    VehicleInput park;park.handbrake=true;VehicleTelemetry last;
    for(uint32_t t=0;t<120;++t){auto r=stepVehicle(def,s,t,dt,park,{});CHECK(r);last=r->telemetry;}
    auto b=vehicleBody(s);
    CHECK(fxAbs(b.heave-sag)<Fixed::fromRatio(2,1000)&&fxAbs(b.pitch)<Fixed::fromRatio(1,1000)&&fxAbs(b.roll)<Fixed::fromRatio(1,1000));
    CHECK(b.heaveRate==Fixed{}&&b.pitchRate==Fixed{}&&b.rollRate==Fixed{});            // settled: a parked car can sleep
    const auto weight=def.wheeled.mass*def.wheeled.gravity;
    CHECK(last.suspended&&last.wheelCount==4&&fxAbs(totalLoad(last)-weight)<weight/50);  // the springs carry the car
    for(uint32_t i=0;i<4;++i)CHECK(last.wheels[i].grounded&&fxAbs(last.wheels[i].compression-sag)<Fixed::fromRatio(5,1000));
    roundtrip(s);
    // Without suspension nothing changes: the body slots stay zero and the telemetry reports no compression.
    VehicleControllerDef plain;auto p=makeVehicleState(plain,{},0_fx);
    for(uint32_t t=0;t<60;++t){auto r=stepVehicle(plain,p,t,dt,{1_fx},{});CHECK(r&&!r->telemetry.suspended&&r->telemetry.wheels[0].compression==Fixed{});}
    CHECK(vehicleBody(p)==VehicleBodyMotion{});
}

void suspensionDynamics(){
    auto def=suspendedCar();auto s=makeVehicleState(def,{},0_fx);uint32_t t=0;
    // Full throttle: the body squats (nose up) and the rear wheels carry more.
    Fixed maxSquat{};bool rearHeavier=false;
    for(;t<180;++t){auto r=stepVehicle(def,s,t,dt,{1_fx},{});CHECK(r);maxSquat=fxMax(maxSquat,vehicleBody(s).pitch);if(t==20)rearHeavier=rearLoad(r->telemetry)>frontLoad(r->telemetry);}
    CHECK(maxSquat>Fixed{}&&rearHeavier&&vehicleForwardSpeed(s)>Fixed::fromInt(15));
    // Hard braking: nose dive, the front wheels carry more, brake telemetry.
    Fixed maxDive{};bool frontHeavier=false,braking=false;
    for(int i=0;i<40;++i,++t){auto r=stepVehicle(def,s,t,dt,{Fixed{},1_fx},{});CHECK(r);maxDive=fxMin(maxDive,vehicleBody(s).pitch);
        if(i==15)frontHeavier=frontLoad(r->telemetry)>rearLoad(r->telemetry)+Fixed::fromInt(1000);
        braking=braking||(r->telemetry.braking&&r->telemetry.brakeForce>Fixed{}&&r->telemetry.wheels[0].braking);}
    CHECK(maxDive<-Fixed::fromRatio(1,1000)&&frontHeavier&&braking);
    // The same stop on ice locks the wheels: a skid in the telemetry.
    auto ice=makeVehicleState(def,{},0_fx);VehicleContacts slick;slick.grip=Fixed::fromRatio(12,100);bool skid=false;
    for(uint32_t u=0;u<180;++u)CHECK(stepVehicle(def,ice,u,dt,{1_fx},{}));
    for(uint32_t u=180;u<220;++u){auto r=stepVehicle(def,ice,u,dt,{Fixed{},1_fx},slick);CHECK(r);skid=skid||(r->telemetry.skidding&&r->telemetry.wheels[0].locked);}
    CHECK(skid);
    // Cornering right: the body rolls to the left (negative roll), the left (outer) wheels carry more; the anti-roll
    // bar reduces the roll.
    auto corner=[&](Fixed antiRoll,Fixed& roll,bool& outerHeavier){
        auto d=suspendedCar(antiRoll);auto c=makeVehicleState(d,{},0_fx);roll={};outerHeavier=false;
        for(uint32_t u=0;u<150;++u)CHECK(stepVehicle(d,c,u,dt,{Fixed::fromRatio(6,10)},{}));
        for(uint32_t u=150;u<240;++u){VehicleInput in{Fixed::fromRatio(4,10)};in.steer=Fixed::fromRatio(5,10);auto r=stepVehicle(d,c,u,dt,in,{});CHECK(r);
            roll=fxMin(roll,vehicleBody(c).roll);if(u==220)outerHeavier=leftLoad(r->telemetry)>rightLoad(r->telemetry);}
    };
    Fixed soft,stiff;bool outerSoft=false,outerStiff=false;corner({},soft,outerSoft);corner(Fixed::fromInt(30000),stiff,outerStiff);
    CHECK(soft<Fixed{}&&stiff<Fixed{}&&outerSoft&&outerStiff&&fxAbs(stiff)<fxAbs(soft));
    // A kerb under the front-right wheel compresses it and loads it more than its mirror; that corner lifts the body
    // (nose up, right side up = negative roll).
    auto k=makeVehicleState(def,{},0_fx);VehicleContacts kerb;kerb.wheels.assign(4,VehicleWheelContact{});kerb.wheels[1].height=Fixed::fromRatio(8,100);
    VehicleTelemetry kt;VehicleInput park;park.handbrake=true;
    for(uint32_t u=0;u<90;++u){auto r=stepVehicle(def,k,u,dt,park,kerb);CHECK(r);kt=r->telemetry;}
    CHECK(kt.wheels[1].compression>kt.wheels[0].compression+Fixed::fromRatio(2,100)&&kt.wheels[1].load>kt.wheels[0].load&&vehicleBody(k).roll<Fixed{}&&vehicleBody(k).pitch>Fixed{});
    // Airborne: the springs extend toward full droop; the landing speed compresses them past the static sag, the bump
    // stop holds the travel, then the body settles again.
    auto air=makeVehicleState(def,{Fixed{},Fixed::fromRatio(3,2),Fixed{}},0_fx);air.grounded=false;VehicleContacts none;none.grounded=false;
    for(uint32_t u=0;u<30;++u)CHECK(stepVehicle(def,air,u,dt,{},none));
    CHECK(vehicleBody(air).heave<vehicleStaticSag(def.wheeled)/2&&!air.grounded);
    Fixed peak{};uint32_t u=30;
    for(;air.position.y>Fixed{}&&u<200;++u)CHECK(stepVehicle(def,air,u,dt,{},none));
    bool landed=false;
    for(int i=0;i<180;++i,++u){auto r=stepVehicle(def,air,u,dt,park,{});CHECK(r);landed=landed||countEvent(r->events,VehicleEventKind::Landed);peak=fxMax(peak,vehicleBody(air).heave);}
    CHECK(landed&&peak>vehicleStaticSag(def.wheeled)+Fixed::fromRatio(2,100)&&peak<def.wheeled.suspension.travel*2);
    CHECK(fxAbs(vehicleBody(air).heave-vehicleStaticSag(def.wheeled))<Fixed::fromRatio(5,1000));
}

void hostSurfaces(){
    auto table=defaultVehicleSurfaces();CHECK(valid(table)&&vehicleSurfaceId(table,"ice")==10&&vehicleSurfaceId(table,"lava")==-1);
    std::vector<VehicleSurfaceZone> zones{{-1000_fx,-1000_fx,1000_fx,1000_fx,vehicleSurfaceId(table,"gravel")},{-1000_fx,200_fx,1000_fx,1000_fx,vehicleSurfaceId(table,"ice")}};
    CHECK(vehicleSurfaceAt(zones,0_fx,0_fx)==4&&vehicleSurfaceAt(zones,0_fx,300_fx)==10&&vehicleSurfaceAt(zones,0_fx,-2000_fx,1)==1);   // later zones win
    // Same three seconds of throttle on asphalt, gravel (rolling resistance) and ice (grip): the host's surfaces decide.
    auto run=[&](int64_t surface,std::vector<int64_t>* seen){
        VehicleControllerDef d;auto s=makeVehicleState(d,{},0_fx);std::vector<VehicleSurfaceZone> z{{-1000_fx,-1000_fx,1000_fx,1000_fx,surface}};
        for(uint32_t t=0;t<180;++t){VehicleContacts k;vehicleWheelSurfaces(d,s,table,z,k);CHECK(k.wheels.size()==4);auto r=stepVehicle(d,s,t,dt,{1_fx},k);CHECK(r);
            if(seen&&t==10)for(uint32_t w=0;w<4;++w)seen->push_back(r->telemetry.wheels[w].surface);}
        return vehicleForwardSpeed(s);
    };
    std::vector<int64_t> seen;auto asphalt=run(1,&seen),gravel=run(4,nullptr),ice=run(10,nullptr);
    CHECK(asphalt>gravel+1_fx&&gravel>ice&&seen==std::vector<int64_t>(4,1));
    // Wheels on different surfaces: left side on ice, right on asphalt -> the car yaws toward the gripping side.
    VehicleControllerDef d;auto s=makeVehicleState(d,{},0_fx);std::vector<VehicleSurfaceZone> split{{-1000_fx,-1000_fx,0_fx,1000_fx,10},{0_fx,-1000_fx,1000_fx,1000_fx,1}};
    for(uint32_t t=0;t<120;++t){VehicleContacts k;vehicleWheelSurfaces(d,s,table,split,k);CHECK(k.wheels[0].surface==10&&k.wheels[1].surface==1);CHECK(stepVehicle(d,s,t,dt,{1_fx},k));}
    CHECK(s.yaw!=Fixed{});
    // Neutral surfaces keep the legacy result bit for bit (default contacts vs per-wheel grip 1 / rolling 1).
    VehicleControllerDef plain;auto a=makeVehicleState(plain,{},0_fx),b=a;VehicleContacts neutral;neutral.wheels.assign(4,VehicleWheelContact{});
    for(uint32_t t=0;t<300;++t){VehicleInput in{t<150?1_fx:Fixed{},t>=200?1_fx:Fixed{}};in.steer=t>=100&&t<180?Fixed::fromRatio(3,10):Fixed{};
        CHECK(stepVehicle(plain,a,t,dt,in,{})&&stepVehicle(plain,b,t,dt,in,neutral));}
    CHECK(save(a)==save(b));
    // No zones and fallback 0: the contacts stay the legacy whole-car contact.
    VehicleContacts untouched;vehicleWheelSurfaces(plain,a,table,{},untouched);CHECK(untouched.wheels.empty());
    // Invalid host reports are refused without touching the state.
    VehicleContacts bad;bad.wheels.assign(4,VehicleWheelContact{});bad.wheels[2].rolling=Fixed::fromInt(17);auto before=save(a);CHECK(!stepVehicle(plain,a,1000,dt,{},bad)&&save(a)==before);
    bad.wheels[2].rolling=1_fx;bad.wheels[2].height=Fixed::fromInt(11);CHECK(!stepVehicle(plain,a,1000,dt,{},bad)&&save(a)==before);
}

// One manoeuvre (accelerate, brake while steering, coast) at a tick rate; returns the final state.
VehicleState manoeuvre(const VehicleControllerDef& d,int hz){
    auto s=makeVehicleState(d,{},0_fx);const auto step=Fixed::fromRatio(1,hz);
    for(int t=0;t<hz*4;++t){
        VehicleInput in;if(t<hz*2)in.throttle=1_fx;else if(t<hz*3){in.brake=Fixed::fromRatio(5,10);in.steer=Fixed::fromRatio(3,10);}
        CHECK(stepVehicle(d,s,uint32_t(t),step,in,{}));
    }
    return s;
}
void fixedTimestep(){
    auto def=suspendedCar();auto a=manoeuvre(def,30),b=manoeuvre(def,60),c=manoeuvre(def,120);
    auto near=[](Fixed x,Fixed y,Fixed tol){return fxAbs(x-y)<=tol;};
    for(const auto* s:{&a,&c}){
        CHECK(near(s->position.x,b.position.x,Fixed::fromInt(2))&&near(s->position.z,b.position.z,Fixed::fromInt(2)));
        CHECK(near(vehicleForwardSpeed(*s),vehicleForwardSpeed(b),1_fx));
        auto x=vehicleBody(*s),y=vehicleBody(b);   // coasting at the end: the body agrees within millimetres / a tenth of a degree
        CHECK(near(x.heave,y.heave,Fixed::fromRatio(5,1000))&&near(x.pitch,y.pitch,Fixed::fromRatio(5,10000))&&near(x.roll,y.roll,Fixed::fromRatio(5,10000)));
    }
    // A very stiff setup at a coarse 20 Hz tick stays bounded (sub-steps) and settles at its sag.
    VehicleControllerDef hard;hard.wheeled.suspension={Fixed::fromInt(400000),Fixed::fromInt(20000),Fixed::fromRatio(1,10),Fixed::fromInt(10),Fixed::fromInt(50000)};
    auto s=makeVehicleState(hard,{},0_fx);auto b0=vehicleBody(s);b0.heave+=Fixed::fromRatio(5,100);b0.pitch=Fixed::fromRatio(1,100);setVehicleBody(s,b0);
    VehicleInput park;park.handbrake=true;
    for(uint32_t t=0;t<60;++t){CHECK(stepVehicle(hard,s,t,Fixed::fromRatio(1,20),park,{}));CHECK(fxAbs(vehicleBody(s).heave)<1_fx);}
    CHECK(fxAbs(vehicleBody(s).heave-vehicleStaticSag(hard.wheeled))<Fixed::fromRatio(2,1000)&&fxAbs(vehicleBody(s).pitch)<Fixed::fromRatio(1,1000));
}

// Network model: the authoritative VehicleState record replays bit for bit from a saved snapshot, and a client that
// predicted with a wrong input rolls back to the snapshot and re-simulates into the server's state.
void replayAndRollback(){
    auto def=suspendedCar();auto table=defaultVehicleSurfaces();std::vector<VehicleSurfaceZone> zones{{-1000_fx,40_fx,1000_fx,1000_fx,4}};
    auto input=[](uint32_t t){VehicleInput in;in.throttle=t%90<60?1_fx:Fixed{};in.brake=t%90>=75?Fixed::fromRatio(7,10):Fixed{};in.steer=Fixed::fromRatio(int64_t(t%50)-25,50);in.handbrake=t%200>=190;return in;};
    auto contacts=[&](const VehicleState& s,uint32_t t){VehicleContacts k;vehicleWheelSurfaces(def,s,table,zones,k);if(t%60==30)k.wheels[t%4].height=Fixed::fromRatio(4,100);return k;};
    auto server=makeVehicleState(def,{},0_fx);std::string snapshot,at170;std::vector<uint64_t> telemetry;
    for(uint32_t t=0;t<400;++t){if(t==150)snapshot=save(server);if(t==170)at170=save(server);auto r=stepVehicle(def,server,t,dt,input(t),contacts(server,t));CHECK(r);if(t>=150)telemetry.push_back(telemetryHash(r->telemetry));}
    VehicleState replay;CHECK(load(snapshot,replay));
    for(uint32_t t=150;t<400;++t){auto r=stepVehicle(def,replay,t,dt,input(t),contacts(replay,t));CHECK(r&&telemetryHash(r->telemetry)==telemetry[t-150]);}
    CHECK(save(replay)==save(server)&&vehicleHash(replay)==vehicleHash(server));
    // Prediction: ticks 150..169 ran with the wrong steering; the corrected inputs arrive, roll back and re-simulate.
    VehicleState client;CHECK(load(snapshot,client));
    for(uint32_t t=150;t<170;++t){auto wrong=input(t);wrong.steer=-wrong.steer;CHECK(stepVehicle(def,client,t,dt,wrong,contacts(client,t)));}
    CHECK(save(client)!=at170);
    CHECK(load(snapshot,client));
    for(uint32_t t=150;t<400;++t)CHECK(stepVehicle(def,client,t,dt,input(t),contacts(client,t)));
    CHECK(save(client)==save(server));
}

void carPairs(){
    VehicleControllerDef def;auto a=makeVehicleState(def,{},0_fx),b=makeVehicleState(def,{Fixed{},Fixed{},3_fx},0_fx);
    a.velocity={Fixed{},Fixed{},10_fx};b.velocity={Fixed{},Fixed{},-10_fx};const Vec3 n{Fixed{},Fixed{},-1_fx};   // from b to a
    auto j=vehicleResolvePair(a,b,n,Fixed{});CHECK(j==10_fx&&a.velocity.z==Fixed{}&&b.velocity.z==Fixed{});   // equal masses, plastic: both stop
    CHECK(vehicleResolvePair(a,b,n,Fixed{})==Fixed{});                                                        // not closing: nothing
    a.velocity={Fixed{},Fixed{},10_fx};b.velocity={};
    j=vehicleResolvePair(a,b,n,1_fx,1000_fx,3000_fx);CHECK(j==15_fx&&a.velocity.z==-5_fx&&b.velocity.z==5_fx);  // elastic, heavy target
    auto momentum=a.velocity.z*1000_fx+b.velocity.z*3000_fx;CHECK(momentum==10000_fx);
}

void suspensionSurfaceData(const std::string& root){
    (void)root;
    auto j=Json::parse(R"({"vehicles":[{"id":1,"kind":"wheeled","wheeled":{"suspension":{"stiffness":40000,"dampingMilli":4000000,"travelMilli":180,"antiRoll":8000}}}],
        "surfaces":{"ice":{"gripMilli":90},"rumble":{"gripMilli":900,"rollingMilli":2000}}})");
    auto defs=readVehicleDefinitions(j);const auto& sp=defs.vehicles.at(1).controller.wheeled.suspension;
    CHECK(sp.stiffness==40000_fx&&sp.damping==4000_fx&&sp.travel==Fixed::fromRatio(18,100)&&sp.antiRoll==8000_fx&&sp.enabled());
    CHECK(vehicleSurface(defs.surfaces,10)->grip==Fixed::fromRatio(9,100)&&vehicleSurfaceId(defs.surfaces,"rumble")==11&&vehicleSurface(defs.surfaces,11)->rolling==2_fx);
    auto zones=readVehicleSurfaceZones(Json::parse(R"([{"surface":"rumble","min":[-2,0.5],"max":[2,40]}])"),defs.surfaces,"map surfaces");
    CHECK(zones.size()==1&&zones[0].surface==11&&zones[0].minZ==Fixed::fromRatio(1,2));
    // Suspension changes the definition hash; a definition without it keeps the earlier encoding (not part of the hash).
    VehicleDefinition plain;plain.id=1;auto sprung=plain;sprung.controller.wheeled.suspension.stiffness=40000_fx;
    auto off=plain;off.controller.wheeled.suspension.damping=1_fx;   // damping without stiffness: suspension stays off
    CHECK(vehicleDefinitionHash(plain)!=vehicleDefinitionHash(sprung)&&vehicleDefinitionHash(plain)==vehicleDefinitionHash(off));
    throwsWith([]{readVehicleDefinitions(Json::parse(R"({"vehicles":[{"id":1,"kind":"wheeled","wheeled":{"suspension":{"dampingMilli":1}}}]})"));},"vehicles.vehicles[0].wheeled.suspension.stiffness: required");
    throwsWith([]{readVehicleDefinitions(Json::parse(R"({"vehicles":[{"id":1,"kind":"wheeled","wheeled":{"suspension":{"stiffness":1,"springs":2}}}]})"));},"suspension: unknown key 'springs'");
    throwsWith([]{readVehicleDefinitions(Json::parse(R"({"surfaces":{"ice":{"gripMilli":5000}}})"));},"vehicles.surfaces.ice.gripMilli: must be in 0..4000");
    throwsWith([&]{readVehicleSurfaceZones(Json::parse(R"([{"surface":"lava","min":[0,0],"max":[1,1]}])"),defs.surfaces,"map surfaces");},"map surfaces[0].surface: unknown surface 'lava'");
    throwsWith([&]{readVehicleSurfaceZones(Json::parse(R"([{"surface":"ice","min":[0,0],"max":[-1,1]}])"),defs.surfaces,"map surfaces");},"map surfaces[0].max: must not be below min");
}

void suspensionAndSurfaces(const std::string& root){
    suspensionAtRest();suspensionDynamics();hostSurfaces();fixedTimestep();replayAndRollback();carPairs();suspensionSurfaceData(root);
}
