#include "engine/physics/StaticBoxBindings.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>

using namespace aiverse::physics;
struct FakeScene {
    std::map<std::uint32_t,std::uint32_t> live;
    std::uint32_t next=1, attempts=0, failAt=0;
    std::size_t limit=8;
};
struct Backend {
    FakeScene& s;
    std::size_t bodyCount() const {return s.live.size();}
    std::size_t maxBodies() const {return s.limit;}
    std::uint32_t createStatic(const StaticBoxBody&,std::uint32_t owner) {
        if(++s.attempts==s.failAt)return 0;
        const auto h=s.next++;s.live.emplace(h,owner);return h;
    }
    bool destroy(std::uint32_t h) {return s.live.erase(h)!=0;}
};
const std::vector<StaticBoxInput> boxes={{{.5,.5,0},{.5,.5,.5}},{{1.5,.5,0},{.5,.5,.5}}};
int main() {
    FakeScene s;
    bool available=true;
    auto resolve=[&](const StaticBoxAssetRef& a)->const std::vector<StaticBoxInput>* {
        return available&&a.assetId==7?&boxes:nullptr;
    };
    StaticBoxDesired a{0,{7,1,{}},10};
    StaticBoxDesired b{1,{7,1,{5,0,0}},11};
    {
        StaticBoxBindings bindings{Backend{s}};
        auto r=bindings.sync({b,a},resolve);
        assert(r.inputValid&&r.attached==2&&r.failed==0&&s.live.size()==4);
        assert(bindings.owner(1)==a&&bindings.owner(3)==b);
        r=bindings.sync({a,b},resolve);
        assert(r.attached==0&&r.removed==0&&s.attempts==4);
        a.entityKey=std::uint64_t{1}<<32; // same index, next generation
        r=bindings.sync({a,b},resolve);
        assert(r.removed==1&&r.attached==1&&!bindings.owner(1)&&bindings.owner(5)==a);
        r=bindings.sync({a},resolve);
        assert(r.removed==1&&bindings.size()==1&&!bindings.owner(3));
        std::cout << "PASS generation reuse, order, unchanged and removal\n";
        a.asset.revision=2;
        s.failAt=s.attempts+2;
        r=bindings.sync({a},resolve);
        assert(r.removed==1&&r.failed==1&&s.live.empty()&&!bindings.owner(5));
        s.failAt=0;
        r=bindings.sync({a},resolve);
        assert(r.attached==1&&s.live.size()==2);
        available=false;
        r=bindings.sync({a},resolve);
        assert(r.removed==1&&r.failed==1&&s.live.empty());
        available=true;
        r=bindings.sync({a},resolve);assert(r.attached==1);
        b.ownerToken=a.ownerToken;
        r=bindings.sync({a,b},resolve);
        assert(!r.inputValid&&r.removed==1&&s.live.empty());
        std::cout << "PASS changed revision, failure rollback, missing assets and duplicate tokens\n";
        b.ownerToken=11;
        r=bindings.sync({a,b},resolve);assert(r.attached==2);
        bindings.clear();assert(s.live.empty()&&bindings.size()==0);
        r=bindings.sync({a},resolve);assert(r.attached==1);
    }
    assert(s.live.empty());
    std::cout << "PASS explicit reset and scope teardown\n";
}
