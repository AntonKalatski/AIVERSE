#pragma once
#include "LivePatchSession.h"
#include "engine/render/PrismaLiveTuning.h"
#include "engine/render/graph/ShaderGraph.h"
#include "engine/view/LiveAppearanceMaterialTarget.h"
#include <functional>
#include <charconv>
namespace aiverse::livepatch {
inline std::optional<uint64_t> parsePrismaPublication(std::string_view s,std::string_view prefix)noexcept{
    if(!s.starts_with(prefix))return {};
    s.remove_prefix(prefix.size());
    if(s.empty()||s.front()=='0')return {};
    uint64_t id=0;const auto r=std::from_chars(s.data(),s.data()+s.size(),id);
    if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size()||!id)return {};
    return id;
}
inline std::optional<uint64_t> parsePrismaAddress(std::string_view s)noexcept{return parsePrismaPublication(s,"prisma:");}
inline std::optional<uint64_t> parsePrismaOutputAddress(std::string_view s)noexcept{return parsePrismaPublication(s,"prisma-output:");}
inline std::optional<uint64_t> parsePrismaHdrAddress(std::string_view s)noexcept{return parsePrismaPublication(s,"prisma-hdr:");}
inline std::optional<uint64_t> parsePrismaGraphAddress(std::string_view s)noexcept{return parsePrismaPublication(s,"prisma-graph:");}
inline std::optional<uint64_t> parsePrismaStackAddress(std::string_view s)noexcept{return parsePrismaPublication(s,"prisma-stack:");}
// Exactly {publication,version,shaderGraph} or {publication,version,compositor}.
// Compiled here by the existing postfx Shader Graph and compositor compilers.
struct PrismaGraphCandidate {
    uint64_t publication=0,version=0;
    std::optional<Json> shaderGraph;
    std::shared_ptr<const render::PrismaCompositor> compositor;
};
inline constexpr std::size_t MaxPrismaGraphPayload=64u*1024u;
inline constexpr std::size_t MaxPrismaGraphNodes=64;
inline std::optional<PrismaGraphCandidate> parsePrismaGraphCandidate(std::span<const uint8_t> bytes){
    if(bytes.empty()||bytes.size()>MaxPrismaGraphPayload)return {};
    try{
        const auto j=Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
        if(!j.isObject()||j.size()!=3||j.has("shaderGraph")==j.has("compositor"))return {};
        const auto publication=view::parseAppearanceIdentity(j.getStr("publication"));
        const auto version=view::parseAppearanceIdentity(j.getStr("version"));
        if(!publication||!version||version>UINT64_MAX-2)return {};
        const auto boundedGraph=[](const Json& g){
            if(!g.isObject()||g.getStr("domain")!="postfx"||!g["nodes"].isArray()||g["nodes"].size()>MaxPrismaGraphNodes)return false;
            const auto program=render::graph::compile(g,"postfx");
            return program.textures.size()<=4&&program.outputs.count("color")==1;
        };
        PrismaGraphCandidate out{publication,version,{},{}};
        if(j.has("shaderGraph")){
            if(!boundedGraph(j["shaderGraph"]))return {};
            out.shaderGraph=j["shaderGraph"];
        }else{
            const auto& doc=j["compositor"];
            if(!doc.isObject())return {};
            for(const auto& pass:doc["passes"].items())
                if(pass.getStr("op")=="shaderGraph"&&!boundedGraph(pass["graph"]))return {};
            out.compositor=render::PrismaCompositor::compile(doc);
            if(!out.compositor)return {};
        }
        return out;
    }catch(...){return {};}
}
// {publication,version,effects:{"<effect id>": true | false | null | {values}}}
// true = enable (add with defaults when absent), false = disable,
// null = remove, object = add or replace with these values (strict parse).
struct PrismaStackCandidate {uint64_t publication=0,version=0;render::PrismaStackOverride edit;};
inline constexpr std::size_t MaxPrismaStackPayload=16u*1024u;
inline std::optional<PrismaStackCandidate> parsePrismaStackCandidate(std::span<const uint8_t> bytes){
    if(bytes.empty()||bytes.size()>MaxPrismaStackPayload)return {};
    try{
        const auto j=Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
        if(!j.isObject()||j.size()!=3||!j["effects"].isObject())return {};
        const auto publication=view::parseAppearanceIdentity(j.getStr("publication"));
        const auto version=view::parseAppearanceIdentity(j.getStr("version"));
        const auto& effects=j["effects"];
        if(!publication||!version||version>UINT64_MAX-2||!effects.size()||
           effects.size()>std::size_t(render::PrismaType::Count))return {};
        PrismaStackCandidate out{publication,version,{}};
        for(const auto& [id,v]:effects.members()){
            const auto* def=render::prismaType(id);
            if(!def)return {};
            render::PrismaStackOp op;
            if(v.isNull())op.mode=render::PrismaStackOp::Mode::Remove;
            else if(v.boolean(false)==v.boolean(true))op.mode=v.boolean()?render::PrismaStackOp::Mode::Enable:render::PrismaStackOp::Mode::Disable;
            else if(v.isObject()){
                if(!render::prismaStackAddable(def->type)||(v.has("type")&&v.getStr("type")!=id))return {};
                Json e=v;e.set("type",Json::string(id));
                op.mode=render::PrismaStackOp::Mode::Set;
                op.effect=render::parsePrismaEffect(e,true);
                if(op.effect.type!=def->type)return {};
            }else return {};
            out.edit[def->type]=std::move(op);
        }
        return out;
    }catch(...){return {};}
}
struct PrismaHdrCandidate {uint64_t publication=0,version=0;render::HdrMode mode=render::HdrMode::Auto;};
inline std::optional<PrismaHdrCandidate> parsePrismaHdrCandidate(std::span<const uint8_t> bytes){
    if(bytes.empty()||bytes.size()>1024)return {};
    try{
        const auto j=Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
        if(!j.isObject()||j.size()!=3||!j["mode"].isString())return {};
        const auto publication=view::parseAppearanceIdentity(j.getStr("publication"));
        const auto version=view::parseAppearanceIdentity(j.getStr("version"));
        const auto mode=render::parsePrismaLiveHdr(j.getStr("mode"));
        if(!publication||!version||version>UINT64_MAX-2||!mode)return {};
        return PrismaHdrCandidate{publication,version,*mode};
    }catch(...){return {};}
}
struct PrismaOutputCandidate {uint64_t publication=0,version=0;Json values;};
inline std::optional<PrismaOutputCandidate> parsePrismaOutputCandidate(std::span<const uint8_t> bytes){
    if(bytes.empty()||bytes.size()>4096)return {};
    try{
        const auto j=Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
        if(!j.isObject()||j.size()!=3)return {};
        const auto publication=view::parseAppearanceIdentity(j.getStr("publication"));
        const auto version=view::parseAppearanceIdentity(j.getStr("version"));
        if(!publication||!version||version>UINT64_MAX-2||!render::validPrismaOutputValues(j["values"]))return {};
        return PrismaOutputCandidate{publication,version,j["values"]};
    }catch(...){return {};}
}
struct PrismaCandidate {
    uint64_t publication=0,version=0;
    render::PrismaType type=render::PrismaType::ColorGrade;
    Json values;
};
inline std::optional<PrismaCandidate> parsePrismaCandidate(std::span<const uint8_t> bytes){
    if(bytes.empty()||bytes.size()>4096)return {};
    try{
        const auto j=Json::parse(std::string(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
        if(!j.isObject()||j.size()!=4||!j["effect"].isString())return {};
        const auto publication=view::parseAppearanceIdentity(j.getStr("publication"));
        const auto version=view::parseAppearanceIdentity(j.getStr("version"));
        const auto* type=render::prismaType(j.getStr("effect"));
        if(!publication||!version||version>UINT64_MAX-2||!type||
           !render::validPrismaLiveValues(type->type,j["values"]))return {};
        return PrismaCandidate{publication,version,type->type,j["values"]};
    }catch(...){return {};}
}
class PrismaAdapter final:public Adapter{
public:
    using Begin=std::function<std::unique_ptr<PreparedPatch>(const PrismaCandidate&)>;
    using BeginOutput=std::function<std::unique_ptr<PreparedPatch>(const PrismaOutputCandidate&)>;
    using BeginHdr=std::function<std::unique_ptr<PreparedPatch>(const PrismaHdrCandidate&)>;
    using BeginGraph=std::function<std::unique_ptr<PreparedPatch>(const PrismaGraphCandidate&)>;
    using BeginStack=std::function<std::unique_ptr<PreparedPatch>(const PrismaStackCandidate&)>;
    explicit PrismaAdapter(Begin begin,BeginOutput output={},BeginHdr hdr={},BeginGraph graph={},BeginStack stack={}):
        begin_(std::move(begin)),output_(std::move(output)),hdr_(std::move(hdr)),graph_(std::move(graph)),stack_(std::move(stack)){}
    bool supports(Kind kind,std::string_view target)const noexcept override{
        return kind==Kind::PresentationSettings&&((begin_&&parsePrismaAddress(target).has_value())||(output_&&parsePrismaOutputAddress(target).has_value())||(hdr_&&parsePrismaHdrAddress(target).has_value())||(graph_&&parsePrismaGraphAddress(target).has_value())||(stack_&&parsePrismaStackAddress(target).has_value()));
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e,std::span<const uint8_t> bytes)override{
        if(e.kind!=Kind::PresentationSettings)return {};
        if(const auto id=parsePrismaStackAddress(e.target);id){
            const auto candidate=parsePrismaStackCandidate(bytes);
            if(!stack_||!candidate||candidate->publication!=*id)return {};
            return stack_(*candidate);
        }
        if(const auto id=parsePrismaGraphAddress(e.target);id){
            const auto candidate=parsePrismaGraphCandidate(bytes);
            if(!graph_||!candidate||candidate->publication!=*id)return {};
            return graph_(*candidate);
        }
        if(const auto id=parsePrismaHdrAddress(e.target);id){
            const auto candidate=parsePrismaHdrCandidate(bytes);
            if(!hdr_||!candidate||candidate->publication!=*id)return {};
            return hdr_(*candidate);
        }
        if(const auto id=parsePrismaOutputAddress(e.target);id){
            const auto candidate=parsePrismaOutputCandidate(bytes);
            if(!output_||!candidate||candidate->publication!=*id)return {};
            return output_(*candidate);
        }
        const auto id=parsePrismaAddress(e.target);
        if(e.kind!=Kind::PresentationSettings||!id||!begin_)return {};
        const auto candidate=parsePrismaCandidate(bytes);
        if(!candidate||candidate->publication!=*id)return {};
        return begin_(*candidate);
    }
private:Begin begin_;BeginOutput output_;BeginHdr hdr_;BeginGraph graph_;BeginStack stack_;
};
} // namespace aiverse::livepatch
