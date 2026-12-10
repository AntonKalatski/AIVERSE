// MARKUP Stage 5A: portable developer-edit authoring and history thread.
#include "engine/markup/MarkupEdits.h"
#include <array>
#include <cstdio>
#include <cstdlib>

using namespace aiverse::markup;
static void check(bool ok,const char* why) {
    if(!ok){std::fprintf(stderr,"MARKUP edits: %s\n",why);std::abort();}
}

int main() {
    EditSchema schema;
    schema.fields={{"Transform","pos","Position",FieldKind::Vec3},
                   {"Health","hp","Hit points",FieldKind::Integer},
                   {"Move","speed","Speed",FieldKind::Number}};
    schema.remove=true;schema.spawn=true;

    // Target addressing from the packed generational id (index low 32).
    check(entityTarget((std::uint64_t(3)<<32)|17u)==std::optional<std::string>("entity:17:3"),"entity target");
    check(!entityTarget(UINT32_MAX),"invalid index refused");

    // Current inspector values: preserve zero, negative and vector values;
    // absent, malformed or unrepresentable reads stay unknown.
    const std::array<double,3> currentPos{1.25,0,-4};
    const std::array<double,1> currentZero{0}, fraction{0.5}, huge{1e12}, nan{std::nan("")};
    check(checkedFieldValue(FieldKind::Vec3,currentPos)==std::optional<std::array<double,3>>(currentPos),"current vec3");
    check(checkedFieldValue(FieldKind::Integer,currentZero).has_value(),"known zero");
    check(!checkedFieldValue(FieldKind::Integer,fraction),"invalid integer read");
    check(!checkedFieldValue(FieldKind::Vec3,currentZero),"bad reader arity");
    check(!checkedFieldValue(FieldKind::Number,huge)&&!checkedFieldValue(FieldKind::Number,nan),"unrepresentable read");
    check(!schema.fields[0].current,"unknown reader by default");

    // Decimal formatting: locale independent, bounded, integer exactness.
    check(editDecimal(1.5,false)==std::optional<std::string>("1.5"),"decimal");
    check(editDecimal(-0.0,false)==std::optional<std::string>("0"),"negative zero");
    check(editDecimal(2.0,false)==std::optional<std::string>("2"),"trailing zeros");
    check(editDecimal(7,true)==std::optional<std::string>("7"),"integer");
    check(editDecimal(-7,true)==std::optional<std::string>("-7"),"negative integer");
    check(editDecimal(-2.25,false)==std::optional<std::string>("-2.25"),"negative decimal");
    check(editDecimal(1.23456,false)==std::optional<std::string>("1.2346"),"four digits, rounded");
    check(editDecimal(0.05,false)==std::optional<std::string>("0.05"),"leading fraction zero");
    check(editDecimal(-0.00001,false)==std::optional<std::string>("0"),"rounds to zero without sign");
    check(editDecimal(1.0e9,false)==std::optional<std::string>("1000000000"),"largest magnitude");
    check(!editDecimal(7.5,true),"fractional integer refused");
    check(!editDecimal(1e12,false)&&!editDecimal(std::nan(""),false),"range/NaN refused");

    ObjectEditBuilder edit(schema,*entityTarget((std::uint64_t(3)<<32)|17u));
    const std::array<double,3> pos{1.25,0,-4};
    check(edit.set("Transform","pos",pos),"vec3 set");
    const std::array<double,1> hp{40};
    check(edit.set("Health","hp",hp),"integer set");
    const std::array<double,1> half{.5};
    check(!edit.set("Health","hp",half),"integer field refuses fraction");
    check(!edit.set("Unknown","x",half),"unknown field refused");
    check(!edit.set("Transform","pos",hp),"arity refused");
    check(!edit.set("Bad\"name","pos",pos),"name charset");
    const std::array<double,3> point{0,0,0};
    check(!edit.spawn("worker",1,point),"spawn needs world target");
    check(edit.payload()==std::optional<std::string>(
        "{\"ops\":[{\"op\":\"set\",\"component\":\"Transform\",\"field\":\"pos\",\"value\":[1.25,0,-4]},"
        "{\"op\":\"set\",\"component\":\"Health\",\"field\":\"hp\",\"value\":40}]}"),"exact ObjectPatch payload");
    check(edit.remove()&&!edit.set("Move","speed",half)&&!edit.remove(),"nothing after remove");

    ObjectEditBuilder world(schema,"world");
    check(!world.set("Move","speed",half)&&!world.remove(),"world target is spawn only");
    const std::array<double,3> at{2,0,3.5};
    check(world.spawn("worker",1,at),"spawn");
    check(world.payload()==std::optional<std::string>(
        "{\"ops\":[{\"op\":\"spawn\",\"type\":\"worker\",\"owner\":1,\"point\":[2,0,3.5]}]}"),"spawn payload");
    ObjectEditBuilder empty(schema,"world");
    check(!empty.payload(),"empty proposal refused");
    ObjectEditBuilder many(schema,"entity:1:1");
    for(int i=0;i<16;++i)check(many.set("Move","speed",half),"bounded ops");
    check(!many.set("Move","speed",half),"op cap");
    EditSchema locked=schema;locked.remove=false;locked.spawn=false;
    ObjectEditBuilder noRemove(locked,"entity:1:1"),noSpawn(locked,"world");
    check(!noRemove.remove()&&!noSpawn.spawn("worker",1,at),"owner capability respected");

    // History: transitions, carry-over, logic states and Lua persistence.
    EditHistory h;
    HistoryEntry object;object.id="00000000000000000000000000000001";object.author=EditAuthor::Developer;
    object.domain=EditDomain::Object;object.target="entity:17:3";object.tick=120;
    check(h.add(object)&&!h.add(object),"unique ids");
    check(!h.carry(object.id,CarryOver::ProjectPatch),"no carry before accept");
    check(!h.outcome(object.id,EditOutcome::Accepted),"accept requires preview");
    check(h.outcome(object.id,EditOutcome::Previewing)&&h.outcome(object.id,EditOutcome::Accepted),"preview/accept");
    check(!h.outcome(object.id,EditOutcome::RolledBack),"terminal");
    check(!h.carry(object.id,CarryOver::CppBuiltTested),"C++ stage only for logic");
    check(h.carry(object.id,CarryOver::ProjectPatch)&&!h.carry(object.id,CarryOver::ProjectPatch),"forward only");
    check(!h.carry(object.id,CarryOver::InBuild),"build id required");
    check(h.carry(object.id,CarryOver::InBuild,"3.3.0-dev+abc"),"in build");
    check(historyLine(*h.find(object.id))=="developer entity:17:3: accepted, applied to project / in build 3.3.0-dev+abc","line");

    HistoryEntry lua;lua.id="00000000000000000000000000000002";lua.domain=EditDomain::Logic;lua.language="lua";
    lua.target="script:ai";
    HistoryEntry direct;direct.id="direct";direct.domain=EditDomain::Logic;
    check(h.add(direct),"desktop logic without choices");
    check(!h.choose(direct.id,LogicOption::RebuildSameTick),"no unoffered choice");
    lua.options=std::uint8_t(LogicOption::LuaPreviewNow)|std::uint8_t(LogicOption::RebuildSameTick);
    check(h.add(lua)&&!h.find(lua.id)->persist,"gameplay Lua never persisted");
    check(h.choose(lua.id,LogicOption::LuaPreviewNow)&&!h.choose(lua.id,LogicOption::RebuildSameTick),"one choice");
    check(h.outcome(lua.id,EditOutcome::Previewing)&&h.outcome(lua.id,EditOutcome::Accepted),"lua accept");
    check(!h.carry(lua.id,CarryOver::ProjectPatch),"no carry for preview-only Lua");
    check(!h.parity(lua.id,{}),"parity only after rebuild option");

    HistoryEntry cpp;cpp.id="00000000000000000000000000000003";cpp.domain=EditDomain::Logic;cpp.language="cpp";
    cpp.target="module:gameplay";cpp.options=std::uint8_t(LogicOption::RebuildSameTick);
    check(h.add(cpp)&&h.find(cpp.id)->persist,"C++ logic persists");
    check(!h.choose(cpp.id,LogicOption::LuaPreviewNow),"option not offered");
    check(h.choose(cpp.id,LogicOption::RebuildSameTick),"rebuild option");
    check(!h.logic(cpp.id,LogicApply::AppliedLive),"live needs module version");
    check(h.logic(cpp.id,LogicApply::AppliedLive,4),"applied live");
    check(h.parity(cpp.id,{"tick 120: entity 17 hp 40 vs 41"}),"parity differences");
    check(h.outcome(cpp.id,EditOutcome::Previewing)&&h.outcome(cpp.id,EditOutcome::Accepted),"accept");
    check(h.carry(cpp.id,CarryOver::ProjectPatch)&&!h.carry(cpp.id,CarryOver::InBuild,"b1"),"build needs C++ test");
    check(h.carry(cpp.id,CarryOver::CppBuiltTested)&&h.carry(cpp.id,CarryOver::InBuild,"b1"),"logic carry-over");
    const auto line=historyLine(*h.find(cpp.id));
    check(line.find("applied live (module v4)")!=std::string::npos&&
          line.find("Lua/C++ parity: 1 difference(s)")!=std::string::npos&&
          line.find("C++ takes effect in the next build")!=std::string::npos,"logic line");

    HistoryEntry relaunch;relaunch.id="relaunch";relaunch.domain=EditDomain::Logic;
    relaunch.options=std::uint8_t(LogicOption::RebuildSameTick);
    check(h.add(relaunch)&&!h.outcome(relaunch.id,EditOutcome::RelaunchRequested),"relaunch needs explicit choice");
    check(h.choose(relaunch.id,LogicOption::RebuildSameTick)&&h.outcome(relaunch.id,EditOutcome::RelaunchRequested),"record relaunch request");
    check(!h.outcome(relaunch.id,EditOutcome::Accepted)&&historyLine(*h.find(relaunch.id)).find("relaunch requested")!=std::string::npos,"request is not acceptance");

    HistoryEntry ui;ui.id="00000000000000000000000000000004";ui.domain=EditDomain::UiScript;ui.language="lua";
    ui.target="ui:hud";
    check(h.add(ui)&&h.find(ui.id)->persist,"UI Lua may persist");
    std::puts("markup_edits: all checks passed");
    return 0;
}
