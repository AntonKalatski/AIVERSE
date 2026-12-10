#include "engine/markup/MarkupAlphaStats.h"
#include <array>
#include <cstdlib>
#include <iostream>
using namespace aiverse::markup;
static unsigned count=0;
static void check(bool result) {
    if(!result){std::cerr<<"MARKUP UI alpha check "<<count+1<<" failed\n";std::abort();}
    ++count;
}
int main() {
    const std::array<std::uint8_t,24> rgba{255,0,0,0, 0,0,0,128, 1,2,3,255,
                                           12,13,14,1, 200,100,20,254, 0,0,0,0};
    auto alpha=decodeUiAlpha(3,2,rgba);
    check(alpha&&*alpha==std::vector<std::uint8_t>({0,128,255,1,254,0}));
    check(!decodeUiAlpha(0,2,rgba));
    check(!decodeUiAlpha(3,0,rgba));
    check(!decodeUiAlpha(3,2,std::span<const std::uint8_t>(rgba).first(23)));
    check(!decodeUiAlpha(UINT32_MAX,UINT32_MAX,rgba));
    check(validUiAlphaSize(1920,1200));
    check(!validUiAlphaSize(1920,1201));
    std::uint64_t budget=9;
    auto whole=inspectUiAlpha(3,2,*alpha,0,0,3,2,budget);
    check(whole&&whole->pixels==6&&whole->partial==3&&whole->opaque==1);
    check(whole->alphaSum==638&&whole->maxAlpha==255&&budget==3);
    auto bottom=inspectUiAlpha(3,2,*alpha,0,1,3,2,budget);
    check(bottom&&bottom->pixels==3&&bottom->partial==2&&bottom->opaque==0);
    check(bottom->alphaSum==255&&bottom->maxAlpha==254&&budget==0);
    check(!inspectUiAlpha(3,2,*alpha,0,0,1,1,budget)&&budget==0);
    budget=10;
    check(!inspectUiAlpha(3,2,*alpha,0,0,4,2,budget)&&budget==10);
    check(!inspectUiAlpha(3,2,*alpha,2,0,1,2,budget)&&budget==10);
    check(!inspectUiAlpha(3,2,*alpha,1,1,1,2,budget)&&budget==10);
    check(!inspectUiAlpha(3,2,std::span<const std::uint8_t>(*alpha).first(5),0,0,1,1,budget));
    auto zero=inspectUiAlpha(3,2,*alpha,0,0,1,1,budget);
    check(zero&&zero->pixels==1&&zero->partial==0&&zero->opaque==0&&zero->maxAlpha==0);
    auto solid=inspectUiAlpha(3,2,*alpha,2,0,3,1,budget);
    check(solid&&solid->opaque==1&&solid->partial==0&&solid->alphaSum==255);
    std::cout<<"MARKUP UI alpha: "<<count<<" checks passed\n";
}
