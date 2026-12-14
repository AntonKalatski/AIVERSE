#include "apps/studio-native/StudioBackgroundPointer.h"
#include <cstdio>
#include <cstdlib>
using aiverse::studio::StudioBackgroundPointer;
static int failures=0;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#x);++failures;}}while(0)
int main(){
    const std::uintptr_t a=0x10,b=0x20;
    {   // background press: owned while held and briefly after release
        StudioBackgroundPointer p;
        p.press(a,false,1.0);
        CHECK(p.owns(a,1.0));
        CHECK(p.owns(a,20.0));
        CHECK(!p.owns(b,1.0));
        p.release(a,21.0);
        CHECK(p.owns(a,21.5));
        CHECK(!p.owns(a,21.0+StudioBackgroundPointer::Grace+0.01));
    }
    {   // foreground press never grants background ownership
        StudioBackgroundPointer p;
        p.press(a,true,1.0);
        CHECK(!p.owns(a,1.0));
        p.release(a,1.1);
        CHECK(!p.owns(a,1.2));
    }
    {   // a later foreground press in another view ends the background gesture
        StudioBackgroundPointer p;
        p.press(a,false,1.0);
        p.press(b,true,1.1);
        CHECK(!p.owns(a,1.1));
        CHECK(!p.owns(b,1.1));
    }
    {   // window became key: the normal focus rule takes over
        StudioBackgroundPointer p;
        p.press(a,false,1.0);
        p.cancel(a);
        CHECK(!p.owns(a,1.0));
    }
    {   // a stuck held state expires; a release from another view is ignored
        StudioBackgroundPointer p;
        p.press(a,false,0.0);
        p.release(b,0.1);
        CHECK(p.owns(a,0.2));
        CHECK(!p.owns(a,StudioBackgroundPointer::MaxHeld+0.1));
        CHECK(!p.owns(0,0.0));
    }
    if(failures)return EXIT_FAILURE;
    std::puts("studio_background_pointer: all checks passed");
    return EXIT_SUCCESS;
}
