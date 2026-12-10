#include "engine/spatial/GpuQueryTypes.h"
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace aiverse::spatial;

static void check(bool result) {
    if (!result) {
        std::cerr << "SPATIUM GPU contract failure\n";
        std::exit(1);
    }
}
int main() {
    GpuQueryParams p{};
    p.info[0]=65;
    p.box={{-1,-1,-1,0},{1,1,1,0}};
    check(validGpuQuery(p));
    const GpuBounds inside{{0,0,0,0},{.5f,.5f,.5f,0}};
    const GpuBounds touch{{1,0,0,0},{2,1,1,0}};
    const GpuBounds outside{{2,0,0,0},{3,1,1,0}};
    const GpuBounds invalid{{2,0,0,0},{1,1,1,0}};
    check(gpuQueryVisible(inside,p));
    check(gpuQueryVisible(touch,p));
    check(!gpuQueryVisible(outside,p));
    check(!validGpuBounds(invalid)&&gpuQueryVisible(invalid,p));

    p.info[1]=uint32_t(QueryMode::Frustum);
    p.info[2]=6;
    p.planes={{{1,0,0,1},{-1,0,0,1},{0,1,0,1},
               {0,-1,0,1},{0,0,1,1},{0,0,-1,1}}};
    check(validGpuQuery(p));
    check(gpuQueryVisible(inside,p)&&gpuQueryVisible(touch,p));
    check(!gpuQueryVisible(outside,p));
    check(gpuQueryVisible(invalid,p));
    GpuBounds nearEdge{{1.0000001f,0,0,0},{2,1,1,0}};
    check(gpuQueryVisible(nearEdge,p)); // conservative rounding margin
    auto nan=inside;
    nan.lo[0]=std::numeric_limits<float>::quiet_NaN();
    check(!validGpuBounds(nan)&&gpuQueryVisible(nan,p));
    p.planes[0]={0,0,0,1};
    check(!validGpuQuery(p));
    p.planes[0]={1,0,0,1};
    p.info[2]=7;
    check(!validGpuQuery(p));
    p.info[2]=6;
    p.info[0]=kMaxGpuQueryEntries+1;
    check(!validGpuQuery(p));
    p.info[0]=0;
    check(validGpuQuery(p));
    std::cout << "SPATIUM GPU packet and CPU presentation oracle PASS\n";
}
