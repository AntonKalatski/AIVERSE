// Walk start override parsing (--start, web ?start=): apps/renderbench/WalkStart.h.
#include "apps/renderbench/WalkStart.h"
#include <cassert>
#include <cstdio>
#include <stdexcept>
#include <string>

static bool rejects(const std::string& text){
    try{(void)aiverse::bench::parseWalkStart(text);}catch(const std::runtime_error&){return true;}
    return false;
}

int main(){
    using aiverse::bench::parseWalkStart;
    const auto a=parseWalkStart("1.5,0.05,-7.2");
    assert(a.size()==3&&a[0]==1.5&&a[1]==0.05&&a[2]==-7.2);
    const auto b=parseWalkStart("0,0,3,180,-10");
    assert(b.size()==5&&b[3]==180&&b[4]==-10);
    assert(parseWalkStart("1,2,3,90").size()==4);
    for(const char* bad:{"","1,2","1,2,3,4,5,6","1,,3","1,2,3,","a,b,c","1,2,nan","1,2,inf","1 ,2,3x"})
        assert(rejects(bad));
    using aiverse::bench::resolveWalkStart;using aiverse::bench::isWalkPoseName;
    const aiverse::bench::WalkPoses poses={{"door",{1,0,2,90,-5}},{"yard-1",{4,0,8}},{"bad",{1,2}}};
    assert(resolveWalkStart("door",poses)[3]==90);
    assert(resolveWalkStart("yard-1",poses).size()==3);
    assert(resolveWalkStart("1,2,3",poses)[2]==3);   // numbers still work with poses present
    assert(isWalkPoseName("_a")&&!isWalkPoseName("1a")&&!isWalkPoseName("-1,2,3")&&!isWalkPoseName("a b"));
    for(const char* bad:{"missing","bad"}){bool threw=false;try{(void)resolveWalkStart(bad,poses);}catch(const std::runtime_error& e){threw=true;
        if(std::string(bad)=="missing")assert(std::string(e.what()).find("have: door, yard-1, bad")!=std::string::npos);}assert(threw);}
    std::puts("walk start parsing passed");
    return 0;
}
