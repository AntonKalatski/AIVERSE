#pragma once
// MARKUP Stage 5A: on-device developer edits (Debug only). Portable model
// for the inspector and history thread. It authors LivePatch Object payloads
// (engine/livepatch/ObjectPatch.h format) from the running simulation's
// registered field schema, and tracks each edit from proposal through
// preview, accept/rollback and carry-over into the next build. It never
// mutates the simulation itself: the existing LivePatch session, verifier
// and owner adapters apply and roll back edits at the paused barrier.
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::markup {

// Same character set and length as engine/sim/LiveEdit.h liveEditName:
// payload names are emitted without JSON escaping.
inline bool editName(std::string_view s) noexcept {
    if(s.empty()||s.size()>64)return false;
    for(char c:s)
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'||c==':'))return false;
    return true;
}

enum class FieldKind : std::uint8_t { Integer, Number, Vec3 };
inline std::size_t fieldArity(FieldKind k) noexcept {return k==FieldKind::Vec3?3:1;}
// The owner may omit a current value (write-only or absent field). Never
// fabricate a read result from an empty vector, and don't initialize a
// writable form from a value it cannot represent.
inline std::optional<std::array<double,3>> checkedFieldValue(FieldKind kind,std::span<const double> values) noexcept {
    if(values.size()!=fieldArity(kind))return {};
    std::array<double,3> out{};
    for(std::size_t i=0;i<values.size();++i) {
        const double v=values[i];
        if(!std::isfinite(v)||std::fabs(v)>1.0e9||(kind==FieldKind::Integer&&v!=std::floor(v)))return {};
        out[i]=v;
    }
    return out;
}
struct EditableField {
    std::string component, field, title;
    FieldKind kind=FieldKind::Number;
    std::optional<std::array<double,3>> current{};
};
// Host-supplied read model (livepatch::objectPatchSchema of the CURRENT
// simulation). Unknown fields are refused here and again by the owner.
struct EditSchema {
    std::vector<EditableField> fields;
    bool spawn=false, remove=false;
    const EditableField* find(std::string_view component,std::string_view field)const noexcept {
        for(const auto& f:fields)if(f.component==component&&f.field==field)return &f;
        return nullptr;
    }
};

// entity:INDEX:GENERATION from a packed generational ECS id (index low 32).
inline std::optional<std::string> entityTarget(std::uint64_t packed) {
    const auto index=std::uint32_t(packed),gen=std::uint32_t(packed>>32);
    if(index==UINT32_MAX)return {};
    return "entity:"+std::to_string(index)+":"+std::to_string(gen);
}

// Plain decimal, locale independent; the owner parses it as Fixed. Bounded
// magnitude and four fractional digits (UI precision, not simulation).
inline std::optional<std::string> editDecimal(double v,bool integer) {
    if(!std::isfinite(v)||std::fabs(v)>1.0e9)return {};
    if(integer&&v!=std::floor(v))return {};
    if(integer)return std::to_string(std::int64_t(v));
    // snprintf, not std::to_chars for double: that is unavailable before
    // macOS 13.3 / iOS 16.3, below the presets' deployment targets. The
    // locale's decimal point is dropped and '.' written instead.
    std::array<char,48> buf{};
    const int n=std::snprintf(buf.data(),buf.size(),"%.4f",v);
    if(n<6||n>=int(buf.size()))return {};
    std::string s(buf.data(),buf.data()+n-4);
    while(!s.empty()&&(s.back()<'0'||s.back()>'9'))s.pop_back();
    std::string frac(buf.data()+n-4,buf.data()+n);
    while(!frac.empty()&&frac.back()=='0')frac.pop_back();
    if(!frac.empty())s+="."+frac;
    if(s=="-0")s="0";
    return s;
}

// Builds one all-or-nothing Object proposal. Target: one entity (set /
// remove) or the world (spawn). Mirrors the owner limits; the owner still
// validates everything at prepare time.
class ObjectEditBuilder {
public:
    static constexpr std::size_t MaxOps=16, MaxBytes=16u*1024u;
    ObjectEditBuilder(const EditSchema& schema,std::string target):schema_(&schema),target_(std::move(target)) {}
    const std::string& target()const noexcept{return target_;}
    bool world()const noexcept{return target_=="world";}
    std::size_t size()const noexcept{return ops_.size();}
    bool set(std::string_view component,std::string_view field,std::span<const double> value) {
        if(world()||removed_||ops_.size()>=MaxOps||!editName(component)||!editName(field))return false;
        const auto* f=schema_->find(component,field);
        if(!f||value.size()!=fieldArity(f->kind))return false;
        std::string v=value.size()==1?"":"[";
        for(std::size_t i=0;i<value.size();++i) {
            const auto d=editDecimal(value[i],f->kind==FieldKind::Integer);
            if(!d)return false;
            if(i)v+=",";
            v+=*d;
        }
        if(value.size()!=1)v+="]";
        ops_.push_back("{\"op\":\"set\",\"component\":\""+std::string(component)+"\",\"field\":\""+
                       std::string(field)+"\",\"value\":"+v+"}");
        return true;
    }
    bool remove() {
        if(world()||removed_||!schema_->remove||ops_.size()>=MaxOps)return false;
        ops_.push_back("{\"op\":\"remove\"}");removed_=true;return true;
    }
    bool spawn(std::string_view type,std::uint32_t owner,std::span<const double,3> point) {
        if(!world()||!schema_->spawn||ops_.size()>=MaxOps||!editName(type)||owner>255)return false;
        std::string p="[";
        for(std::size_t i=0;i<3;++i) {
            const auto d=editDecimal(point[i],false);
            if(!d)return false;
            if(i)p+=",";
            p+=*d;
        }
        ops_.push_back("{\"op\":\"spawn\",\"type\":\""+std::string(type)+"\",\"owner\":"+
                       std::to_string(owner)+",\"point\":"+p+"]}");
        return true;
    }
    std::optional<std::string> payload()const {
        if(ops_.empty())return {};
        std::string out="{\"ops\":[";
        for(std::size_t i=0;i<ops_.size();++i){if(i)out+=",";out+=ops_[i];}
        out+="]}";
        if(out.size()>MaxBytes)return {};
        return out;
    }
private:
    const EditSchema* schema_;
    std::string target_;
    std::vector<std::string> ops_;
    bool removed_=false;
};

// ---- History thread per markup -------------------------------------------
enum class EditAuthor : std::uint8_t { Developer, Agent };
enum class EditDomain : std::uint8_t { Appearance, Object, Asset, Logic, UiScript };
enum class EditOutcome : std::uint8_t { Proposed, Previewing, Accepted, Rejected, RolledBack, Failed, RelaunchRequested };
// Carry-over of an ACCEPTED edit into the next build; only advances.
enum class CarryOver : std::uint8_t { LiveOnly, ProjectPatch, CppBuiltTested, InBuild };
// Logic edits: how the running build took the change.
enum class LogicApply : std::uint8_t { None, AppliedLive, HotRelaunchRequired, NextBuildOnly, FailedKeptPrevious };
enum class LogicOption : std::uint8_t { LuaPreviewNow=1, RebuildSameTick=2 };
enum class Parity : std::uint8_t { Unknown, Match, Differs };

struct HistoryEntry {
    std::string id;            // LivePatch patch id (32 hex) or local draft id
    EditAuthor author=EditAuthor::Agent;
    EditDomain domain=EditDomain::Appearance;
    std::string target, summary, language; // language: "lua", "cpp", "json", ... for logic
    std::uint64_t tick=0;
    EditOutcome outcome=EditOutcome::Proposed;
    CarryOver carry=CarryOver::LiveOnly;
    std::string buildId;       // set when InBuild
    LogicApply logic=LogicApply::None;
    std::uint32_t moduleVersion=0;
    std::uint8_t options=0;    // LogicOption bits offered
    std::optional<LogicOption> chosen;
    Parity parity=Parity::Unknown;
    std::vector<std::string> differences; // bounded, after a rebuild
    bool persist=false;
};

// Gameplay Lua may be previewed but never persisted; UI Lua may be persisted.
inline bool mayPersist(EditDomain domain,std::string_view language) noexcept {
    return !(domain==EditDomain::Logic&&language=="lua");
}
inline const char* outcomeName(EditOutcome o) noexcept {
    switch(o){
    case EditOutcome::Proposed:return "proposed";case EditOutcome::Previewing:return "previewing (paused)";
    case EditOutcome::Accepted:return "accepted";case EditOutcome::Rejected:return "rejected";
    case EditOutcome::RolledBack:return "rolled back";
    case EditOutcome::RelaunchRequested:return "relaunch requested";default:return "failed";
    }
}
inline const char* carryName(CarryOver c) noexcept {
    switch(c){
    case CarryOver::LiveOnly:return "live only";case CarryOver::ProjectPatch:return "project patch created";
    case CarryOver::CppBuiltTested:return "C++ built and tested";default:return "applied to project / in build";
    }
}
inline const char* logicName(LogicApply l) noexcept {
    switch(l){
    case LogicApply::AppliedLive:return "applied live";
    case LogicApply::HotRelaunchRequired:return "hot relaunch required";
    case LogicApply::NextBuildOnly:return "next build only";
    case LogicApply::FailedKeptPrevious:return "failed; previous module kept";
    default:return "";
    }
}
// One-line status shown in the history thread.
inline std::string historyLine(const HistoryEntry& e) {
    std::string s=std::string(e.author==EditAuthor::Developer?"developer":"agent")+" "+e.target+": "+
        outcomeName(e.outcome);
    if(e.outcome==EditOutcome::Accepted) {
        s+=", ";s+=carryName(e.carry);
        if(e.carry==CarryOver::InBuild&&!e.buildId.empty())s+=" "+e.buildId;
        if(!e.persist)s+=" (preview only, not persisted)";
    }
    if(e.domain==EditDomain::Logic) {
        if(e.logic!=LogicApply::None) {
            s+="; ";s+=logicName(e.logic);
            if(e.logic==LogicApply::AppliedLive&&e.moduleVersion)s+=" (module v"+std::to_string(e.moduleVersion)+")";
        }
        if(e.chosen)s+=*e.chosen==LogicOption::LuaPreviewNow?"; selected check now":"; selected rebuild from the same tick";
        if(e.parity==Parity::Match)s+="; Lua/C++ parity: match";
        else if(e.parity==Parity::Differs)s+="; Lua/C++ parity: "+std::to_string(e.differences.size())+" difference(s)";
        if(e.chosen)s+=". C++ takes effect in the next build";
    }
    return s;
}

class EditHistory {
public:
    static constexpr std::size_t MaxEntries=256, MaxDifferences=32, MaxText=512;
    HistoryEntry* find(std::string_view id) noexcept {
        for(auto& e:entries_)if(e.id==id)return &e;
        return nullptr;
    }
    const std::vector<HistoryEntry>& entries()const noexcept{return entries_;}
    bool add(HistoryEntry e) {
        if(entries_.size()>=MaxEntries||e.id.empty()||e.id.size()>64||find(e.id)||
           e.target.size()>MaxText||e.summary.size()>MaxText||e.outcome!=EditOutcome::Proposed||
           e.carry!=CarryOver::LiveOnly||e.logic!=LogicApply::None||e.chosen||e.parity!=Parity::Unknown)return false;
        // A direct desktop Logic patch has no mobile relaunch choices.
        if(e.options&~std::uint8_t(3))return false;
        if(e.domain!=EditDomain::Logic&&e.options)return false;
        e.persist=mayPersist(e.domain,e.language);
        entries_.push_back(std::move(e));return true;
    }
    // Legal transitions only; terminal outcomes stay terminal.
    bool outcome(std::string_view id,EditOutcome next) {
        auto* e=find(id);
        if(!e)return false;
        const auto cur=e->outcome;
        const bool relaunch=next==EditOutcome::RelaunchRequested&&e->domain==EditDomain::Logic&&
            e->chosen==LogicOption::RebuildSameTick;
        const bool ok=(cur==EditOutcome::Proposed&&(next==EditOutcome::Previewing||next==EditOutcome::Rejected||next==EditOutcome::Failed||relaunch))||
            (cur==EditOutcome::Previewing&&(next==EditOutcome::Accepted||next==EditOutcome::RolledBack||next==EditOutcome::Failed));
        if(ok)e->outcome=next;
        return ok;
    }
    bool choose(std::string_view id,LogicOption option) {
        auto* e=find(id);
        if(!e||e->domain!=EditDomain::Logic||e->chosen||!(e->options&std::uint8_t(option))||
           e->outcome!=EditOutcome::Proposed)return false;
        e->chosen=option;
        // Lua preview is never persisted, even if the edit is accepted.
        if(option==LogicOption::LuaPreviewNow)e->persist=false;
        return true;
    }
    bool logic(std::string_view id,LogicApply apply,std::uint32_t moduleVersion=0) {
        auto* e=find(id);
        if(!e||e->domain!=EditDomain::Logic||apply==LogicApply::None||
           (apply==LogicApply::AppliedLive&&!moduleVersion))return false;
        e->logic=apply;e->moduleVersion=apply==LogicApply::AppliedLive?moduleVersion:0;
        return true;
    }
    bool parity(std::string_view id,std::vector<std::string> differences) {
        auto* e=find(id);
        if(!e||e->domain!=EditDomain::Logic||e->chosen!=LogicOption::RebuildSameTick||
           differences.size()>MaxDifferences)return false;
        for(const auto& d:differences)if(d.size()>MaxText)return false;
        e->parity=differences.empty()?Parity::Match:Parity::Differs;
        e->differences=std::move(differences);
        return true;
    }
    // Carry-over only for accepted, persistable edits, and only forward.
    // C++ build/test applies to logic; other domains go straight to InBuild.
    bool carry(std::string_view id,CarryOver next,std::string buildId={}) {
        auto* e=find(id);
        if(!e||e->outcome!=EditOutcome::Accepted||!e->persist||next<=e->carry)return false;
        if(next==CarryOver::CppBuiltTested&&e->domain!=EditDomain::Logic)return false;
        if(next==CarryOver::InBuild) {
            if(buildId.empty()||buildId.size()>64)return false;
            if(e->domain==EditDomain::Logic&&e->carry!=CarryOver::CppBuiltTested)return false;
            e->buildId=std::move(buildId);
        }
        e->carry=next;
        return true;
    }
private:
    std::vector<HistoryEntry> entries_;
};

} // namespace aiverse::markup
