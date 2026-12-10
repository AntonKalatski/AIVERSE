#include "engine/physics/StaticBoxBatch.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

using namespace aiverse::physics;
struct FakeScene {
    std::map<std::uint32_t,StaticBoxBody> live;
    std::vector<std::uint32_t> removed;
    std::uint32_t next=1, attempts=0, failAt=0, throwAt=0;
    std::size_t limit=8;
};
struct Backend {
    FakeScene& s;
    std::size_t bodyCount() const { return s.live.size(); }
    std::size_t maxBodies() const { return s.limit; }
    std::uint32_t createStatic(const StaticBoxBody& d,std::uint32_t owner) {
        assert(owner==42);
        ++s.attempts;
        if (s.attempts==s.throwAt) throw std::runtime_error("injected create error");
        if (s.attempts==s.failAt) return 0;
        auto h=s.next++; s.live.emplace(h,d); return h;
    }
    bool destroy(std::uint32_t h) { s.removed.push_back(h); return s.live.erase(h)!=0; }
};
const std::vector<StaticBoxInput> boxes={{{1.5,.5,0},{.5,.5,.5}},{{.5,.5,0},{.5,.5,.5}}};
int main() {
    {
        std::vector<StaticBoxBody> p;
        assert(prepareStaticBoxes({10,2,-5},boxes,p));
        assert(p.size()==2 && p[0].position[0]==10.5f && p[0].position[1]==2.5f && p[0].position[2]==-5);
        const auto before=p;
        auto bad=boxes; bad[1].centerM[0]=1.25;
        assert(!prepareStaticBoxes({},bad,p) && p.size()==before.size() && p[0].position==before[0].position);
        bad=boxes; bad[0].halfExtentsM[0]=.004;
        assert(!prepareStaticBoxes({},bad,p));
        bad=boxes; bad[0].centerM[0]=std::numeric_limits<double>::quiet_NaN();
        assert(!prepareStaticBoxes({},bad,p));
        bad=boxes; bad[0].centerM[0]=.003;
        assert(!prepareStaticBoxes({90000,0,0},bad,p));
        assert(!prepareStaticBoxes({},std::vector<StaticBoxInput>(4097),p));
        std::cout << "PASS preflight, precision, bounds, overlap and budget\n";
    }
    {
        FakeScene s; s.limit=1; StaticBoxBatch b{Backend{s}};
        assert(!b.attach({},boxes,42) && s.attempts==0);
        assert(!b.attach({},boxes,0) && s.attempts==0);
        s.limit=8; s.failAt=2;
        assert(!b.attach({},boxes,42) && s.live.empty() && b.handles().empty());
        assert((s.removed==std::vector<std::uint32_t>{1}));
        s.failAt=0; s.throwAt=4;
        bool thrown=false; try { b.attach({},boxes,42); } catch (const std::runtime_error&) { thrown=true; }
        assert(thrown && s.live.empty() && b.handles().empty());
        std::cout << "PASS capacity and transaction rollback\n";
    }
    {
        FakeScene s;
        {
            StaticBoxBatch b{Backend{s}};
            assert(b.attach({},boxes,42));
            assert(!b.attach({},boxes,42) && s.live.size()==2);
            assert(s.live.at(b.handles()[0]).position[0]==.5f);
            b.detach(); assert(s.live.empty());
            assert((s.removed==std::vector<std::uint32_t>{2,1}));
            b.detach(); assert(s.removed.size()==2);
            assert(b.attach({},boxes,42));
        }
        assert(s.live.empty() && (s.removed==std::vector<std::uint32_t>{2,1,4,3}));
        std::cout << "PASS stable order, detach, reattach and scoped lifetime\n";
    }
}
