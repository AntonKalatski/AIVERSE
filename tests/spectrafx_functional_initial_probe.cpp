// Small, independent probe for the exact initial field from issue #340.
// This intentionally does not replace the full functional-volume acceptance.
#include "engine/fx/SpectraFunctionalVolume.h"
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace aiverse::spectra::functional;

int main(){
    Definition d;
    Part p;
    p.center={0,0,0};p.radius={1,1,1};
    p.start=1;p.duration=2;p.period=3;p.density=2;p.temperature=3;p.emission={4,2,1};
    p.strength={0,1,0,.5f};d.parts[d.count++]=p;
    const bool partValid=p.valid();
    const bool storedPartValid=d.parts[0].valid();
    const bool definitionValid=d.valid();
    std::printf("part=%d storedPart=%d definition=%d count=%zu start=%a duration=%a period=%a\n",
        int(partValid),int(storedPartValid),int(definitionValid),d.count,
        double(d.parts[0].start),double(d.parts[0].duration),double(d.parts[0].period));
    Field f;
    const bool compiled=f.compile(d);
    std::printf("compile=%d ready=%d\n",int(compiled),int(f.ready()));
    if(!partValid||!storedPartValid||!definitionValid||!compiled||!f.ready())return 1;
    struct Case {float seconds;float density;};
    for(const auto test:{Case{0,0},Case{1,0},Case{2,2},Case{3,0},Case{3.5f,0},Case{5,2}}){
        Sample s;
        s.density=std::numeric_limits<float>::quiet_NaN();
        const bool ok=f.sample({},test.seconds,0,s);
        float age=-1;
        const bool active=p.age(test.seconds,age);
        std::printf("t=%a active=%d age=%a sample=%d density=%a expected=%a\n",
            double(test.seconds),int(active),double(age),int(ok),double(s.density),double(test.density));
        if(!ok||s.density!=test.density)return 2;
    }
    return 0;
}
