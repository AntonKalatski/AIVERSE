#include "apps/studio-native/StudioMarkupReviewedDraft.h"
#include <cstdlib>
#include <iostream>
using namespace aiverse::studio;
static unsigned count=0;
static void check(bool result) {
    if(!result){std::cerr<<"MARKUP reviewed draft check "<<count+1<<" failed\n";std::abort();}
    ++count;
}
int main() {
    StudioMarkupReviewedDraft<std::string> review;
    StudioMarkupReviewBinding b{"project","lease","preview",{1,2,640,480},0};
    check(b.valid());
    check(!review.available("1",b));
    check(!review.issue("",b,"request","draft"));
    check(review.issue("1",b,"request","draft"));
    check(review.available("1",b));
    auto taken=review.take("1",b);
    check(taken&&taken->request=="request"&&taken->draft=="draft");
    check(!review.take("1",b));
    for(unsigned i=0;i<7;++i) {
        auto stale=b;
        switch(i) {
        case 0: stale.project="other";break;
        case 1: stale.lease="other";break;
        case 2: stale.previewId="other";break;
        case 3: ++stale.frame.epoch;break;
        case 4: ++stale.frame.serial;break;
        case 5: ++stale.frame.width;break;
        case 6: ++stale.tick;break;
        }
        check(review.issue("2",b,"a","b"));
        check(!review.available("2",stale));
        check(!review.take("2",stale));
        check(!review.available("2",b));
    }
    check(review.issue("3",b,"old","old"));
    check(review.issue("4",b,"new","new"));
    check(!review.available("3",b));
    check(review.available("4",b));
    review.clear();
    check(!review.available("4",b));
    auto invalid=b;invalid.project.clear();
    check(!review.issue("5",invalid,"a","b"));
    check(!review.available("5",b));
    std::cout<<"MARKUP reviewed draft: "<<count<<" checks passed\n";
}
