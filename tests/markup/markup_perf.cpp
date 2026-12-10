#include "engine/markup/MarkupPerf.h"
#include <cstdlib>
#include <limits>
#include <iostream>
using namespace aiverse::markup;
static void check(bool ok){if(!ok)std::abort();}
int main(){
    ClipPerfCounters c;
    c.request();c.complete(4096,2.0,0.5,1024,true);
    c.request();c.complete(2048,1.0,0.25,512,false);
    c.request();c.timeout();c.request();c.reject();
    check(c.requested==4&&c.accepted==1&&c.rejected==2&&c.timedOut==1);
    check(c.peakReadbackBytes==4096&&c.peakRingBytes==1024);
    check(c.lastReadbackMs==1.0&&c.lastDownscaleMs==0.25&&c.peakDownscaleMs==0.5);
    c.complete(0,std::numeric_limits<double>::quiet_NaN(),-1,0,false);
    check(c.lastReadbackMs==1.0&&c.lastDownscaleMs==0.25);
    auto entries=perfAggregate({{"main",2.0},{"main",3.0},{"other",4.0},{"bad",-1}});
    check(entries.size()==2&&entries[0].label=="main"&&entries[0].ms==5.0);
    std::cout<<"markup_perf: clip diagnostics and render aggregation checks passed\n";
}
