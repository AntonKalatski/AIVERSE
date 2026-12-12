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
    std::puts("walk start parsing passed");
    return 0;
}
