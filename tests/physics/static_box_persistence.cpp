#include "engine/physics/StaticBoxReference.h"
#include "engine/physics/StaticBoxRestoreBarrier.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>
#include <string>
#include <stdexcept>

using namespace aiverse::physics;
// Test double for the uint64 subset of Archive's little-endian contract.
struct Bytes {
    std::string data;
    std::size_t pos=0;
    bool write=true,good=true;
    bool writing() const{return write;}
    bool ok() const{return good;}
    void fail(){good=false;}
    void operator()(std::uint64_t& v){
        if(!good)return;
        if(write){for(unsigned i=0;i<8;++i)data.push_back(char((v>>(8*i))&255));return;}
        if(data.size()-pos<8){fail();return;}
        v=0;for(unsigned i=0;i<8;++i)v|=std::uint64_t(static_cast<unsigned char>(data[pos++]))<<(8*i);
    }
};
struct FakeBindings {
    struct Result {bool inputValid;unsigned failed;};
    unsigned clears=0,syncs=0;
    bool failure=false,throws=false;
    void beforeWorldReset(){++clears;}
    Result sync(int,int){++syncs;if(throws)throw std::runtime_error("injected");return {true,failure?1u:0u};}
};
int main(){
    StaticBoxAssetRef ref{7,9,{1.25,-2.5,-0.0}};
    Bytes out;transferStaticBoxRef(out,ref);
    assert(out.ok()&&out.data.size()==40&&static_cast<unsigned char>(out.data[0])==7&&static_cast<unsigned char>(out.data[8])==9);
    for(std::size_t i=32;i<40;++i)assert(out.data[i]==0);
    StaticBoxAssetRef dst{};Bytes in{out.data,0,false};transferStaticBoxRef(in,dst);
    assert(in.ok()&&dst==ref&&!std::signbit(dst.translationM[2]));
    Bytes reencoded;transferStaticBoxRef(reencoded,dst);assert(reencoded.data==out.data);
    std::cout<<"PASS v1 field order, exact round trip, canonical zero\n";
    for(std::size_t i=0;i<40;++i){Bytes cut{out.data.substr(0,i),0,false};auto before=dst;transferStaticBoxRef(cut,dst);assert(!cut.ok()&&dst==before);}
    for(auto invalid:{StaticBoxAssetRef{0,1,{}},StaticBoxAssetRef{1,0,{}},StaticBoxAssetRef{1,1,{100001,0,0}},StaticBoxAssetRef{1,1,{std::numeric_limits<double>::infinity(),0,0}},StaticBoxAssetRef{1,1,{std::numeric_limits<double>::quiet_NaN(),0,0}}}){Bytes b;transferStaticBoxRef(b,invalid);assert(!b.ok()&&b.data.empty());}
    auto malformed=out.data;malformed[39]=char(128);Bytes negative{malformed,0,false};auto before=dst;transferStaticBoxRef(negative,dst);assert(!negative.ok()&&dst==before);
    malformed=out.data;malformed[0]=0;Bytes zero{malformed,0,false};transferStaticBoxRef(zero,dst);assert(!zero.ok()&&dst==before);
    std::cout<<"PASS malformed input, all truncations, transactional read\n";
    FakeBindings bindings;StaticBoxRestoreBarrier barrier;
    assert(barrier.sync(1,bindings,0,0)&&bindings.clears==1);
    assert(barrier.sync(1,bindings,0,0)&&bindings.clears==1);
    assert(barrier.sync(2,bindings,0,0)&&bindings.clears==2);
    bindings.failure=true;assert(!barrier.sync(2,bindings,0,0)&&bindings.clears==3);
    bindings.failure=false;assert(barrier.sync(2,bindings,0,0)&&bindings.clears==4);
    bindings.throws=true;bool thrown=false;try{barrier.sync(2,bindings,0,0);}catch(const std::runtime_error&){thrown=true;}assert(thrown&&bindings.clears==5);
    bindings.throws=false;assert(barrier.sync(2,bindings,0,0)&&bindings.clears==6);
    barrier.invalidate(bindings);assert(bindings.clears==7);
    std::cout<<"PASS restore serial, failure cleanup, retry and explicit unload\n";
}
