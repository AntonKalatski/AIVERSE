#include "apps/studio-native/StudioSession.h"
#include "engine/render/RenderLightingSettings.h"
#include "apps/editor/EditorSceneNodes.h"
#include "apps/studio-native/StudioDocumentIds.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace aiverse;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(int argc,char** argv) {
    check(argc==2,"external fixture directory required");
    const std::filesystem::path root=argv[1];
    for(const char* genre:{"game","actor"}) {
        const auto dir=root/"templates"/genre;
        std::filesystem::create_directories(dir/"maps");
        std::ofstream(dir/"game.json")<<"{\"name\":\"Lighting fixture\",\"module\":\""<<genre<<"\",\"maps\":[{\"file\":\"maps/map.json\"}]}";
        std::ofstream(dir/"rules.json")<<R"({"actor":{},"types":{"unit":{"health":{"max":100}}}})";
        std::ofstream(dir/"maps"/"map.json")<<(std::string(genre)=="actor"?R"({"name":"Fixture","colliders":[],"spawns":[[0,1,0]],"players":[{"name":"P1","team":1}]})":R"({"name":"Fixture","size":[8,8]})");
        studio::StudioSession session(root.string(),dir.string());
        auto call=[&](const char* method,Json params=Json::object()){
            Json req=Json::object();req.set("id",Json::number(int64_t(1)));req.set("method",Json::string(method));req.set("params",params);
            return session.dispatch(req);
        };
        auto get=[&](){auto r=call("studio.renderLighting");check(!r.has("error"),"get rejected");return r["result"];};
        const auto before=get();check(before.getStr("indirect")=="off","legacy default");
        check(before["hybridAo"].getStr("mode")=="off"&&!before["hybridAo"].getBool("certified"),"hybrid AO legacy default");
        const auto changed=call("studio.renderLightingSet",Json::parse(R"({"patch":{"indirect":"auto","direct":"luma","probes":6,"hybridAo":{"mode":"software","certified":true,"alpha":"cutout","samples":4}}})"));
        if(changed.has("error"))throw std::runtime_error(changed.dump());
        const auto after=get();check(after.getStr("direct")=="luma","set missing");
        check(after["hybridAo"].getStr("mode")=="software"&&after["hybridAo"].getBool("certified")&&after["hybridAo"].getInt("samples")==4,"hybrid AO settings normalized");
        check(before["localShadows"].getStr("mode")=="rayTraced"&&!before["localShadows"].getBool("certified"),"local shadows legacy default");
        check(!call("studio.renderLightingSet",Json::parse(R"({"patch":{"localShadows":{"mode":"hybrid","certified":true,"diagnostics":true,"faceBudget":12,"pageJobs":8}}})")).has("error"),"local shadow settings");
        auto hybrid=get();
        check(hybrid["localShadows"].getStr("mode")=="hybrid"&&hybrid["localShadows"].getBool("certified")&&hybrid["localShadows"].getInt("faceBudget")==12&&hybrid["localShadows"].getBool("diagnostics"),"local shadow normalized");
        check(!call("studio.renderLightingSet",Json::parse(R"({"patch":{"localShadows":{"certified":false}}})")).has("error"),"local certificate revoke");
        check(!call("studio.renderLightingSet",Json::parse(R"({"patch":{"localShadows":{"pageJobs":4}}})")).has("error")&&!get()["localShadows"].getBool("certified")&&get()["localShadows"].getInt("faceBudget")==12,"partial local patch preserves revocation and budget");
        check(!call("studio.undo").has("error")&&!get()["localShadows"].getBool("certified"),"undo page budget");
        check(!call("studio.undo").has("error")&&get()==hybrid,"undo revoke");
        check(!call("studio.undo").has("error")&&get()==after,"undo local settings");
        for(const char* patch:{R"({"patch":{"localShadows":{"mode":"bad"}}})",R"({"patch":{"localShadows":{"certified":1}}})",R"({"patch":{"localShadows":{"faceBudget":17}}})",R"({"patch":{"localShadows":{"pageJobs":33}}})"}){
            check(call("studio.renderLightingSet",Json::parse(patch)).has("error")&&get()==after,"invalid local shadow patch");
        }
        const auto revision=session.workspace().map.revision;
        for(const char* patch:{R"({"patch":{"probes":3}})",R"({"patch":{"indirect":"bad"}})",R"({"patch":{"unknown":1}})",R"({"patch":{"samples":8.5}})",R"({"patch":{"version":2}})",R"({"patch":{"hybridAo":{"certified":1}}})",R"({"patch":{"hybridAo":{"mode":"native"}}})",R"({"patch":{"hybridAo":{"samples":0}}})",R"({"patch":{"hybridAo":{"radius":1,"bias":1}}})"}) {
            check(call("studio.renderLightingSet",Json::parse(patch)).has("error"),"invalid patch accepted");
            check(get()==after && session.workspace().map.revision==revision,"invalid mutation");
        }
        check(!call("studio.undo").has("error") && get()==before,"undo");
        check(!call("studio.redo").has("error") && get()==after,"redo");
        const auto saved=call("studio.save");if(saved.has("error"))throw std::runtime_error(saved.dump());
        studio::StudioSession reopened(root.string(),dir.string());
        Json req=Json::parse(R"({"id":1,"method":"studio.renderLighting","params":{}})");
        check(reopened.dispatch(req)["result"]==after,"reopen");
        check(Json::parseFile((dir/"maps"/"map.json").string())["renderLighting"]==after,"disk serialization");
        // Editing one nested field must not reset the other policy values
        // or silently re-enable a disabled certificate.
        auto partial=call("studio.renderLightingSet",Json::parse(R"({"patch":{"hybridAo":{"radius":3}}})"));
        check(!partial.has("error"),"partial Hybrid AO patch accepted");
        auto expected=after;auto ao=expected["hybridAo"];ao.set("radius",Json::number(int64_t(3)));expected.set("hybridAo",ao);
        check(get()==expected,"partial Hybrid AO patch preserves authored settings");
        check(!call("studio.undo").has("error")&&get()==after,"partial Hybrid AO undo");
        auto reset=call("studio.renderLightingSet",Json::parse(R"({"patch":{"hybridAo":null}})"));
        check(!reset.has("error")&&get()["hybridAo"].getStr("mode")=="off"&&!get()["hybridAo"].getBool("certified"),"explicit reset disables Hybrid AO");
        check(!call("studio.undo").has("error")&&get()==after,"Hybrid AO reset undo");
        // Two independent panels read the same old settings. The first
        // revokes coverage; the second changes only radius. Never restore
        // the certificate from a stale full-block UI snapshot.
        const auto revoke=call("studio.renderLightingSet",Json::parse(R"({"patch":{"hybridAo":{"certified":false}}})"));
        check(!revoke.has("error"),"coverage revocation accepted");
        const auto afterRevoke=get();
        check(!afterRevoke["hybridAo"].getBool("certified"),"coverage revoked");
        const auto resize=call("studio.renderLightingSet",Json::parse(R"({"patch":{"hybridAo":{"radius":4}}})"));
        check(!resize.has("error"),"independent radius edit accepted");
        check(!get()["hybridAo"].getBool("certified")&&get()["hybridAo"].getInt("radius")==4&&
            get()["hybridAo"].getStr("alpha")=="cutout"&&get()["hybridAo"].getInt("samples")==4,
            "independent edit cannot restore stale certificate or reset unrelated settings");
        check(!call("studio.undo").has("error")&&get()==afterRevoke,"independent radius undo");
        check(!call("studio.undo").has("error")&&get()==after,"coverage revocation undo");
        // One canonical light payload, stable entity identity across index shifts.
        check(!call("studio.lightAdd").has("error"),"add first light");
        const auto added=call("studio.lightAdd");check(!added.has("error"),"add second light");
        const auto id0=added["result"]["lights"][0].getStr("entityId");
        const auto id1=added["result"]["lights"][1].getStr("entityId");
        check(!id0.empty() && !id1.empty() && id0!=id1,"unique light entity IDs");
        Json selection=Json::object();selection.set("id",Json::string("light:"+id1));
        check(!call("studio.select",selection).has("error"),"select light entity");
        check(!call("studio.lightDelete",Json::parse(R"({"index":0})")).has("error"),"delete earlier light");
        auto snap=call("studio.snapshot")["result"];
        check(snap.getStr("selectedId")=="light:"+id1,"selection changed after index shift");
        bool inHierarchy=false;
        for(const auto& row:snap["scene"]["entities"].items())
            if(row.getStr("id")=="light:"+id1)inHierarchy=row.getStr("kind")=="Light";
        check(inHierarchy && snap["components"].size()==2 && snap["properties"].size()==0,"light hierarchy and inspector");
        Json stale=Json::parse(R"({"index":1,"key":"intensity","value":2})");
        stale.set("entityId",Json::string("light:"+id1));
        check(!call("studio.lightUpdate",stale).has("error"),"stable ID resolves stale ordinal");
        check(!call("studio.undo").has("error"),"restore intensity after identity test");
        Json shadow=Json::parse(R"({"index":0,"key":"shadowMode","value":"hybrid"})");
        shadow.set("entityId",Json::string("light:"+id1));
        check(!call("studio.lightUpdate",shadow).has("error"),"per-light shadow mode");
        check(call("studio.lighting")["result"]["lights"][0].getStr("shadowMode")=="hybrid","per-light shadow mode retained");
        shadow.set("value",Json::string("bad"));
        check(call("studio.lightUpdate",shadow).has("error"),"invalid per-light shadow mode");
        check(!call("studio.undo").has("error"),"undo per-light shadow mode");
        stale.set("entityId",Json::string("light:"+id0));
        check(call("studio.lightUpdate",stale).has("error"),"deleted identity must not alias surviving light");
        Json edit=Json::object();edit.set("entityId",Json::string("light:"+id1));
        edit.set("componentId",Json::string("Light"));edit.set("key",Json::string("intensity"));edit.set("value",Json::number(7.0));
        edit.set("componentId",Json::string("Transform"));
        check(call("studio.setProperty",edit).has("error"),"component ownership enforced");
        edit.set("componentId",Json::string("Light"));
        check(!call("studio.setProperty",edit).has("error"),"light inspector write");
        check(call("studio.lighting")["result"]["lights"][0]["intensity"].toDouble()==7,"shared canonical write");
        check(!call("studio.undo").has("error"),"light undo");
        check(call("studio.lighting")["result"]["lights"][0]["intensity"].toDouble()==1.5,"light undo value");
        check(!call("studio.redo").has("error"),"light redo");
        edit.set("value",Json::number(-1.0));check(call("studio.setProperty",edit).has("error"),"invalid light intensity");
        check(!call("studio.save").has("error"),"save entity light");
        studio::StudioSession lightReload(root.string(),dir.string());
        Json snapshotRequest=Json::parse(R"({"id":2,"method":"studio.snapshot","params":{}})");
        bool retained=false;
        const auto loadedSnapshot=lightReload.dispatch(snapshotRequest);
        for(const auto& row:loadedSnapshot["result"]["scene"]["entities"].items())
            if(row.getStr("id")=="light:"+id1)retained=true;
        check(retained,"entity ID persists on reopen");
        auto& map=session.workspace().map;
        const auto ref=editor::DocumentEntityRef::light(0,std::string(genre)=="actor");
        const auto components=editor::documentComponents(map,ref);
        check(components.size()==2 && components[1].kind==editor::DocumentComponentKind::Light,"light components");
        editor::MapDoc draft;draft.data=map.data;
        check(editor::setDocumentPosition(draft,ref,{2,3,4}),"common transform write");
        editor::DocumentTransform position;check(editor::readDocumentTransform(draft,ref,position) && position.y==3,"common transform read");
        check(editor::writeDocumentComponent(draft,ref,editor::DocumentComponentKind::Light,Json::parse(R"({"radius":9})")),"common Light write");
        check(editor::documentLight(draft,ref)->getStr("entityId")==id1,"component write preserves ID");

    }
    std::cout<<"Studio render lighting persistence PASS\n";
}
