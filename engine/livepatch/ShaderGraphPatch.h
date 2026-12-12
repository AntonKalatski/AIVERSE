#pragma once
#include "MaterialPatch.h"
#include "engine/render/graph/ShaderGraph.h"
namespace aiverse::livepatch {
// First remote shader format: fragment-only material DAG, no new texture
// dependencies, virtual texture lookup, custom source, or geometry mutation.
inline bool compatibleLiveShader(const render::graph::Program& p) noexcept {
    if(p.domain!="material"||!p.textures.empty()||p.usesVirtualTexture||
       p.linearRadianceSlots||p.nodes<1||p.nodes>48||p.samples>4||p.minQuality!=0||
       !p.outputs.contains("color"))return false;
    for(const auto& [name,value]:p.outputs) {
        (void)value;
        if(name!="color"&&name!="roughness"&&name!="metallic"&&name!="occlusion"&&
           name!="emission"&&name!="normal")return false;
    }
    return true;
}
struct ShaderCandidate {
    view::LiveAppearanceMaterialTarget identity;
    std::shared_ptr<const render::graph::Program> program;
};
inline std::optional<ShaderCandidate> parseShaderCandidate(
        std::span<const std::uint8_t> bytes,std::size_t material) {
    if(bytes.empty()||bytes.size()>65536)return {};
    try {
        const auto j=Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
        if(!j.isObject()||j.size()!=3)return {};
        const auto publication=view::parseAppearanceIdentity(j.getStr("publication"));
        const auto version=view::parseAppearanceIdentity(j.getStr("version"));
        const auto& g=j["graph"];
        if(!publication||!version||version>UINT64_MAX-2||!g.isObject()||
           g.getInt("version")!=1||g.getStr("domain")!="material")return {};
        for(const auto& [key,value]:g.members()) {
            (void)value;
            if(key!="version"&&key!="domain"&&key!="nodes"&&key!="outputs"&&key!="parameters")return {};
        }
        if(!g["nodes"].isArray()||!g["nodes"].size()||g["nodes"].size()>48||
           !g["outputs"].isObject()||g["outputs"].size()>6||
           (g.has("parameters")&&(!g["parameters"].isObject()||g["parameters"].size()>32)))return {};
        for(const auto& n:g["nodes"].items()) {
            const auto op=n.getStr("op");
            if(op=="sampleTexture"||op=="sampleTextureLod"||op=="sampleRadiance"||
               op=="sampleRadianceLod"||op=="sampleVirtualTexture"||op=="sceneColor")return {};
            // Existing compiler resolves only fixed built-in operations and the parsed expression node.
            for(const auto& [key,value]:n.members()) {
                (void)value;
                if(key!="id"&&key!="op"&&key!="inputs"&&key!="value"&&key!="name"&&
                   key!="mask"&&key!="position"&&key!="expr")return {};
            }
        }
        auto p=render::graph::compile(g,"material");
        if(!compatibleLiveShader(p))return {};
        return ShaderCandidate{{publication,version,material},
            std::make_shared<const render::graph::Program>(std::move(p))};
    }catch(...){return {};}
}
class ShaderGraphAdapter final : public Adapter {
public:
    using Begin=std::function<std::unique_ptr<PreparedPatch>(MaterialAddress,const ShaderCandidate&)>;
    explicit ShaderGraphAdapter(Begin begin):begin_(std::move(begin)){}
    bool supports(Kind kind,std::string_view target)const noexcept override {
        return kind==Kind::ShaderGraph&&parseMaterialAddress(target).has_value();
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e,std::span<const std::uint8_t> bytes)override {
        auto address=parseMaterialAddress(e.target);
        if(e.kind!=Kind::ShaderGraph||!address||!begin_)return {};
        auto candidate=parseShaderCandidate(bytes,address->material);
        if(!candidate)return {};
        return begin_(*address,*candidate);
    }
private:
    Begin begin_;
};
} // namespace aiverse::livepatch
