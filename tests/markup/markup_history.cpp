#include "apps/studio-native/StudioMarkupHistory.h"
#include <chrono>
#include <cstdlib>
#include <iostream>
using aiverse::studio::StudioMarkupHistory;
namespace fs=std::filesystem;
static unsigned count=0;
static void check(bool result){if(!result){std::cerr<<"MARKUP history check "<<count+1<<" failed\n";std::abort();}++count;}
template<class F>static void rejects(F&& f){bool rejected=false;try{f();}catch(const std::runtime_error&){rejected=true;}check(rejected);}
int main(){
    const auto dir=fs::temp_directory_path()/("aiverse-markup-history-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(fs::create_directory(dir));
    struct Cleanup{fs::path dir;~Cleanup(){std::error_code ec;fs::remove_all(dir,ec);}}cleanup{dir};
    StudioMarkupHistory history(dir);
    // Header-shaped PNG fixture; the native writer supplies real PNG bytes.
    std::string png("\x89PNG\r\n\x1a\n",8);
    png.append("\0\0\0\x0dIHDR\0\0\0\x01\0\0\0\x01",16);png.resize(33,'\0');
    const StudioMarkupHistory::Record game{"game","Studio Game View\nDeveloper comment:\nFix this",png};
    const auto encoded=StudioMarkupHistory::encode(game);
    check(StudioMarkupHistory::decode(encoded).text==game.text);
    check(encoded.substr(0,8)=="AIVMARK1");
    check(StudioMarkupHistory::decode(encoded).finalPng.empty());
    auto finalPng=png;finalPng[19]=2;
    const StudioMarkupHistory::Record pair{"game","Verified outcome",png,finalPng};
    const auto pairBytes=StudioMarkupHistory::encode(pair);
    check(pairBytes.substr(0,8)=="AIVMARK2");
    const auto pairDecoded=StudioMarkupHistory::decode(pairBytes);
    check(pairDecoded.png==png&&pairDecoded.finalPng==finalPng&&pairDecoded.text==pair.text);
    rejects([&]{(void)StudioMarkupHistory::decode(pairBytes.substr(0,20));});
    rejects([&]{(void)StudioMarkupHistory::decode(pairBytes.substr(0,pairBytes.size()-1));});
    auto badPair=pairBytes;badPair[8]='S';rejects([&]{(void)StudioMarkupHistory::decode(badPair);});
    badPair=pairBytes;badPair.replace(17,4,4,'\0');rejects([&]{(void)StudioMarkupHistory::decode(badPair);});
    rejects([&]{(void)StudioMarkupHistory::encode({"scene","text",png,finalPng});});
    rejects([&]{(void)StudioMarkupHistory::encode({"game","text",png,"bad final"});});
    rejects([&]{(void)StudioMarkupHistory::decode(encoded.substr(0,encoded.size()-1));});
    auto bad=encoded;bad[0]='X';rejects([&]{(void)StudioMarkupHistory::decode(bad);});
    rejects([&]{(void)StudioMarkupHistory::encode({"other",game.text,png});});
    rejects([&]{(void)StudioMarkupHistory::encode({"game","",png});});
    rejects([&]{(void)StudioMarkupHistory::encode({"game","text","not PNG"});});
    check(history.list().empty());
    const auto id=history.save(game);
    check(StudioMarkupHistory::validId(id));
    check(history.save(game)==id);
    check(history.list().size()==1);
    check(history.list()[0].summary=="Fix this");
    StudioMarkupHistory reopened(dir);
    check(reopened.load(id).png==png);
    check(reopened.load(id).surface=="game");
    const auto pairId=reopened.save(pair);
    check(pairId!=id&&reopened.load(pairId).finalPng==finalPng);
    check(reopened.save(pair)==pairId);
    check(reopened.list().size()==2);
    const auto comparisonRows=reopened.list();
    check(std::any_of(comparisonRows.begin(),comparisonRows.end(),[&](const auto& row){return row.id==pairId&&row.comparison;}));
    check(std::any_of(comparisonRows.begin(),comparisonRows.end(),[&](const auto& row){return row.id==id&&!row.comparison;}));
    reopened.erase(pairId);check(reopened.list().size()==1);
    rejects([&]{(void)reopened.load("../outside");});
    rejects([&]{reopened.erase("../outside");});
    const auto scene=reopened.save({"scene","Scene comment",png});
    check(scene!=id&&reopened.list().size()==2);
    {std::ofstream f(dir/(scene+".mark"),std::ios::binary|std::ios::app);f<<"damage";}
    rejects([&]{(void)reopened.load(scene);});
    const auto rows=reopened.list();check(std::any_of(rows.begin(),rows.end(),[&](const auto& row){return row.id==scene&&row.surface=="invalid";}));
    reopened.erase(scene);check(reopened.list().size()==1);
    for(unsigned i=0;i<StudioMarkupHistory::MaxRecords-1;++i)reopened.save({"scene",std::to_string(i),png});
    check(reopened.list().size()==StudioMarkupHistory::MaxRecords);
    rejects([&]{(void)reopened.save({"scene","overflow",png});});
    reopened.erase(id);check(reopened.list().size()==StudioMarkupHistory::MaxRecords-1);
    check(StudioMarkupHistory::validId(reopened.save({"scene","after delete",png})));
    std::cout<<"MARKUP history: "<<count<<" checks passed\n";
}
