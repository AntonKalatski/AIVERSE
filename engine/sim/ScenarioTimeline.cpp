#include "ScenarioTimeline.h"
#include "TimelinePrefix.h"
#include "engine/core/SnapshotDelta.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::timeline {
namespace {
using namespace lib::delta;
constexpr uint32_t magic = 0x31425441; // ATB1
constexpr size_t archiveLimit = 128u << 20;
constexpr size_t maxEntries = 100000;
void require(bool value, const char* reason) {
    if (!value) throw std::runtime_error(reason);
}
uint64_t digest(std::string_view data) {
    Hasher h;
    h.bytes(data.data(), data.size());
    return h.value();
}
RecordSet pages(const std::string& bytes) {
    RecordSet result;
    constexpr size_t page = 4096;
    for (size_t i=0; i<bytes.size(); i+=page)
        result.emplace(uint32_t(i/page), bytes.substr(i,page));
    return result;
}
std::string unpack(const std::string& base, const std::string& patch) {
    auto records=applyDelta(pages(base),patch);
    require(records.has_value(),"invalid checkpoint delta");
    std::string bytes;
    for (auto& [id,page]:*records) {
        require(id*uint64_t(4096)==bytes.size() && !page.empty() && page.size()<=4096,"invalid page order");
        bytes+=page;
    }
    return bytes;
}
bool matching(const Replay& r,const Simulation& s) {
    return s.setupComplete() && r.module==s.module().name() && r.seed==s.config().seed &&
           r.tickRate==s.tickRate() && r.inputDelay==s.config().inputDelayTicks;
}
} // namespace

void Cursor::seek(uint32_t to,uint32_t end) {
    require(to<=end,"tick outside recording");
    tick=to; remainder=0; paused=true;
}
void Cursor::advance(uint32_t ms,uint32_t rate,uint32_t end) {
    require(rate && rate<=100000 && speedPercent && speedPercent<=1600 && tick<=end,"invalid playback clock");
    if (paused) return;
    uint64_t elapsed=remainder+uint64_t(ms)*rate*speedPercent;
    tick+=uint32_t(std::min<uint64_t>(end-tick,elapsed/100000));
    remainder=elapsed%100000;
    if (tick==end) seek(end,end);
}

Branch::Branch(Factory factory,Options options,std::string name)
    : factory_(std::move(factory)), options_(options), name_(std::move(name)), live_(factory_()) {
    require(live_ && live_->setupComplete() && live_->tick()==0,"expected a fresh simulation");
    require(!name_.empty() && name_.size()<=128 && options.interval && options.fullEvery &&
            options.checkpointBytes && options.checkpointBytes<=archiveLimit,"invalid timeline options");
    replay_.module=live_->module().name();
    replay_.seed=live_->config().seed;
    replay_.tickRate=live_->tickRate();
    replay_.inputDelay=live_->config().inputDelayTicks;
    replay_.dataHash=options.contentHash;
    replay_.checksumInterval=1;
    replay_.finalChecksum=live_->checksum();
    replay_.checksums.emplace_back(0,replay_.finalChecksum);
    capture(true);
}

std::string Branch::materialize(size_t index) const {
    const auto& frame=frames_.at(index);
    if (!frame.delta) return frame.bytes;
    while (index && frames_[index].delta) --index;
    require(!frames_[index].delta,"missing checkpoint base");
    return unpack(frames_[index].bytes,frame.bytes);
}

void Branch::capture(bool forceFull) {
    live_->module().prepareSnapshot(*live_);
    auto bytes=live_->serialize();
    require(!bytes.empty(),"simulation does not support serialization");
    if (!forceFull && bytes.size()+sizeof(Frame)>options_.checkpointBytes) return;
    require(bytes.size()+sizeof(Frame)<=options_.checkpointBytes,"snapshot exceeds checkpoint budget");
    bool delta=false;
    if (!forceFull && !frames_.empty() && bytes.size()<=kDeltaMaxBytes) {
        size_t base=frames_.size()-1;
        while (base && frames_[base].delta) --base;
        if (frames_.size()-base<options_.fullEvery && frames_[base].bytes.size()<=kDeltaMaxBytes) {
            auto patch=encodeDelta(pages(frames_[base].bytes),pages(bytes));
            if (!patch.empty() && patch.size()<bytes.size() && retained_+sizeof(Frame)+patch.size()<=options_.checkpointBytes) {
                bytes=std::move(patch);
                delta=true;
            }
        }
    }
    // Never evict a base alone. Older positions remain reachable via the input log.
    while (retained_+sizeof(Frame)+bytes.size()>options_.checkpointBytes) {
        size_t count=0;
        do {
            retained_-=sizeof(Frame)+frames_[count++].bytes.size();
        } while (count<frames_.size() && frames_[count].delta);
        frames_.erase(frames_.begin(),frames_.begin()+count);
    }
    frames_.push_back({live_->tick(),live_->checksum(),delta,std::move(bytes)});
    retained_+=sizeof(Frame)+frames_.back().bytes.size();
}

bool Branch::step(std::vector<Command> inputs) {
    const uint32_t tick=live_->tick();
    require(tick<1000000 && inputs.size()<=maxEntries-replay_.commands.size(),"timeline input limit");
    for (auto& c:inputs) {
        require(c.tick==tick && c.units.size()<=4096 && c.args.size()<=4096 && !(c.flags&kCmdHasArgs),
                "invalid input tick or payload");
    }
    if (!live_->stepWithInput([&]{for (auto& c:inputs) live_->inject(c);})) return false;
    for (auto& c:inputs) {
        if (journal_.size()<maxEntries)
            journal_.push_back({tick,"input",std::to_string(c.type)});
        replay_.commands.push_back(std::move(c));
    }
    for (auto& event:live_->events()) if (journal_.size()<maxEntries)
        journal_.push_back({live_->tick(),"event",std::to_string(event.type)});
    replay_.endTick=live_->tick();
    replay_.finalChecksum=live_->checksum();
    replay_.checksums.emplace_back(replay_.endTick,replay_.finalChecksum);
    if (live_->tick()%options_.interval==0) capture(false);
    return true;
}

void Branch::verify(const Simulation& s) const {
    require(matching(replay_,s) && s.tick()<replay_.checksums.size(),"checkpoint context mismatch");
    const auto& expected=replay_.checksums[s.tick()];
    require(expected.first==s.tick(),"invalid checksum timeline");
}

std::unique_ptr<Simulation> Branch::at(uint32_t tick) const {
    require(tick<=replay_.endTick,"tick outside recording");
    auto staged=factory_();
    require(staged && staged->tick()==0 && matching(replay_,*staged),"different simulation setup");
    auto it=std::upper_bound(frames_.begin(),frames_.end(),tick,[](uint32_t t,const Frame& f){return t<f.tick;});
    if (it!=frames_.begin()) {
        --it;
        std::string reason;
        if (!staged->deserialize(materialize(size_t(it-frames_.begin())),&reason))
            throw std::runtime_error("checkpoint rejected: "+reason);
        require(staged->tick()==it->tick && staged->checksum()==it->checksum,"checkpoint state mismatch");
    }
    verify(*staged);
    require(staged->checksum()==replay_.checksums[staged->tick()].second,"initial state mismatch");
    auto cmd=std::lower_bound(replay_.commands.begin(),replay_.commands.end(),staged->tick(),
                              [](auto& c,uint32_t t){return c.tick<t;});
    while (staged->tick()<tick) {
        require(staged->stepWithInput([&]{
            while (cmd!=replay_.commands.end() && cmd->tick==staged->tick()) staged->inject(*cmd++);
        }),"simulation not ready for replay");
        require(staged->checksum()==replay_.checksums[staged->tick()].second,"replay diverged");
    }
    return staged;
}

Branch Branch::fork(uint32_t tick,std::string name) const {
    auto staged=at(tick);
    Branch child(factory_,options_,std::move(name));
    child.live_=std::move(staged);
    child.replay_.commands=inputPrefix(replay_.commands,tick,[](const auto& c){return c.tick;});
    child.replay_.checksums.assign(replay_.checksums.begin(),replay_.checksums.begin()+tick+1);
    child.replay_.endTick=tick;
    child.replay_.finalChecksum=child.replay_.checksums.back().second;
    for (const auto& e:journal_) if (e.tick<tick || (e.tick==tick && e.kind!="input")) child.journal_.push_back(e);
    child.frames_.clear(); child.retained_=0;
    child.capture(true);
    return child;
}

void Branch::note(uint32_t tick,std::string text,bool bookmark) {
    require(tick<=replay_.endTick && !text.empty() && text.size()<=1024 && journal_.size()<maxEntries,"invalid timeline note");
    journal_.push_back({tick,"note",std::move(text),bookmark});
}
std::optional<Entry> Branch::find(std::string_view query,uint32_t start) const {
    std::optional<Entry> result;
    for (auto& e:journal_) if (e.tick>=start && (!result || e.tick<result->tick) &&
        (e.text.find(query)!=std::string::npos || e.kind.find(query)!=std::string::npos)) result=e;
    return result;
}
std::optional<uint32_t> Branch::firstDifference(const Branch& b) const {
    require(replay_.dataHash==b.replay_.dataHash && matching(replay_,*b.live_),"different recording context");
    const auto end=std::min(replay_.endTick,b.replay_.endTick);
    for (uint32_t t=0;t<=end;++t) if (replay_.checksums[t]!=b.replay_.checksums[t]) return t;
    if (replay_.endTick!=b.replay_.endTick) return end+1;
    return {};
}

std::string Branch::encode() const {
    ByteWriter w;
    w.u32(magic); w.u32(1); w.str(name_); w.str(replay_.encode());
    w.u32(uint32_t(frames_.size()));
    for (auto& f:frames_) {w.u32(f.tick);w.u64(f.checksum);w.u8(f.delta);w.str(f.bytes);}
    w.u32(uint32_t(journal_.size()));
    for (auto& e:journal_) {w.u32(e.tick);w.str(e.kind);w.str(e.text);w.u8(e.bookmark);}
    require(w.buf.size()+8<=archiveLimit,"timeline archive too large");
    w.u64(digest({reinterpret_cast<const char*>(w.buf.data()),w.buf.size()}));
    return {reinterpret_cast<const char*>(w.buf.data()),w.buf.size()};
}

Branch Branch::decode(Factory factory,Options options,const std::string& bytes) {
    require(bytes.size()>=16 && bytes.size()<=archiveLimit,"invalid archive size");
    auto ptr=reinterpret_cast<const uint8_t*>(bytes.data());
    ByteReader r(ptr,bytes.size()-8),tail(ptr+bytes.size()-8,8);
    require(tail.u64()==digest(std::string_view(bytes).substr(0,bytes.size()-8)),"corrupt timeline");
    require(r.u32()==magic && r.u32()==1,"unknown timeline version");
    Branch b(std::move(factory),options,r.str());
    const auto tape=r.str();
    Replay replay;
    require(r.ok() && replay.decode(tape) && replay.dataHash==options.contentHash && matching(replay,*b.live_) &&
            replay.endTick<=1000000 && replay.commands.size()<=maxEntries && replay.checksums.size()==size_t(replay.endTick)+1 &&
            replay.checksums.front()==b.replay_.checksums.front() && replay.checksums.back().second==replay.finalChecksum &&
            replay.encode()==tape,"incompatible replay");
    for (size_t i=0;i<replay.checksums.size();++i) require(replay.checksums[i].first==i,"invalid tick sequence");
    uint32_t previous=0;
    for (auto& c:replay.commands) {
        require(c.tick>=previous && c.tick<replay.endTick,"invalid input order");
        previous=c.tick;
    }
    b.replay_=std::move(replay);
    b.frames_.clear(); b.retained_=0;
    // Validate every admitted input independently of the stored checkpoints.
    b.live_=b.at(b.replay_.endTick);
    const uint32_t n=r.u32();
    require(n && n<=b.replay_.endTick+1,"invalid checkpoint count");
    for (uint32_t i=0;i<n;++i) {
        uint32_t tick=r.u32(); uint64_t hash=r.u64(); auto delta=r.u8(); auto payload=r.str();
        require(r.ok() && delta<=1 && (i?tick>b.frames_.back().tick:!delta) && tick<=b.replay_.endTick &&
                hash==b.replay_.checksums[tick].second && !payload.empty(),"invalid checkpoint header");
        b.retained_+=sizeof(Frame)+payload.size();
        require(b.retained_<=options.checkpointBytes,"checkpoint budget exceeded");
        b.frames_.push_back({tick,hash,bool(delta),std::move(payload)});
        (void)b.at(tick);
    }
    auto count=r.u32();
    require(count<=maxEntries,"invalid journal count");
    for (uint32_t i=0;i<count;++i) {
        auto tick=r.u32(); auto kind=r.str(),text=r.str(); auto mark=r.u8();
        require(r.ok() && tick<=b.replay_.endTick && mark<=1 && text.size()<=1024 &&
                (kind=="note" || kind=="input" || kind=="event"),"invalid journal");
        b.journal_.push_back({tick,std::move(kind),std::move(text),bool(mark)});
    }
    require(r.ok() && r.atEnd(),"unexpected timeline bytes");
    return b;
}

std::future<bool> Branch::writeAsync(std::function<bool(const std::string&)> sink) const {
    return std::async(std::launch::async,[data=encode(),sink=std::move(sink)]{return sink(data);});
}
} // namespace aiverse::timeline
