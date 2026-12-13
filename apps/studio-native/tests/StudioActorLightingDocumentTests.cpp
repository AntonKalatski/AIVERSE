#include "apps/studio-native/StudioActorLightingDocument.h"
#include "tests/TestCheck.h"
#include <iostream>

using namespace aiverse;
using namespace aiverse::studio;
int main() {
    Json doc=Json::parse(R"({"name":"FPS Arena","colliders":[],"spawns":[[1,2,3]]})");
    AIVERSE_TEST_CHECK(actorLightingView(doc)["lights"].size()==0);
    doc=editActorLighting(doc,"studio.lightAdd",Json::object());
    AIVERSE_TEST_CHECK(doc["lights"].size()==1);
    AIVERSE_TEST_CHECK(doc["lights"][0]["x"].toDouble()==0 && doc["lights"][0]["z"].toDouble()==0);
    const Json placed=editActorLighting(doc,"studio.lightAdd",Json::parse(R"({"x":-3.5,"z":12.5})"));
    AIVERSE_TEST_CHECK(placed["lights"][1]["x"].toDouble()==-3.5 && placed["lights"][1]["z"].toDouble()==12.5);
    for(const char* invalid:{R"({"x":"4"})",R"({"z":1000001})"}) {
        bool rejected=false;
        try { (void)editActorLighting(doc,"studio.lightAdd",Json::parse(invalid)); }
        catch(const std::runtime_error&) { rejected=true; }
        AIVERSE_TEST_CHECK(rejected);
    }
    AIVERSE_TEST_CHECK(doc["spawns"][0][0].toDouble()==1);
    Json p=Json::parse(R"({"index":0,"key":"intensity","value":3.5})");
    doc=editActorLighting(doc,"studio.lightUpdate",p);
    AIVERSE_TEST_CHECK(doc["lights"][0]["intensity"].toDouble()==3.5);
    for (const char* patch : {R"({"index":0,"key":"type","value":"spot"})",
                              R"({"index":0,"key":"pattern","value":"beacon"})",
                              R"({"index":0,"key":"rate","value":2.5})",
                              R"({"index":0,"key":"sweep","value":28})"})
        doc=editActorLighting(doc,"studio.lightUpdate",Json::parse(patch));
    const auto& beacon=doc["lights"][0];
    AIVERSE_TEST_CHECK(beacon.getStr("pattern")=="beacon" && beacon["rate"].toDouble()==2.5);
    AIVERSE_TEST_CHECK(beacon["sweep"].toDouble()==28 && beacon["intensity"].toDouble()==3.5);
    bool invalidRate=false;
    try { (void)editActorLighting(doc,"studio.lightUpdate",Json::parse(R"({"index":0,"key":"rate","value":-1})")); }
    catch (const std::exception&) { invalidRate=true; }
    AIVERSE_TEST_CHECK(invalidRate);
    doc=editActorLighting(doc,"studio.lightUpdate",Json::parse(R"({"index":0,"key":"color","value":[0.2,0.4,1]})"));
    doc=editActorLighting(doc,"studio.lightUpdate",Json::parse(R"({"index":0,"key":"halo","value":1.25})"));
    AIVERSE_TEST_CHECK(doc["lights"][0]["color"][1].toDouble()==.4 && doc["lights"][0]["halo"].toDouble()==1.25);
    for (const char* channels: {"[1,1]","[1,1,1,1]","[1,2,0]","[0,false,0]"})
        AIVERSE_TEST_CHECK(!validStudioLightProperty("color",Json::parse(channels)));
    Json scalar=Json::parse(R"({"key":"storm","value":0.45})");
    doc=editActorLighting(doc,"studio.lightingSet",scalar);
    AIVERSE_TEST_CHECK(doc["lighting"]["storm"].toDouble()==0.45);
    AIVERSE_TEST_CHECK(actorLightingView(doc)["lighting"]["storm"].toDouble()==0.45);
    doc=editActorLighting(doc,"studio.lightingSet",Json::parse(R"({"key":"preset","value":"cave"})"));
    AIVERSE_TEST_CHECK(doc["lighting"].getStr("preset")=="cave" && doc["lighting"]["storm"].toDouble()==0.45);
    doc=editActorLighting(doc,"studio.lightingSet",Json::parse(R"({"key":"preset","value":""})"));
    AIVERSE_TEST_CHECK(!doc["lighting"].has("preset") && doc["lighting"].has("storm"));
    doc=editActorLighting(doc,"studio.lightingSet",Json::parse(R"({"key":"sunVsmMode","value":"auto"})"));
    doc=editActorLighting(doc,"studio.lightingSet",Json::parse(R"({"key":"sunVsmPageJobs","value":16})"));
    AIVERSE_TEST_CHECK(doc["lighting"].getStr("sunVsmMode")=="auto"&&
        doc["lighting"].getInt("sunVsmPageJobs")==16&&doc["lighting"].has("storm"));
    for(const char* invalid:{R"({"key":"sunVsmMode","value":"unknown"})",
            R"({"key":"sunVsmPageJobs","value":2.5})",R"({"key":"sunVsmPageJobs","value":33})"}){
        bool failed=false;const Json old=doc;
        try{(void)editActorLighting(doc,"studio.lightingSet",Json::parse(invalid));}
        catch(const std::exception&){failed=true;}
        AIVERSE_TEST_CHECK(failed&&doc==old);
    }
    auto inherited=editActorLighting(doc,"studio.lightingSet",Json::parse(R"({"key":"remove","value":true})"));
    AIVERSE_TEST_CHECK(!inherited.has("lighting") && inherited["lights"]==doc["lights"]);
    auto weather=editActorLighting(doc,"studio.lightingSet",Json::parse(R"({"key":"weather","value":{"time":0,"clouds":0.3,"storm":0.2}})"));
    AIVERSE_TEST_CHECK(weather["lighting"]["storm"].toDouble()==.2 && weather["lighting"]["clouds"].toDouble()==.3);
    AIVERSE_TEST_CHECK(weather["lighting"]["dayLength"].isNumber() && weather["lighting"]["dayLength"].toDouble()==0);
    bool invalidWeather=false;
    try{(void)editActorLighting(doc,"studio.lightingSet",Json::parse(R"({"key":"weather","value":{"time":0,"clouds":2,"storm":0.2}})"));}
    catch(const std::exception&){invalidWeather=true;}
    AIVERSE_TEST_CHECK(invalidWeather);
    const Json before=doc;
    bool rejected=false;
    try { (void)editActorLighting(doc,"studio.lightingSet",Json::parse(R"({"key":"storm","value":2})")); }
    catch (const std::exception&) { rejected=true; }
    AIVERSE_TEST_CHECK(rejected && doc == before);
    rejected=false;
    try { (void)editActorLighting(doc,"studio.lightDelete",Json::parse(R"({"index":0.5})")); }
    catch (const std::exception&) { rejected=true; }
    AIVERSE_TEST_CHECK(rejected && doc == before);
    doc=editActorLighting(doc,"studio.lightDelete",Json::parse(R"({"index":0})"));
    AIVERSE_TEST_CHECK(doc["lights"].size()==0);
    std::cout << "Studio actor lighting serialization PASS\n";
}
