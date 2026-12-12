// PRISMA camera volumes: JSON merge, partial profiles, masks and deterministic blending.
#include "engine/render/PrismaVolumeData.h"
#include "engine/livepatch/PrismaPatch.h"
#include <cmath>
#include <limits>
#include <cstdio>
#include <string>
#include <stdexcept>
#include <utility>
#include <vector>
using namespace aiverse;
using namespace aiverse::render;

static int errors = 0;
static void expect(bool ok, const char* label) {
    if (!ok) { ++errors; std::fprintf(stderr, "FAIL: %s\n", label); }
}
static float exposure(const PrismaSettings& s) {
    const auto* e = s.find(PrismaType::ColorGrade);
    return e ? e->get("exposure") : 0.f;
}
int main() {
    // A view-local overlay is independent of the authored profile and
    // never certifies an omitted render pass.
    {
        PrismaLiveTuning tuning;tuning.enable(3);
        auto profile=parsePrisma(Json::parse(R"({"hdr":"on","effects":[{"type":"colorGrade","exposure":0},{"type":"bloom","intensity":0.5}]})"),Json());
        auto camera=profile;tuning.apply(3,camera);
        tuning.complete(3,camera,true,[](PrismaType){return true;});
        expect(tuning.targets().size()==2,"live tuning publishes encoded effects");
        const auto id=tuning.targets().front().publication;
        const auto old=tuning.target(id,PrismaType::ColorGrade);
        expect(bool(old),"live tuning color grade target");
        if(old){
            auto patch=Json::parse(R"({"exposure":1.5,"filter":[1,0.5,1]})");
            expect(tuning.publish(id,old->version,old->type,patch),"live tuning publish");
            expect(!tuning.ready(),"unverified patch pending");
            auto other=profile;tuning.apply(4,other);
            expect(exposure(other)==0,"other camera unchanged");
            camera=profile;tuning.apply(3,camera);
            expect(exposure(camera)==1.5f&&exposure(profile)==0,"primary overlay without base mutation");
            tuning.complete(3,camera,true,[](PrismaType t){return t!=PrismaType::ColorGrade;});
            expect(!tuning.ready(),"omitted effect not verified");
            camera=profile;tuning.apply(3,camera);
            tuning.complete(3,camera,true,[](PrismaType){return true;});
            expect(tuning.ready(),"encoded effect verified");
            expect(tuning.restore(id,old->version+1,old->type,old->priorOverride),"restore prior sparse overlay");
            camera=profile;tuning.apply(3,camera);
            expect(exposure(camera)==0,"rollback restores inherited profile");
            tuning.complete(3,camera,true,[](PrismaType){return true;});
            expect(tuning.ready(),"rollback encoded");
            expect(!tuning.publish(id,old->version,old->type,patch),"stale revision refused");
            tuning.retireView(3);tuning.enable(3);camera=profile;tuning.apply(3,camera);
            tuning.complete(3,camera,true,[](PrismaType){return true;});
            expect(!tuning.target(id,old->type),"retirement invalidates publication");
        }
        expect(!validPrismaLiveValues(PrismaType::Bloom,Json::parse(R"({"intensity":5})")),"out of range rejected");
        expect(!validPrismaLiveValues(PrismaType::ScreenSpaceReflections,Json::parse(R"({"surfaceGBuffer":0})")),"topology edit rejected");
        expect(!validPrismaLiveValues(PrismaType::AmbientOcclusion,Json::parse(R"({"intensity":0})")),"omitted AO rejected");
        expect(!validPrismaLiveValues(PrismaType::ColorGrade,Json::parse(R"({"filter":[1,1]})")),"malformed RGB rejected");
        {
            PrismaLiveTuning output;output.enable(3);auto current=profile;output.apply(3,current);
            output.completeOutput(3,true,true,true,true,false,0);
            const auto original=output.outputTarget();expect(bool(original),"HDR output target");
            if(original){
                const auto patch=Json::parse(R"({"manualExposure":true,"manualEV":2,"toneMapping":false})");
                expect(output.publishOutput(original->publication,original->version,patch),"HDR output publish");
                expect(!output.ready(),"output awaits composite receipt");
                output.apply(4,current);expect(output.outputToneMapping(4,true),"other camera tone unaffected");
                output.apply(3,current);expect(output.outputManualMode(3,false)&&output.outputManualEV(3,0)==2&&!output.outputToneMapping(3,true),"manual output overlay");
                output.completeOutput(3,true,true,false,false,true,2);expect(!output.ready(),"missing exposure receipt");
                output.apply(3,current);output.completeOutput(3,true,true,false,true,true,2);expect(output.ready(),"HDR receipt accepted");
                expect(output.restoreOutput(original->publication,original->version+1,original->priorOverride),"HDR sparse rollback");
                output.apply(3,current);expect(!output.outputManualMode(3,false)&&output.outputToneMapping(3,true)&&output.outputExposurePending(3),"restore inherited HDR output");
                output.completeOutput(3,false,true,true,true,false,0);expect(!output.ready(),"SDR fallback not verified");
                output.apply(3,current);output.completeOutput(3,true,true,true,true,false,0);expect(output.ready(),"HDR rollback verified");
            }
            expect(!validPrismaOutputValues(Json::parse(R"({"manualEV":13})")),"EV bound");
            expect(!validPrismaOutputValues(Json::parse(R"({"toneMapping":1})")),"strict tone bool");
            expect(livepatch::parsePrismaOutputAddress("prisma-output:19")==19&&!livepatch::parsePrismaOutputAddress("prisma-output:019"),"output address");
        }
        {
            PrismaLiveTuning hdr;hdr.enable(3);auto current=profile;
            expect(prismaLiveHdrCompatible(current,PrismaQuality::High),"fixed compatible HDR chain");
            expect(!prismaLiveHdrCompatible(current,PrismaQuality::Low),"low tier excluded");
            auto temporal=current;temporal.effects.push_back(defaultPrismaEffect(PrismaType::TemporalResolve));
            expect(!prismaLiveHdrCompatible(temporal,PrismaQuality::High),"temporal migration excluded");
            expect(prismaLiveHdrReserveBounded(1920,1080)&&!prismaLiveHdrReserveBounded(8192,8192),"HDR reserve bound");
            hdr.apply(3,current);hdr.completeHdr(3,HdrMode::On,true,true,1920,1080,PrismaQuality::High);
            const auto oldHdr=hdr.hdrTarget();expect(bool(oldHdr),"HDR format target");
            if(oldHdr){
                expect(hdr.publishHdr(oldHdr->publication,oldHdr->version,HdrMode::Off),"HDR switch publication");
                auto other=profile;hdr.apply(4,other);expect(other.hdr==HdrMode::On,"unrelated view unchanged");
                current=profile;hdr.apply(3,current);expect(current.hdr==HdrMode::Off&&profile.hdr==HdrMode::On,"HDR overlay only");
                hdr.completeHdr(3,HdrMode::Off,true,true,1920,1080,PrismaQuality::High);
                expect(!hdr.ready(),"wrong actual format refused");
                hdr.completeHdr(3,HdrMode::Off,false,true,1280,720,PrismaQuality::High);
                expect(!hdr.ready(),"changed dimensions refused");
                hdr.completeHdr(3,HdrMode::Off,false,false,1920,1080,PrismaQuality::High);
                expect(!hdr.ready(),"failed composite refused");
                hdr.completeHdr(3,HdrMode::Off,false,true,1920,1080,PrismaQuality::High);
                expect(hdr.ready(),"SDR receipt verified");
                expect(hdr.restoreHdr(oldHdr->publication,oldHdr->version+1,*oldHdr),"restore inherited HDR mode");
                current=profile;hdr.apply(3,current);expect(current.hdr==HdrMode::On,"HDR rollback inheritance");
                hdr.completeHdr(3,HdrMode::On,true,true,1920,1080,PrismaQuality::High);
                expect(hdr.ready(),"HDR rollback verified");
            }
            expect(!parsePrismaLiveHdr("HDR")&&parsePrismaLiveHdr("auto")==HdrMode::Auto,"strict HDR mode");
            expect(livepatch::parsePrismaHdrAddress("prisma-hdr:19")==19&&!livepatch::parsePrismaHdrAddress("prisma-hdr:019"),"HDR format address");
        }
        expect(!livepatch::parsePrismaAddress("prisma:01")&&livepatch::parsePrismaAddress("prisma:19")==19,"strict PRISMA address");
        const std::string payload=R"({"publication":"19","version":"2","effect":"bloom","values":{"intensity":1.2}})";
        auto candidate=livepatch::parsePrismaCandidate(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(payload.data()),payload.size()));
        expect(candidate&&candidate->publication==19&&candidate->type==PrismaType::Bloom,"PRISMA payload parsed");
    }
    const Json game = Json::parse(R"({
      "volumes":[
        {"id":"warm","shape":"sphere","center":[0,0,0],"radius":2,
          "blendDistance":2,"profile":{"effects":[{"type":"colorGrade","exposure":2}]}},
        {"id":"global","shape":"global","priority":-1,"weight":0,
          "profile":{"effects":[{"type":"vignette","intensity":0.3}]}}
      ]
    })");
    std::vector<std::string> issues;
    auto stack = parsePrismaVolumes(game, Json(), &issues);
    expect(issues.empty(),"valid game volume JSON");
    expect(stack.volumes.size()==2,"two profiles loaded");
    auto base = parsePrisma(Json::parse(R"({"hdr":"on","effects":[{"type":"colorGrade","exposure":0}]})"),Json());
    expect(stack.resolve(base,{0,0,0}).hdr==HdrMode::On,"partial profile does not reset HDR");
    expect(std::abs(exposure(stack.resolve(base,{3,0,0}))-1.f)<0.001f,"sphere blend distance");
    expect(std::abs(exposure(stack.resolve(base,{8,0,0})))<0.001f,"outside volume retains original");
    expect(std::abs(exposure(stack.resolve(base,{0,0,0}))-2.f)<0.001f,"inside volume has full exposure");

    const Json map = Json::parse(R"({
      "volumes":[
        {"id":"warm","shape":"box","center":[0,0,0],"halfExtents":[1,1,1],
         "priority":10,"layerMask":2,
         "profile":{"effects":[{"type":"colorGrade","exposure":3}]}}
      ]
    })");
    auto override = parsePrismaVolumes(game,map,&issues);
    expect(issues.empty(),"map override valid");
    expect(override.volumes.size()==2,"map matches existing volume ID, no duplicates");
    expect(std::abs(exposure(override.resolve(base,{0,0,0},2))-3.f)<0.001f,"map volume wins");
    expect(std::abs(exposure(override.resolve(base,{0,0,0},1)))<0.001f,"layer mask excludes camera");

    // Full 32-bit mask must bypass Json::integer's fixed-point numeric path.
    const Json allMask = Json::parse(R"({"volumes":[
      {"id":"full","shape":"global","layerMask":4294967295,
       "profile":{"effects":[{"type":"colorGrade","exposure":1}]}}]})");
    issues.clear();
    const auto parsedMask = parsePrismaVolumes(allMask,Json(),&issues);
    expect(issues.empty() && parsedMask.volumes.size()==1 &&
           parsedMask.volumes[0].layerMask==0xffffffffu,
           "all camera bits survive serialization");

    const Json reset = Json::parse(R"({"replace":true,"volumes":[]})");
    expect(parsePrismaVolumes(game,reset).volumes.empty(),"map replace clears game volume list");

    PrismaVolume volume;
    volume.shape=PrismaVolumeShape::Global;
    volume.profile=parsePrisma(Json::parse(R"({"hdr":"off","effects":[{"type":"colorGrade","exposure":3}]})"),Json());
    PrismaVolumeStack manual;
    manual.volumes.push_back(volume);
    expect(manual.resolve(base,{0,0,0}).hdr==HdrMode::On,"partial native profile HDR not overwritten");
    manual.volumes[0].overrideHdr=true;
    expect(manual.resolve(base,{0,0,0}).hdr==HdrMode::Off,"explicit HDR override");
    manual.volumes[0].weight=0.25f;
    expect(std::abs(exposure(manual.resolve(base,{0,0,0}))-0.75f)<0.001f,"color grading fades from neutral");

    // A local exposure override must NOT reset the authored global saturation,
    // contrast or quality tier. These defaults used to overwrite unrelated fields.
    const PrismaSettings styledBase = parsePrisma(Json::parse(R"({"effects":[
        {"type":"colorGrade","exposure":0,"saturation":1.35,"contrast":1.2,"minQuality":"high"}]})"),Json());
    const Json exposureOnly = Json::parse(R"({"volumes":[
        {"id":"exposure-only","shape":"global","profile":{"effects":[
            {"type":"colorGrade","exposure":2}]}}]})");
    issues.clear();
    const auto local = parsePrismaVolumes(exposureOnly,Json(),&issues);
    auto result = local.resolve(styledBase,{0,0,0});
    const auto* grade = result.find(PrismaType::ColorGrade);
    expect(issues.empty() && grade != nullptr,"explicit-effect-mask profile parsed");
    if (grade) {
        expect(std::abs(grade->get("exposure")-2.f)<0.001f,"local exposure changed");
        expect(std::abs(grade->get("saturation")-1.35f)<0.001f,"global saturation preserved");
        expect(std::abs(grade->get("contrast")-1.2f)<0.001f,"global contrast preserved");
        expect(grade->minQuality==PrismaQuality::High,"global minQuality preserved");
    }
    const Json explicitDisable = Json::parse(R"({"volumes":[
        {"id":"off","profile":{"effects":[{"type":"colorGrade","enabled":false}]}}]})");
    auto disabled = parsePrismaVolumes(explicitDisable,Json()).resolve(styledBase,{0,0,0});
    expect(disabled.find(PrismaType::ColorGrade)!=nullptr &&
           !disabled.find(PrismaType::ColorGrade)->enabled,
           "explicit effect disable works without changing other values");

    for (auto shape : {PrismaVolumeShape::Global, PrismaVolumeShape::Sphere,
                       PrismaVolumeShape::Box}) {
        Json root = Json::object(), items = Json::array();
        items.push(makePrismaVolumeJson("editor_test",shape,{4.f,5.f,6.f}));
        root.set("volumes",std::move(items));
        issues.clear();
        auto created = parsePrismaVolumes(root,Json(),&issues);
        expect(issues.empty() && created.volumes.size()==1,
               "editor/native default volume recipe parses");
        if (created.volumes.size()==1) {
            expect(created.volumes[0].shape==shape,"default recipe preserves shape");
            expect(created.volumes[0].id=="editor_test","default recipe preserves stable id");
        }
    }
    try {
        (void)makePrismaVolumeJson("",PrismaVolumeShape::Sphere,{0,0,0});
        expect(false,"volume with empty stable id rejected");
    } catch (const std::invalid_argument&) {}

    const Json bad = Json::parse(R"({"volumes":[{"shape":"sphere","center":[0,0,0],"radius":-4,
                          "profile":{"effects":[]}}]})");
    issues.clear();
    auto rejected = parsePrismaVolumes(bad,Json(),&issues);
    expect(rejected.volumes.empty()&&!issues.empty(),"invalid radius rejected with diagnostics");

    const Json duplicates = Json::parse(R"({"volumes":[
      {"id":"x","profile":{"effects":[]}},
      {"id":"x","profile":{"effects":[]}}]})");
    issues.clear();
    auto dedup = parsePrismaVolumes(duplicates,Json(),&issues);
    expect(dedup.volumes.size()==1 && !issues.empty(),"duplicate id rejected");

    // Stage 66: strict and non-strict numeric authoring must not inject
    // NaN, Inf or nonnumeric RGB elements into shader uniforms.
    {
        const auto invalidRgb = Json::parse(
            R"({"type":"colorGrade","filter":[0.25,"not-a-number",0.75]})");
        std::vector<std::string> issues;
        const auto fallback = parsePrismaEffect(invalidRgb, false, &issues);
        const float* filter = fallback.color("filter");
        expect(!issues.empty(), "nonnumeric RGB reported to author");
        expect(filter[0] == 1.f && filter[1] == 1.f && filter[2] == 1.f,
               "one bad RGB component preserves whole default triple");
        bool strictRejected = false;
        try { (void)parsePrismaEffect(invalidRgb, true); }
        catch (const std::runtime_error&) { strictRejected = true; }
        expect(strictRejected, "MCP strict parser rejects invalid RGB component");
    }
    {
        PrismaSettings native;
        auto grade = defaultPrismaEffect(PrismaType::ColorGrade);
        // Size was truncated by a native/plugin-owned C++ profile. Each
        // missing value must come from the catalog instead of being zero.
        grade.values[0] = std::numeric_limits<float>::quiet_NaN();
        grade.values[1] = std::numeric_limits<float>::infinity();
        grade.values.resize(2);
        native.effects.push_back(grade);
        sanitizePrismaSettings(native);
        const auto* parsed = native.find(PrismaType::ColorGrade);
        expect(parsed && parsed->values.size() ==
                   defaultPrismaEffect(PrismaType::ColorGrade).values.size(),
               "native profile restores catalog-wide flattened length");
        if (parsed) {
            expect(parsed->get("exposure") == 0.f,
                   "native NaN falls back to default exposure");
            expect(parsed->get("contrast") == 1.f,
                   "native Inf falls back to default contrast");
            expect(parsed->get("saturation") == 1.f,
                   "missing parameter restored from native catalog");
        }
    }
    {
        PrismaSettings native;
        auto grade = defaultPrismaEffect(PrismaType::ColorGrade);
        grade.values[0] = std::numeric_limits<float>::max();
        grade.values.push_back(123.f);
        native.effects.push_back(grade);
        auto grain = defaultPrismaEffect(PrismaType::Grain);
        grain.values.back() = 3.f; // authored animated bool
        native.effects.push_back(grain);
        sanitizePrismaSettings(native);
        const auto* parsedGrade = native.find(PrismaType::ColorGrade);
        const auto* parsedGrain = native.find(PrismaType::Grain);
        expect(parsedGrade && parsedGrade->get("exposure") == 3.f,
               "large finite native exposure clamped within shader range");
        expect(parsedGrade && parsedGrade->values.size() ==
                   defaultPrismaEffect(PrismaType::ColorGrade).values.size(),
               "excess native numeric fields dropped");
        expect(parsedGrain && parsedGrain->get("animated") == 1.f,
               "native bool authored value canonicalized to 0 or 1");
    }

    // Post graph LivePatch: replace only the encoded postfx graph or the
    // fully encoded compositor, verify exact receipt, sparse rollback.
    {
        const char* g1=R"({"version":1,"domain":"postfx","nodes":[{"id":"src","op":"input"}],"outputs":{"color":"src"}})";
        const char* g2=R"({"version":1,"domain":"postfx","nodes":[{"id":"c","op":"constant","value":[0.5,0.25,0.125,1]}],"outputs":{"color":"c"}})";
        auto profile=parsePrisma(Json::parse(std::string(R"({"hdr":"off","effects":[{"type":"shaderGraph","graph":)")+g1+"}]}"),Json());
        expect(profile.find(PrismaType::ShaderGraph)&&profile.find(PrismaType::ShaderGraph)->enabled,"graph profile");
        PrismaLiveTuning t;t.enable(3);
        auto view=profile;t.apply(3,view);
        const std::string k1=view.find(PrismaType::ShaderGraph)->shaderGraph.dump(-1);
        t.completeGraph(3,view,false,k1,7,0);
        expect(!t.graphTarget(),"omitted graph is not a target");
        t.complete(3,view,false,[](PrismaType){return true;});
        view=profile;t.apply(3,view);t.completeGraph(3,view,true,k1,7,0);
        expect(t.graphTarget()&&t.graphTarget()->shaderGraph&&!t.graphTarget()->compositor&&t.graphTarget()->compositeMask==7,"graph target");
        t.complete(3,view,false,[](PrismaType){return true;});
        const auto old=*t.graphTarget();
        const std::string payload=std::string(R"({"publication":")")+std::to_string(old.publication)+R"(","version":")"+std::to_string(old.version)+R"(","shaderGraph":)"+g2+"}";
        const auto bytes=std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(payload.data()),payload.size());
        auto candidate=livepatch::parsePrismaGraphCandidate(bytes);
        expect(candidate&&candidate->shaderGraph&&!candidate->compositor&&candidate->publication==old.publication,"graph candidate");
        expect(livepatch::parsePrismaGraphAddress("prisma-graph:7")==7&&!livepatch::parsePrismaGraphAddress("prisma-graph:07")&&!livepatch::parsePrismaAddress("prisma-graph:7"),"graph address");
        const std::string both=std::string(R"({"publication":"1","version":"1","shaderGraph":)")+g2+R"(,"compositor":{}})";
        expect(!livepatch::parsePrismaGraphCandidate(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(both.data()),both.size())),"exactly one graph kind");
        const std::string material=R"({"publication":"1","version":"1","shaderGraph":{"version":1,"domain":"material","nodes":[{"id":"src","op":"input"}],"outputs":{"color":"src"}}})";
        expect(!livepatch::parsePrismaGraphCandidate(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(material.data()),material.size())),"postfx domain only");
        expect(!t.publishGraph(old.publication,old.version,nullptr,nullptr),"empty graph refused");
        expect(!t.publishGraph(old.publication,old.version+1,&*candidate->shaderGraph,nullptr),"stale graph version");
        expect(t.publishGraph(old.publication,old.version,&*candidate->shaderGraph,nullptr)&&!t.ready()&&t.graphPending(),"graph publish pending");
        expect(!t.publish(old.publication,old.version+1,PrismaType::ColorGrade,Json::parse(R"({"exposure":1})")),"other edits wait for receipt");
        view=profile;t.apply(3,view);
        const std::string k2=view.find(PrismaType::ShaderGraph)->shaderGraph.dump(-1);
        expect(k2==candidate->shaderGraph->dump(-1)&&profile.find(PrismaType::ShaderGraph)->shaderGraph.dump(-1)==k1,"override is view-local");
        t.completeGraph(3,view,false,k2,7,0);
        expect(t.graphPending()&&!t.graphTarget(),"fallback does not verify");
        t.complete(3,view,false,[](PrismaType){return true;});
        view=profile;t.apply(3,view);t.completeGraph(3,view,true,k2,7,0);
        expect(t.ready()&&t.graphTarget()&&t.graphTarget()->version==old.version+1&&t.graphTarget()->priorGraph,"graph receipt");
        t.complete(3,view,false,[](PrismaType){return true;});
        expect(t.restoreGraph(old.publication,old.version+1,old,false)&&t.graphPending(),"graph rollback");
        view=profile;t.apply(3,view);
        expect(view.find(PrismaType::ShaderGraph)->shaderGraph.dump(-1)==k1,"rollback restores inheritance");
        t.completeGraph(3,view,true,k1,7,0);
        expect(t.ready()&&t.graphTarget()&&!t.graphTarget()->priorGraph&&t.graphTarget()->version==old.version+2,"rollback receipt");
        t.complete(3,view,false,[](PrismaType){return true;});

        // Compositor replacement keeps camera dependencies and requires
        // every compiled pass to encode.
        const Json game=Json::parse(R"({"hdr":"off","compositor":{"sources":[{"id":"cam","cameraInput":1}],
          "targets":[{"id":"half","divisor":2},{"id":"output"}],
          "passes":[{"id":"extract","op":"bright","inputs":["cam"],"target":"half"},
                    {"id":"combine","op":"add","inputs":["half","scene"],"target":"output"}],"output":"output"}})");
        auto comp=parsePrisma(game,Json());
        expect(bool(comp.compositor),"compositor profile");
        PrismaLiveTuning c;c.enable(3);auto cv=comp;c.apply(3,cv);
        c.completeGraph(3,cv,false,{},0,1);
        expect(!c.graphTarget(),"partial compositor is not a target");
        c.complete(3,cv,false,[](PrismaType){return true;});
        cv=comp;c.apply(3,cv);c.completeGraph(3,cv,false,{},0,2);
        expect(c.graphTarget()&&c.graphTarget()->compositor&&c.graphTarget()->cameraInputs==std::vector<int>{1},"compositor target");
        c.complete(3,cv,false,[](PrismaType){return true;});
        const auto cold=*c.graphTarget();
        const std::string cp=std::string(R"({"publication":")")+std::to_string(cold.publication)+R"(","version":")"+std::to_string(cold.version)+R"(","compositor":{"sources":[{"id":"cam","cameraInput":1}],"targets":[{"id":"output"}],"passes":[{"id":"shade","op":"shaderGraph","inputs":["cam"],"target":"output","graph":)"+g2+R"(}],"output":"output"}})";
        auto cc=livepatch::parsePrismaGraphCandidate(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(cp.data()),cp.size()));
        expect(cc&&cc->compositor&&cc->compositor->commands().size()==1,"compositor candidate compiled");
        const std::string bad=R"({"publication":"1","version":"1","compositor":{"targets":[{"id":"output"}],"passes":[],"output":"output"}})";
        expect(!livepatch::parsePrismaGraphCandidate(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(bad.data()),bad.size())),"invalid compositor refused");
        expect(!c.publishGraph(cold.publication,cold.version,&*candidate->shaderGraph,nullptr),"no graph effect to replace");
        expect(c.publishGraph(cold.publication,cold.version,nullptr,cc->compositor),"compositor publish");
        cv=comp;c.apply(3,cv);
        expect(cv.compositor==cc->compositor&&comp.compositor!=cc->compositor,"compositor override view-local");
        c.completeGraph(3,cv,false,{},0,0);
        expect(c.graphPending(),"unencoded compositor does not verify");
        c.complete(3,cv,false,[](PrismaType){return true;});
        cv=comp;c.apply(3,cv);c.completeGraph(3,cv,false,{},0,1);
        expect(c.ready()&&c.graphTarget()&&c.graphTarget()->priorCompositor==cc->compositor,"compositor receipt");
        c.complete(3,cv,false,[](PrismaType){return true;});
        expect(c.restoreGraph(cold.publication,cold.version+1,cold,true),"compositor rollback");
        cv=comp;c.apply(3,cv);
        expect(cv.compositor==comp.compositor,"compositor inheritance restored");
        c.completeGraph(3,cv,false,{},0,2);
        expect(c.ready()&&c.graphTarget()&&!c.graphTarget()->priorCompositor,"compositor rollback receipt");
        c.retireView(3);expect(!c.graphTarget()&&c.ready(),"retire clears graph state");
    }

    std::printf("PRISMA volume profiles: %d failures\n",errors);
    // prisma-stack: enable/disable/add/remove effects on the resolved copy.
    {
        auto bytes=[](const std::string& t){return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(t.data()),t.size());};
        const auto profile=parsePrisma(Json::parse(R"({"effects":[{"type":"vignette","intensity":0.3},{"type":"colorGrade","saturation":1.2},{"type":"bloom","intensity":0.5}]})"),Json());
        PrismaLiveTuning t;t.enable(3);
        auto cam=profile;t.apply(3,cam);
        t.complete(3,cam,false,[](PrismaType){return true;});
        expect(t.stackTarget()&&t.stackTarget()->effects.size()==3&&t.stackTarget()->active,"stack observed");
        const auto pub=t.stackTarget()->publication,ver=t.stackTarget()->version;
        const auto prior=*t.stackTarget();
        expect(livepatch::parsePrismaStackAddress("prisma-stack:7")==7&&!livepatch::parsePrismaStackAddress("prisma-stack:07")&&
               !livepatch::parsePrismaAddress("prisma-stack:7"),"stack address");
        const std::string doc="{\"publication\":\""+std::to_string(pub)+"\",\"version\":\""+std::to_string(ver)+
            "\",\"effects\":{\"bloom\":false,\"vignette\":null,\"grain\":{\"intensity\":0.2},\"sharpen\":true}}";
        auto c=livepatch::parsePrismaStackCandidate(bytes(doc));
        expect(c&&c->edit.size()==4,"stack payload parsed");
        expect(!livepatch::parsePrismaStackCandidate(bytes(R"({"publication":"1","version":"1","effects":{"nope":true}})")),"unknown effect refused");
        expect(!livepatch::parsePrismaStackCandidate(bytes(R"({"publication":"1","version":"1","effects":{}})")),"empty stack edit refused");
        expect(!livepatch::parsePrismaStackCandidate(bytes(R"({"publication":"1","version":"1","effects":{"shaderGraph":{}}})")),"graph add refused");
        expect(!livepatch::parsePrismaStackCandidate(bytes(R"({"publication":"1","version":"1","effects":{"bloom":1}})")),"number refused");
        expect(!livepatch::parsePrismaStackCandidate(bytes(R"({"publication":"1","version":"1","effects":{"grain":{"intensity":"x"}}})")),"strict values");
        if(c){
            expect(!t.publishStack(pub,ver+1,c->edit),"stale stack refused");
            expect(t.publishStack(pub,ver,c->edit),"stack publish");
            expect(!t.ready(),"stack pending");
            cam=profile;t.apply(3,cam);
            const auto* bloom=cam.find(PrismaType::Bloom);
            expect(bloom&&!bloom->enabled,"bloom disabled, kept");
            expect(!cam.find(PrismaType::Vignette),"vignette removed");
            const auto* grain=cam.find(PrismaType::Grain);
            expect(grain&&std::abs(grain->get("intensity")-0.2f)<1e-6f,"grain added with values");
            expect(cam.find(PrismaType::Sharpen)&&cam.find(PrismaType::Sharpen)->enabled,"sharpen added with defaults");
            bool sorted=true;
            for(std::size_t i=1;i<cam.effects.size();++i)
                sorted&=prismaCatalogIndex(cam.effects[i-1].type)<prismaCatalogIndex(cam.effects[i].type);
            expect(sorted,"catalog order kept");
            expect(profile.find(PrismaType::Vignette)&&profile.effects.size()==3,"base profile untouched");
            auto other=profile;t.apply(4,other);
            expect(other.effects.size()==3,"other view untouched");
            cam=profile;t.apply(3,cam);
            t.complete(3,cam,false,[](PrismaType ty){return ty!=PrismaType::Sharpen;});
            expect(t.ready(),"stack receipt");
            bool sharpenReported=false;
            for(const auto& e:t.stackTarget()->effects)if(e.type==PrismaType::Sharpen)sharpenReported=!e.encoded;
            expect(sharpenReported,"unencoded pass reported");
            const auto now=*t.stackTarget();
            expect(t.restoreStack(pub,now.version,prior),"stack rollback");
            cam=profile;t.apply(3,cam);
            expect(cam.effects.size()==3&&cam.find(PrismaType::Vignette)&&cam.find(PrismaType::Bloom)->enabled,"rollback restores stack");
            t.complete(3,cam,false,[](PrismaType){return true;});
            expect(t.ready(),"rollback receipt");
            // Disabling everything skips the post chain: inactive receipt.
            auto all=*livepatch::parsePrismaStackCandidate(bytes("{\"publication\":\""+std::to_string(pub)+"\",\"version\":\""+
                std::to_string(t.stackTarget()->version)+"\",\"effects\":{\"bloom\":false,\"vignette\":false,\"colorGrade\":false}}"));
            expect(t.publishStack(pub,t.stackTarget()->version,all.edit),"disable all");
            cam=profile;t.apply(3,cam);
            expect(!cam.anyActive(PrismaQuality::High),"nothing active");
            t.completeInactive(3,cam);
            expect(t.ready()&&t.stackTarget()&&!t.stackTarget()->active,"inactive receipt");
            // An empty profile still gets a stack and can add an effect.
            PrismaLiveTuning e;e.enable(3);PrismaSettings none;auto ec=none;e.apply(3,ec);e.completeInactive(3,ec);
            expect(e.stackTarget()&&e.stackTarget()->effects.empty(),"empty stack observed");
            PrismaStackOverride add;add[PrismaType::Vignette]={PrismaStackOp::Mode::Enable,{}};
            expect(e.publishStack(e.stackTarget()->publication,e.stackTarget()->version,add),"add to empty");
            ec=none;e.apply(3,ec);expect(ec.find(PrismaType::Vignette),"vignette added to empty profile");
            PrismaStackOverride dlss;dlss[PrismaType::Dlss]={PrismaStackOp::Mode::Enable,{}};
            e.complete(3,ec,false,[](PrismaType){return true;});
            expect(!e.publishStack(e.stackTarget()->publication,e.stackTarget()->version,dlss),"external upscaler not addable");
        }
    }
    return errors ? 1 : 0;
}
