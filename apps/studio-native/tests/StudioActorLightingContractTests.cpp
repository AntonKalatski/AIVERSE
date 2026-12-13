#include "apps/studio-native/StudioActorLightingContract.h"
#include "tests/TestCheck.h"
#include <iostream>
using namespace aiverse::studio;
int main() {
    AIVERSE_TEST_CHECK(validActorLightingChange("studio.lightingSet","time",.5,true,false,{},false));
    AIVERSE_TEST_CHECK(!validActorLightingChange("studio.lightingSet","time",1.5,true,false,{},false));
    AIVERSE_TEST_CHECK(!validActorLightingChange("studio.lightingSet","name",.5,true,false,{},false));
    AIVERSE_TEST_CHECK(validActorLightingChange("studio.lightUpdate","name",0,false,true,"Sun",false));
    AIVERSE_TEST_CHECK(validActorLightingChange("studio.lightUpdate","nightOnly",0,false,false,{},true));
    AIVERSE_TEST_CHECK(!validActorLightingChange("studio.lightUpdate","deleteAll",0,false,false,{},true));
    AIVERSE_TEST_CHECK(!validActorLightingChange("someArbitraryOp","x",0,true,false,{},false));
    std::cout << "Studio actor lighting authorization PASS\n";
}
