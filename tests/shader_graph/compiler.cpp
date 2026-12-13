#include "engine/render/graph/ShaderGraph.h"
#include "engine/render/graph/TriplanarMaterial.h"
#include "engine/render/PostFxData.h"
#include "engine/fx/FxEffect.h"
#include <iostream>
#include <functional>
#include <string_view>
#include <stdexcept>
using namespace aiverse;
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void rejects(const Json& g){try {render::graph::compile(g);}catch(const std::exception&){return;}throw std::runtime_error("invalid graph accepted");}
int main(){try {
    using namespace render::graph;
    for (const bool mapped : {false,true}) {
        auto material=makeTriplanarMaterial("stone-color.png", mapped?"stone-normal.png":"", 0.75);
        auto projection=compile(material["shaderGraph"],"material");
        require(projection.samples==(mapped?6:3),"wrong triplanar sample cost");
        require(projection.textures.size()==(mapped?2:1),"wrong triplanar texture dependencies");
        require(projection.outputs.count("normal")==size_t(mapped),"wrong triplanar normal output");
        require(projection.glsl.find("sg_uv")==std::string::npos && projection.msl.find("sg_uv")==std::string::npos,
                "projection requires mesh UV");
        require(projection.glsl.find("sg_world")!=std::string::npos && projection.msl.find("sg_world")!=std::string::npos,
                "world-space projection missing");
        require(Json::parse(material.dump())==material,"triplanar material round-trip");
    }
    for(auto domain:{"material","postfx","particle"}) {
        auto g=makeDefault(domain);auto p=compile(g,domain);require(p.outputs.at("color")=="sg_n0","identity output");
        for(const auto& op:catalog()) {
            if(!supports(op,domain))continue;
            auto test=g;Json n=Json::object();n.set("id",Json::string("test"));n.set("op",Json::string(op.id));n.set("texture",Json::string(std::string_view(op.id).starts_with("sampleRadiance")?"@radiance":"textures/test.png"));n.set("value",Json::parse("[0.1,0.2,0.3,1]"));Json ins=Json::array();for(int i=0;i<op.inputs;++i)ins.push(Json::string("input"));n.set("inputs",ins);test.find("nodes")->push(n);test.find("outputs")->set("color",Json::string("test"));
            auto c=compile(test,domain,SourceTarget::Both);
            auto web=compile(test,domain,SourceTarget::GlslOnly);
            require(c.glsl.find("sg_n1")!=std::string::npos,"GLSL node missing");
            require(c.msl.find("sg_n1")!=std::string::npos,"MSL node missing");
            require(web.glsl==c.glsl&&web.msl.empty()&&web.vertexMsl.empty(),"GLSL-only source mismatch");
            require(web.outputs==c.outputs&&web.textures==c.textures&&web.nodes==c.nodes&&
                    web.samples==c.samples&&web.linearRadianceSlots==c.linearRadianceSlots&&
                    web.usesVirtualTexture==c.usesVirtualTexture&&web.minQuality==c.minQuality,
                    "source selection changed graph metadata");
        }
    }
    Json g=Json::parse(R"({"version":1,"domain":"material","nodes":[{"id":"multiply","op":"multiply","inputs":["c","c"]},{"id":"c","op":"constant","value":[0.2,0.4,0.8,1]}],"outputs":{"color":"multiply","roughness":"c"}})");
    auto p=compile(g);require(p.glsl.find("sg_n1 =")<p.glsl.find("sg_n0 ="),"topological order");
    auto ao=g;ao.find("outputs")->set("occlusion",Json::string("c"));
    require(compile(ao).outputs.count("occlusion")==1,"material occlusion output missing");
    auto wrongAo=makeDefault("postfx");wrongAo.find("outputs")->set("occlusion",Json::string("input"));rejects(wrongAo);
    wrongAo=makeDefault("particle");wrongAo.find("outputs")->set("occlusion",Json::string("input"));rejects(wrongAo);
    auto bad=g;bad.find("nodes")->at(0).find("inputs")->at(0)=Json::string("multiply");rejects(bad);
    bad=g;bad.find("nodes")->at(1).set("id",Json::string("multiply"));rejects(bad);
    bad=g;bad.find("nodes")->at(0).find("inputs")->at(1)=Json::string("absent");rejects(bad);
    bad=g;bad.find("nodes")->at(1).set("value",Json::numberText("1e999"));rejects(bad);
    bad=g;bad.set("domain",Json::string("postfx"));rejects(bad);
    bad=g;bad.find("nodes")->at(0).set("op",Json::string("injected;code"));rejects(bad);
    bad=g;bad.find("outputs")->set("color",Json::string("absent"));rejects(bad);
    bad=g;bad.find("nodes")->at(1).set("value",Json::parse("[1,2,3]"));rejects(bad);
    bad=g;bad.set("version",Json::number(int64_t(2)));rejects(bad);
    bad=makeDefault("material");
    for(int i=0;i<128;++i){Json n=Json::object();n.set("id",Json::string("extra"+std::to_string(i)));n.set("op",Json::string("input"));bad.find("nodes")->push(n);}rejects(bad);
    {auto wide=bad;wide.set("nodeBudget",Json::number(int64_t(192)));
     require(compile(wide).domain=="material","explicit material node budget ignored");
     auto over=wide;over.set("nodeBudget",Json::number(int64_t(193)));rejects(over);
     auto post=wide;post.set("domain",Json::string("postfx"));rejects(post);}
    bad=makeDefault("postfx");
    for(int i=0;i<9;++i){Json n=Json::object();n.set("id",Json::string("tex"+std::to_string(i)));n.set("op",Json::string("texture"));n.set("inputs",Json::parse("[\"input\"]"));bad.find("nodes")->push(n);}rejects(bad);
    auto layered=bad;layered.set("domain",Json::string("material"));
    rejects(layered); // default budget remains eight even for materials
    layered.set("sampleBudget",Json::number(int64_t(16)));
    require(compile(layered).samples==9,"explicit material sample budget ignored");
    for(auto invalidBudget:{0.0,16.5,17.0}) {auto invalid=layered;invalid.set("sampleBudget",Json::number(invalidBudget));rejects(invalid);}
    // postfx may raise the budget too (neighbourhood filters); particle graphs may not.
    layered.set("domain",Json::string("postfx"));
    require(compile(layered).samples==9,"explicit postfx sample budget ignored");
    layered.set("domain",Json::string("particle"));rejects(layered);
    {auto scene=Json::parse(R"({"version":1,"domain":"postfx","nodes":[{"id":"u","op":"screenPosition"},{"id":"c","op":"sceneColor","inputs":["u"]}],"outputs":{"color":"c"}})");
     require(compile(scene).samples==1,"sceneColor counts as a sample");
     scene.set("domain",Json::string("material"));rejects(scene);}
    bad=g;bad.find("nodes")->at(0).set("position",Json::parse("[1]"));rejects(bad);
    auto stage=makeDefault("material");
    auto displacement=Json::parse(R"({"id":"offset","op":"constant","value":[0,0.2,0,0]})");
    stage.find("nodes")->push(displacement);stage.find("outputs")->set("vertexOffset",Json::string("offset"));
    auto stages=compile(stage,"material",SourceTarget::Both);
    auto webStages=compile(stage,"material",SourceTarget::GlslOnly);
    require(webStages.vertexGlsl==stages.vertexGlsl&&webStages.glsl==stages.glsl&&
            webStages.vertexMsl.empty()&&webStages.msl.empty(),"GLSL-only vertex mismatch");
    require(stages.vertexGlsl.find("sg_n1")!=std::string::npos,"vertex output not compiled");
    require(stages.glsl.find("sg_n1")==std::string::npos,"vertex-only nodes leaked into fragment");
    stage.find("outputs")->set("vertexOffset",Json::string("input"));rejects(stage);
    stage.find("nodes")->at(1).set("op",Json::string("ddx"));stage.find("nodes")->at(1).set("inputs",Json::parse("[\"input\"]"));
    stage.find("outputs")->set("vertexOffset",Json::string("offset"));rejects(stage);
    auto parameter=Json::parse(R"({"version":1,"domain":"material","parameters":{"strength":0.75},"nodes":[{"id":"p","op":"parameter","name":"strength","value":0.1}],"outputs":{"color":"p"}})");
    require(compile(parameter).glsl.find("0.75000000")!=std::string::npos,"parameter override ignored");
    parameter.find("parameters")->set("strength",Json::string("source injection"));rejects(parameter);
    auto context=makeDefault("postfx");context.find("nodes")->at(0).set("op",Json::string("particleAge"));rejects(context);
    context=makeDefault("material");context.find("nodes")->at(0).set("op",Json::string("particleAge"));rejects(context);
    auto texture=Json::parse(R"({"version":1,"domain":"material","nodes":[{"id":"uv","op":"uv"},{"id":"t","op":"sampleTexture","inputs":["uv"],"texture":"textures/a.png"}],"outputs":{"color":"t"}})");
    require(compile(texture).textures.size()==1,"texture resource missing");
    texture.find("nodes")->at(1).set("texture",Json::string("../outside.png"));rejects(texture);
    texture.find("nodes")->at(1).set("texture",Json::string("textures/a.png"));
    for(int i=0;i<4;++i){auto node=texture["nodes"][1];node.set("id",Json::string("t"+std::to_string(i)));node.set("texture",Json::string("textures/"+std::to_string(i)+".png"));texture.find("nodes")->push(node);}rejects(texture);
    auto hdr=Json::parse(R"JSON({"version":1,"domain":"material","nodes":[{"id":"uv","op":"uv"},{"id":"t","op":"sampleRadiance","inputs":["uv"],"texture":"@radiance"}],"outputs":{"color":"t","emission":"t"}})JSON");
    const auto hp=compile(hdr);require(hp.linearRadianceSlots==1&&hp.samples==1&&hp.glsl.find("SG_TEXTURE0")!=std::string::npos&&hp.glsl.find("0.305306011")==std::string::npos,"HDR graph source not linear");
    auto wrong=hdr;wrong.find("nodes")->at(1).set("srgb",Json::fromBool(true));rejects(wrong);
    wrong=hdr;wrong.set("domain",Json::string("particle"));wrong.set("outputs",Json::parse(R"({"color":"t"})"));rejects(wrong);
    wrong=hdr;wrong.find("outputs")->set("vertexOffset",Json::string("t"));rejects(wrong);
    hdr.find("nodes")->at(1).set("texture",Json::string("content/textures/light.dds"));require(compile(hdr).linearRadianceSlots==1,"BC6H graph source lost");
    auto quality=makeDefault("material");quality.set("minQuality",Json::string("medium"));
    require(compile(quality).minQuality==1,"material quality ignored");
    quality.set("minQuality",Json::string("ultra"));rejects(quality);
    quality.set("minQuality",Json::string("medium"));quality.set("domain",Json::string("particle"));rejects(quality);
    auto normal=makeDefault("material");normal.find("outputs")->set("normal",Json::string("input"));
    require(compile(normal).outputs.count("normal")==1,"normal output lost");
    auto heightNormal=Json::parse(R"({"version":1,"domain":"material","nodes":[{"id":"p","op":"worldPosition"},{"id":"n","op":"normal"},{"id":"h","op":"constant","value":0},{"id":"b","op":"normalFromHeight","inputs":["p","n","h"]}],"outputs":{"color":"h","normal":"b"}})");
    auto hn=compile(heightNormal);require(hn.samples==0,"height normal unexpectedly samples a texture");
    require(hn.glsl.find("dFdx")!=std::string::npos && hn.msl.find("dfdx")!=std::string::npos,"height normal derivatives missing");
    heightNormal.find("outputs")->set("vertexNormal",Json::string("b"));rejects(heightNormal);
    heightNormal.find("outputs")->erase("vertexNormal");
    heightNormal.set("domain",Json::string("postfx"));rejects(heightNormal);
    heightNormal.set("domain",Json::string("particle"));rejects(heightNormal);
    Json fx=Json::parse(R"({"emitters":[{"burst":1}]})");fx.find("emitters")->at(0).set("shaderGraph",makeDefault("particle"));
    fx::EffectDef def;std::vector<std::string> errors;require(fx::parseEffect(fx,"test",def,errors),"particle graph parser");
    require(def.emitters[0].shaderGraph==makeDefault("particle"),"particle graph lost");
    require(fx::effectToJson(def)["emitters"][0]["shaderGraph"]==makeDefault("particle"),"particle graph serialization");
    Json effect=Json::object();effect.set("type",Json::string("shaderGraph"));effect.set("graph",makeDefault("postfx"));
    auto e=render::parsePostFxEffect(effect,true);require(render::postFxEffectJson(e)["graph"]==effect["graph"],"postfx round trip");
    effect.set("graph",makeDefault("material"));auto invalid=render::parsePostFxEffect(effect,false,&errors);require(!invalid.enabled,"invalid postfx must be disabled");
    // Stage 42: custom code node. One source, GLSL and MSL emitted from the parsed AST, never copied text.
    {
        auto ex=Json::parse(R"JSON({"version":1,"domain":"material","nodes":[{"id":"uv","op":"uv"},{"id":"t","op":"time"},
            {"id":"x","op":"expression","inputs":["uv","t"],"expr":"mix(vec4(1,0.2,0,1), vec4(0,0.4,1,1), smoothstep(0.3, 0.7, fract(a.x*8 + sin(b*2)*0.25))) * (1 - 0.5*step(0.5, mod(a.y*8, 1)))"}],
            "outputs":{"color":"x"}})JSON");
        const auto p=compile(ex);
        require(p.nodes==3&&p.glsl.find("smoothstep(")!=std::string::npos&&p.msl.find("float4(")!=std::string::npos,"expression not emitted");
        require(p.glsl.find("mix(")!=std::string::npos&&p.msl.find("vec4")==std::string::npos,"expression backend types");
        require(p.glsl.find("8.00000000")!=std::string::npos,"numbers are re-printed");
        auto at2=ex;at2.find("nodes")->at(2).set("expr",Json::string("atan2(a.y, a.x).x + length(a) + dot(a,b) + pow(a, 2) + tan(a) + sqrt(a) + log2(a) + exp(a) + saturate(a) + normalize(a) + clamp(a,b,a) + min(a,b) + max(a,b) + abs(-a) + sign(a) + floor(a) + ceil(a) + cos(pi*a) + a.rgba + a.wzyx + vec4(a) + 1e-3 + .5"));
        const auto p2=compile(at2);
        require(p2.msl.find("atan2(")!=std::string::npos&&p2.glsl.find("atan(")!=std::string::npos,"atan2 per backend");
        // Rejections: unknown names/functions, raw shader syntax, unconnected inputs, limits, bad swizzles.
        for(const char* bad:{"a; discard","foo(a)","texture(a, a.xy)","sg_uv","c","a.xyz","a.q","#define x","a +","(a","a)","vec4(a,b)","1e9","a[0]","a == b","gl_FragColor","",
                              "while","a ? b : a"}){
            auto g=at2;g.find("nodes")->at(2).set("expr",Json::string(bad));rejects(g);
        }
        auto deep=at2;std::string nest;for(int i=0;i<40;++i)nest+="(";nest+="a";for(int i=0;i<40;++i)nest+=")";
        deep.find("nodes")->at(2).set("expr",Json::string(nest));rejects(deep);
        auto big=at2;std::string sum="a";for(int i=0;i<300;++i)sum+="+a";big.find("nodes")->at(2).set("expr",Json::string(sum));rejects(big);
        auto five=ex;five.find("nodes")->at(2).set("inputs",Json::parse(R"(["uv","t","uv","t","uv"])"));rejects(five);
        auto none=ex;none.find("nodes")->at(2).set("inputs",Json::array());none.find("nodes")->at(2).set("expr",Json::string("vec4(0.2, 0.6, 0.9, 1) * (0.5 + 0.5*sin(time))"));
        require(compile(none).glsl.find("sg_time")!=std::string::npos,"expression without inputs");
        // Disconnected expression nodes are still validated.
        auto loose=makeDefault("material");auto node=Json::object();node.set("id",Json::string("loose"));node.set("op",Json::string("expression"));
        node.set("inputs",Json::array());node.set("expr",Json::string("nope(1)"));loose.find("nodes")->push(node);rejects(loose);
        // Every domain and the vertex stage.
        for(const char* d:{"postfx","particle"}){auto g=ex;g.set("domain",Json::string(d));require(compile(g).glsl.find("smoothstep(")!=std::string::npos,"expression domain");}
        auto vtx=ex;vtx.find("outputs")->set("vertexOffset",Json::string("x"));require(!compile(vtx).vertexGlsl.empty(),"expression feeds a vertex output");
    }
    std::cout<<"shader graph compiler/domain/round-trip tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
