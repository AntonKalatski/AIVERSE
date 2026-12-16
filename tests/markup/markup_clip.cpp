// MARKUP Stage 9A: short clip ring buffer and downscale.
#include "engine/markup/MarkupClip.h"
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace aiverse::markup;
static void check(bool ok,const char* why) {
    if(!ok){std::fprintf(stderr,"MARKUP clip: %s\n",why);std::abort();}
}

int main() {
    ClipSubmissions submissions;
    submissions.remember(37,99,1.);
    submissions.remember(38,100,1.05);
    const auto delayed=submissions.find(38);
    check(delayed&&delayed->tick==100&&delayed->seconds==1.05,"match submitted frame, not request");
    check(submissions.find(37)->tick==99,"same frame delivered after later submissions");
    submissions.remember(45,{},1.1);
    check(!submissions.find(37)&&!submissions.find(0)&&!submissions.find(39),"never invent a tick");
    check(!submissions.find(45)->tick,"unknown simulation state");
    submissions={};
    check(!submissions.find(38),"new request clears old submissions");
    // 4x2 -> factor 2 -> 2x1, box-averaged, opaque.
    std::vector<std::uint8_t> img(4*2*4,0);
    for(int y=0;y<2;++y)for(int x=0;x<4;++x){auto* p=img.data()+(y*4+x)*4;p[0]=std::uint8_t(x<2?100:200);p[1]=std::uint8_t(y*10);p[2]=7;p[3]=0;}
    check(!clipDownscale(img,4,2,8),"maxSide lower bound");
    std::vector<std::uint8_t> big(64*32*4,50);
    const auto d=clipDownscale(big,64,32,16);
    check(d&&d->width==16&&d->height==8&&d->rgba[3]==255&&d->rgba[0]==50,"downscale size and alpha");
    const auto same=clipDownscale(big,64,32,64);
    check(same&&same->width==64&&same->height==32,"never upscales");
    std::vector<std::uint8_t> grad(32*16*4,0);
    for(int x=0;x<32;++x)for(int y=0;y<16;++y)grad[(y*32+x)*4]=std::uint8_t(x<16?0:255);
    const auto g=clipDownscale(grad,32,16,16);
    check(g&&g->width==16&&g->rgba[0]==0&&g->rgba[15*4]==255,"box filter keeps edges");
    check(!clipDownscale(big,64,31,16),"size mismatch refused");
    std::vector<std::uint8_t> odd(33*17*4,0);
    odd[(33*17-1)*4]=255;
    const auto edge=clipDownscale(odd,33,17,16);
    check(edge&&edge->width==11&&edge->height==6&&edge->rgba[edge->rgba.size()-4]==43,"partial bottom/right box retained");
    std::vector<std::uint8_t> border(32*17*4,0);
    for(int y=0;y<17;++y)border[(y*32+31)*4]=200;
    const auto tail=clipDownscale(border,32,17,16);
    check(tail&&tail->width==16&&tail->height==9&&tail->rgba[tail->rgba.size()-4]==100,"odd bottom row retained");

    ClipRing::Limits limits;limits.seconds=1.0;limits.maxFrames=10;limits.maxBytes=10*16*8*4;limits.minInterval=.1;
    ClipRing ring(limits);
    auto frame=[&](std::uint64_t serial,double t){ClipFrame f=*d;f.serial=serial;f.seconds=t;f.tick=serial*2;return f;};
    check(ring.wants(0),"empty ring wants a frame");
    const double nan=std::numeric_limits<double>::quiet_NaN(),inf=std::numeric_limits<double>::infinity();
    check(!ring.wants(nan)&&!ring.wants(inf)&&!ring.wants(-1),"invalid sample clock refused");
    check(!ring.push(frame(1,nan))&&!ring.push(frame(1,inf))&&!ring.push(frame(1,-1)),"invalid timestamp refused even when empty");
    auto disabledLimits=limits;disabledLimits.maxFrames=0;
    ClipRing disabled(disabledLimits);
    check(!disabled.wants(0)&&!disabled.push(frame(1,0)),"disabled ring does not admit frames");
    check(ring.push(frame(1,0)),"push");
    check(!ring.wants(.05)&&ring.wants(.1),"sampling interval");
    check(!ring.push(frame(1,.2))&&!ring.push(frame(2,-1)),"monotonic serial and time");
    for(std::uint64_t i=2;i<=20;++i)check(ring.push(frame(i,double(i)*.1)),"push sequence");
    check(ring.size()<=10&&ring.at(ring.size()-1)->serial==20,"frame cap keeps newest");
    check(ring.at(ring.size()-1)->seconds-ring.at(0)->seconds<=1.0,"time window");
    check(ring.bytes()<=limits.maxBytes&&ring.bytes()==ring.size()*d->rgba.size(),"byte accounting");
    const auto k=ring.key(0,9);
    check(k&&k->epoch==9&&k->serial==ring.at(0)->serial&&k->width==16&&k->height==8,"annotation key");
    check(!ring.key(0,0)&&!ring.key(99,9),"invalid key");
    ClipFrame bad=frame(30,5);bad.rgba.pop_back();
    check(!ring.push(bad),"malformed frame refused");
    ClipRing::Limits tight=limits;tight.maxBytes=2*d->rgba.size();
    ClipRing budget(tight);
    check(budget.push(frame(1,0))&&budget.push(frame(2,.1))&&budget.push(frame(3,.2)),"tight budget push");
    check(budget.size()==2&&budget.bytes()==tight.maxBytes&&budget.at(0)->serial==2,"evict oldest within byte budget");
    ring.clear();
    check(ring.size()==0&&ring.bytes()==0,"clear");
    std::puts("markup_clip: all checks passed");
    return 0;
}
