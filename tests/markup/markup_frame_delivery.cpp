#include "apps/studio-native/StudioMarkupFrameDelivery.h"
#include <cstdlib>
#include <iostream>
using aiverse::studio::StudioMarkupFrameDelivery;
int main() {
    unsigned count=0;
    const auto check=[&](bool ok){if(!ok)std::abort();++count;};
    StudioMarkupFrameDelivery delivery;
    const aiverse::markup::FrameKey before{1,1,640,480},after{1,2,640,480};
    check(!delivery.matches(1,"lease",before));
    check(!delivery.record(0,"lease",before));
    check(!delivery.record(1,"",before));
    check(!delivery.record(1,"lease",{}));
    check(delivery.record(1,"lease",before));
    check(delivery.matches(1,"lease",before));
    check(!delivery.matches(2,"lease",before));
    check(!delivery.matches(1,"other",before));
    check(!delivery.matches(1,"lease",after));
    check(delivery.record(1,"lease",after));
    check(!delivery.matches(1,"lease",before));
    check(delivery.matches(1,"lease",after));
    delivery.clear();
    check(!delivery.matches(1,"lease",after));
    check(delivery.record(1,"lease",after));
    check(!delivery.record(1,std::string(49,'x'),after));
    check(!delivery.matches(1,"lease",after));
    std::cout<<"MARKUP frame delivery: "<<count<<" checks passed\n";
}
