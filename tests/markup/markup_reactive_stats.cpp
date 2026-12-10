#include "engine/markup/MarkupAlphaStats.h"
#include <cstdlib>
#include <iostream>

using namespace aiverse::markup;
static unsigned count=0;
static void check(bool result) {
    if(!result){std::cerr<<"MARKUP reactive check "<<count+1<<" failed\n";std::abort();}
    ++count;
}
int main() {
    // Red is a reactive weight; alpha is deliberately different.
    const std::vector<std::uint8_t> rgba={0,1,2,255,64,3,4,0,255,5,6,128,128,7,8,1};
    auto r=decodeUnorm8Channel(2,2,rgba,0);
    auto a=decodeUiAlpha(2,2,rgba);
    check(r&&a&&(*r==std::vector<std::uint8_t>{0,64,255,128}));
    check((*a==std::vector<std::uint8_t>{255,0,128,1}));
    check(!decodeUnorm8Channel(2,2,rgba,4));
    check(!decodeUnorm8Channel(2,3,rgba,0));
    check(!decodeUnorm8Channel(0,2,rgba,0));
    check(!decodeUnorm8Channel(0xffffffffu,0xffffffffu,rgba,0));
    std::uint64_t budget=5;
    auto s=inspectUnorm8Region(2,2,*r,0,0,2,2,budget);
    check(s&&s->pixels==4&&s->intermediate==2&&s->saturated==1&&s->sum==447&&s->maxValue==255);
    check(budget==1);
    check(!inspectUnorm8Region(2,2,*r,0,0,2,1,budget)&&budget==1);
    check(!inspectUnorm8Region(2,2,*r,0,0,3,1,budget)&&budget==1);
    check(!inspectUnorm8Region(2,2,*r,1,0,1,1,budget)&&budget==1);
    check(!inspectUnorm8Region(2,3,*r,0,0,1,1,budget)&&budget==1);
    auto z=inspectUnorm8Region(2,2,*r,0,0,1,1,budget);
    check(z&&z->pixels==1&&z->sum==0&&z->maxValue==0&&budget==0);
    budget=4;
    auto u=inspectUiAlpha(2,2,*a,0,0,2,2,budget);
    check(u&&u->partial==2&&u->opaque==1&&u->alphaSum==384&&u->maxAlpha==255&&budget==0);
    std::cout<<"MARKUP reactive statistics: "<<count<<" checks passed\n";
}
