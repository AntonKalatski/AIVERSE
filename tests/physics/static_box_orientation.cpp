#include "engine/physics/StaticBoxBatch.h"
#include <iostream>
#include <stdexcept>
#include <limits>
using namespace aiverse::physics;
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
int main(){
    const double c=std::sqrt(.5);
    StaticBoxInput rail{{0,1,0},{2,.1,.25},{{{c,c,0},{-c,c,0},{0,0,1}}}};
    std::vector<StaticBoxBody> p;
    check(prepareStaticBoxes({}, {rail},p),"inclined rail");
    check(std::abs(p[0].rotation[2]-std::sin(std::acos(-1.)/8))<1e-6&&std::abs(p[0].rotation[3]-std::cos(std::acos(-1.)/8))<1e-6,"positive Z rotation");
    auto half=rail;half.axes={{{-1,0,0},{0,-1,0},{0,0,1}}};
    check(prepareStaticBoxes({}, {half},p)&&std::abs(p[0].rotation[2]-1)<1e-6&&std::abs(p[0].rotation[3])<1e-6,"half turn");
    auto parallel=rail;parallel.centerM={-.5*c,1+.5*c,0};
    check(prepareStaticBoxes({}, {rail,parallel},p),"separate OBBs with overlapping AABBs");
    parallel.centerM={-.1*c,1+.1*c,0};
    check(!prepareStaticBoxes({}, {rail,parallel},p),"overlap rejected");
    parallel.centerM={-.2*c,1+.2*c,0};
    check(prepareStaticBoxes({}, {rail,parallel},p),"shared face");
    const auto before=p;
    auto bad=rail;bad.axes[0][0]*=-1;
    check(!prepareStaticBoxes({}, {bad},p)&&p[0].rotation==before[0].rotation,"skew transactional");
    bad=rail;bad.axes[2][2]=-1;
    check(!prepareStaticBoxes({}, {bad},p),"reflection");
    bad=rail;bad.axes[0][0]=std::numeric_limits<double>::quiet_NaN();
    check(!prepareStaticBoxes({}, {bad},p),"nonfinite");
    check(!prepareStaticBoxes({100000,0,0},{rail},p),"world corner limit");
    StaticBoxInput old{{0,0,0},{1,1,1}};
    check(prepareStaticBoxes({}, {old},p)&&p[0].rotation==std::array<float,4>{0,0,0,1},"legacy identity");
    std::cout<<"PASS rigid frame, quaternion, SAT, shared face, bounds and legacy identity\n";
}
