#pragma once
// MARKUP Stage 6A: repro bundle. Reuses the existing replay owner (engine/sim/
// Replay.h: setup identity + executed command stream + checksums), the same
// data the client's replay MatchFile carries, so an agent can reproduce the
// marked frame exactly: replay to the captured tick, compare the authoritative
// checksum, then verify a fix on the same frame. Commands include accepted
// LivePatch object edits (recorded player-0 system commands). No new
// serialization, no private paths, bounded size, explicit consent only.
#include "MarkupCauses.h"
#include "MarkupEdits.h"
#include "MarkupRedact.h"
#include "MarkupSession.h"
#include "engine/data/Json.h"
#include "engine/sim/LiveEdit.h"
#include "engine/sim/Replay.h"
#include "engine/sim/Simulation.h"
#include <algorithm>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::markup {

// Logical project-relative content paths only (as the client's content reader
// uses them). Absolute paths, drive letters, parent segments and URLs refused.
inline bool reproPath(std::string_view p) noexcept {
    if(p.empty()||p.size()>256||p.front()=='/'||p.front()=='\\'||p.find(':')!=std::string_view::npos||
       p.find('\\')!=std::string_view::npos)return false;
    std::size_t start=0;
    while(start<=p.size()) {
        const auto end=p.find('/',start);
        const auto seg=p.substr(start,end==std::string_view::npos?std::string_view::npos:end-start);
        if(seg.empty()||seg==".."||seg==".")return false;
        if(end==std::string_view::npos)break;
        start=end+1;
    }
    for(char c:p)if(static_cast<unsigned char>(c)<0x20)return false;
    return true;
}

struct ReproLimits {
    std::size_t maxCommands=1u<<20;      // executed commands since match start
    std::size_t maxEncodedBytes=64u<<20; // Replay::encode size
};
struct ReproSource {
    std::string module, rulesPath, mapPath;
    std::uint64_t dataHash=0;
};

// The marked frame: recorded when the paused frame is captured, BEFORE any
// developer or agent edit at that tick. Executed commands only grow (an exact
// rollback restores the earlier count), so the prefix is that frame's input.
struct ReproEvent {
    Entity a,b;
    std::uint16_t type;
    SimEvent::Presentation presentation;
};
struct ReproPoint {
    std::uint32_t tick=0;
    std::uint64_t checksum=0;
    std::size_t executedCount=0;
    bool valid=false;
    std::vector<ReproEvent> eventTail{};
    std::size_t skippedEvents=0;
    std::shared_ptr<const CauseReport> causes{};
    std::uint64_t restoreSerial=0;
};
inline ReproPoint reproPoint(Simulation& sim) {
    ReproPoint point{sim.tick(),sim.checksum(),sim.executedCommands().size(),true};
    point.restoreSerial=sim.stateRestoreSerial();
    if(const auto* trace=sim.executionTrace())point.causes=std::make_shared<CauseReport>(*trace);
    // A later preview can clear or replace the buffer. Freeze only identities
    // and numeric tags, never messages, positions or presentation payloads.
    const auto& events=sim.events();
    constexpr std::size_t limit=64;
    point.skippedEvents=events.size()>limit?events.size()-limit:0;
    point.eventTail.reserve(events.size()-point.skippedEvents);
    for(std::size_t i=point.skippedEvents;i<events.size();++i) {
        const auto& e=events[i];
        point.eventTail.push_back({e.a,e.b,e.type,e.presentation});
    }
    return point;
}

// Replay from match start to the marked frame. Call on the simulation owner
// between ticks; it does not mutate. Refuses when the command history no
// longer extends the marked frame (restart, rollback below it, other match).
inline std::optional<Replay> reproReplay(Simulation& sim,const ReproSource& src,const ReproPoint& at,
                                         ReproLimits limits={}) {
    if(!at.valid||at.restoreSerial!=sim.stateRestoreSerial()||!reproPath(src.rulesPath)||!reproPath(src.mapPath)||src.module.empty()||src.module.size()>64)return {};
    const auto& commands=sim.executedCommands();
    if(at.executedCount>commands.size()||at.executedCount>limits.maxCommands||sim.tick()<at.tick)return {};
    for(std::size_t i=0;i<at.executedCount;++i)if(commands[i].tick>at.tick)return {};
    Replay r;
    r.module=src.module;r.rulesPath=src.rulesPath;r.mapPath=src.mapPath;r.dataHash=src.dataHash;
    r.seed=sim.config().seed;r.tickRate=sim.tickRate();r.inputDelay=sim.config().inputDelayTicks;
    r.endTick=at.tick;r.finalChecksum=at.checksum;
    r.commands.assign(commands.begin(),commands.begin()+std::ptrdiff_t(at.executedCount));
    if(r.encode().size()>limits.maxEncodedBytes)return {};
    return r;
}

struct ReproSelection {
    std::uint64_t packed;
    bool projected;
};

// GPU-TWIN: exempt — bounded diagnostic export on explicit local save.
// Command references are observations. Even an executed order may have
// been ignored by its owner. No causal links are inferred from proximity.
inline Json reproEntityTrace(const Replay& r,const ReproPoint& at,ReproSelection pick,
                             std::span<const std::string> terms={}) {
    const auto id=entityTarget(pick.packed);
    if(!id||!at.valid||at.tick!=r.endTick||at.checksum!=r.finalChecksum||
       at.executedCount!=r.commands.size())return {};
    const auto entity=Entity::fromPacked(pick.packed);
    auto trace=Json::object();
    trace.set("entity",Json::string(*id));
    trace.set("selection",Json::string(pick.projected?"projectedCandidate":"opaquePixel"));
    trace.set("evidence",Json::string("referencesOnly"));
    auto events=Json::array();
    for(const auto& e:at.eventTail) {
        if(e.a!=entity&&e.b!=entity)continue;
        auto event=Json::object();
        event.set("type",Json::number(int64_t(e.type)));
        event.set("role",Json::string(e.a==e.b?"both":e.a==entity?"a":"b"));
        if(e.presentation==SimEvent::Presentation::MotionFinished)
            event.set("presentation",Json::string("motionFinished"));
        const auto other=e.a==entity?e.b:e.a;
        if(other.valid()&&other!=entity)event.set("other",Json::string(*entityTarget(other.packed())));
        events.push(std::move(event));
    }
    trace.set("captureEvents",std::move(events));
    trace.set("eventsSkipped",Json::number(int64_t(at.skippedEvents)));

    constexpr std::size_t scanLimit=4096, rowLimit=24;
    std::size_t first=r.commands.size();
    auto commands=Json::array();
    while(first>0&&r.commands.size()-first<scanLimit&&commands.size()<rowLimit) {
        const auto& command=r.commands[--first];
        const bool target=command.target==entity;
        const bool source=std::find(command.units.begin(),command.units.end(),entity)!=command.units.end();
        if(!source&&!target)continue;
        auto row=Json::object();
        row.set("index",Json::number(int64_t(first)));
        row.set("tick",Json::number(int64_t(command.tick)));
        row.set("type",Json::number(int64_t(command.type)));
        row.set("player",Json::number(int64_t(command.player)));
        row.set("role",Json::string(source&&target?"both":source?"source":"target"));
        LiveEdit edit;
        if(command.type==kLiveEditCommand&&decodeLiveEdit(command,edit)&&edit.entity==entity) {
            const char* op=nullptr;
            switch(edit.op) {
                case LiveEditOp::SetField: op="setField";break;
                case LiveEditOp::Remove: op="remove";break;
                case LiveEditOp::AddComponent: op="addComponent";break;
                case LiveEditOp::RemoveComponent: op="removeComponent";break;
                case LiveEditOp::SetComponent: op="setComponent";break;
                case LiveEditOp::Spawn: break; // No resulting handle in the command.
            }
            if(op)row.set("edit",Json::string(op));
            if(!edit.component.empty())row.set("component",Json::string(scrubText(edit.component,terms)));
            if(!edit.field.empty())row.set("field",Json::string(scrubText(edit.field,terms)));
        }
        commands.push(std::move(row));
    }
    std::reverse(commands.itemsMut().begin(),commands.itemsMut().end());
    trace.set("commands",std::move(commands));
    trace.set("commandsSkipped",Json::number(int64_t(first)));
    return trace;
}

// Human/agent readable manifest next to the replay. No paths beyond the
// logical content paths, no account or device identity.
inline std::string reproManifest(const Replay& r,FrameKey frame,std::optional<std::uint64_t> mapIndex,
                                 std::string_view replayFile,const ReproPoint* at=nullptr,
                                 std::optional<ReproSelection> selection={},std::span<const std::string> terms={}) {
    char checksum[24];
    std::snprintf(checksum,sizeof checksum,"%016llx",static_cast<unsigned long long>(r.finalChecksum));
    std::string s="{\n  \"schema\": 1,\n  \"kind\": \"aiverse-markup-repro\",\n";
    const auto quoted=[](std::string_view value){return Json::string(std::string(value)).dump(-1);};
    s+="  \"replay\": "+quoted(replayFile)+",\n";
    s+="  \"module\": "+quoted(r.module)+",\n  \"rules\": "+quoted(r.rulesPath)+",\n  \"map\": "+quoted(r.mapPath)+",\n";
    if(mapIndex)s+="  \"mapIndex\": "+std::to_string(*mapIndex)+",\n";
    s+="  \"seed\": "+std::to_string(r.seed)+",\n  \"tickRate\": "+std::to_string(r.tickRate)+",\n";
    s+="  \"tick\": "+std::to_string(r.endTick)+",\n  \"checksum\": \""+checksum+"\",\n";
    s+="  \"commands\": "+std::to_string(r.commands.size())+",\n";
    s+="  \"frame\": {\"epoch\": "+std::to_string(frame.epoch)+", \"serial\": "+std::to_string(frame.serial)+
       ", \"width\": "+std::to_string(frame.width)+", \"height\": "+std::to_string(frame.height)+"},\n";
    if(at&&selection) {
        const auto trace=reproEntityTrace(r,*at,*selection,terms);
        if(trace.isObject()) {
            s+="  \"entityTrace\": "+trace.dump(-1)+",\n";
            if(at->causes&&at->causes->entity.packed()==selection->packed)
                s+="  \"causalTrace\": "+at->causes->json(terms).dump(-1)+",\n";
        }
    }
    s+="  \"verify\": \"Replay to tick and compare checksum; the client replay slot fails with 'Replay checksum mismatch' otherwise.\"\n}\n";
    return s;
}

// Deterministic reproduction check used by tests and tools: a fresh
// simulation built by the caller from the same rules/map/seed replays the
// commands to the captured tick and must reach the captured checksum.
inline bool reproReaches(Simulation& fresh,const Replay& r) {
    if(fresh.tick()!=0||fresh.config().seed!=r.seed||fresh.tickRate()!=r.tickRate)return false;
    for(const auto& c:r.commands)fresh.inject(c);
    while(fresh.tick()<r.endTick)fresh.step();
    return fresh.tick()==r.endTick&&fresh.checksum()==r.finalChecksum;
}

} // namespace aiverse::markup
