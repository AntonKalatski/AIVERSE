// MARKUP Stage 7A: paint-over regions and text scrubbing before export.
#include "engine/markup/MarkupRedact.h"
#include "engine/markup/MarkupPerf.h"
#include "engine/markup/MarkupPixelPicking.h"
#include <cstdio>
#include <cstdlib>

using namespace aiverse::markup;
static void check(bool ok,const char* why) {
    if(!ok){std::fprintf(stderr,"MARKUP redact: %s\n",why);std::abort();}
}

int main() {
    Redactions r;
    check(r.addRect({{.75f,.5f},{.25f,0}}),"any corner order");
    check(!r.addRect({{.1f,.1f},{.1f,.5f}}),"degenerate refused");
    check(!r.addRect({{-.1f,.1f},{.2f,.5f}}),"outside image refused");
    for(int i=1;i<32;++i)check(r.addRect({{0,0},{.01f,.01f}}),"bounded");
    check(!r.addRect({{0,0},{.5f,.5f}}),"rect cap");
    r.clear();
    check(r.addRect({{.25f,0},{.75f,.5f}}),"rect");

    Image img{8,4,std::vector<std::uint8_t>(8*4*4,200)};
    applyRedactions(img,r.rects());
    int black=0;
    for(int y=0;y<4;++y)for(int x=0;x<8;++x) {
        const auto* p=img.rgba.data()+(y*8+x)*4;
        const bool inside=x>=2&&x<6&&y<2;
        check(inside==(p[0]==0&&p[1]==0&&p[2]==0&&p[3]==255),"exact cover");
        black+=inside;
    }
    check(black==8,"pixel count");
    Image odd{3,3,std::vector<std::uint8_t>(36,9)};
    applyRedactions(odd,std::vector<RedactRect>{{{.4f,.4f},{.5f,.5f}}});
    check(odd.rgba[(1*3+1)*4]==0,"partially touched pixel covered");

    check(r.setTerms(" Alice ,Project Nova,, ")&&r.terms().size()==2&&r.terms()[1]=="Project Nova","terms parsed");
    check(!r.setTerms("a"),"too-short term refused");
    r.clearRects();
    check(r.rects().empty()&&r.terms().size()==2,"new frame drops pixel masks but preserves text scrub terms");
    const std::string text="Alice saw it in project nova at /Users/alice/Games/x.json and C:\\Users\\a\\b.txt, "
                           "logs ~/aiverse/log.txt; mail alice@example.com; target material:1:2:3 "
                           "map maps/valley.json url https://example.com/home/page \\\\server\\share\\f";
    const auto out=scrubText(text,r.terms());
    check(out.find("Alice")==std::string::npos&&out.find("nova")==std::string::npos,"terms (case-insensitive)");
    check(out.find("/Users/")==std::string::npos&&out.find("C:\\")==std::string::npos&&
          out.find("~/")==std::string::npos&&out.find("\\\\server")==std::string::npos,"absolute paths");
    check(out.find("example.com;")==std::string::npos&&out.find("[email]")!=std::string::npos,"email");
    check(out.find("material:1:2:3")!=std::string::npos&&out.find("maps/valley.json")!=std::string::npos&&
          out.find("https://example.com/home/page")!=std::string::npos,"logical ids, content paths and URLs kept");
    check(scrubText("/home/x",{})=="[path]","path at start");
    check(scrubText("see file:///Users/alice/Games/x.json now",{})=="see file://[path] now","file URL path scrubbed");
    check(scrubText("FILE:///C:/Users/alice/x.json",{})=="FILE:///[path]","file URL drive path scrubbed");
    check(scrubText("<file:///home/alice/x>",{})=="<file://[path]>","file URL in brackets scrubbed");
    check(scrubText("url https://bot@example.com/repo",{})=="url https://bot@example.com/repo","URL authority is not an e-mail");
    check(scrubText("https://example.com/Users/alice",{})=="https://example.com/Users/alice","path inside a web URL kept");
    // Stage 8A performance frame: aggregation, caps, unavailable GPU.
    PerfFrame pf;pf.serial=77;pf.backend="Metal";pf.drawCalls=12;
    pf.cpu=perfAggregate({{"main.opaque",1.5},{"main.opaque",.5},{"post",2.0},{"bad\"label",-1}});
    check(pf.cpu.size()==2&&pf.cpu[0].label=="main.opaque"&&pf.cpu[0].ms==2.0&&pf.cpu[1].label=="post","cpu aggregate");
    std::vector<PerfEntry> many;
    for(int i=0;i<100;++i)many.push_back({"p"+std::to_string(i),double(i)});
    const auto capped=perfAggregate(many);
    check(capped.size()==PerfFrame::MaxEntries&&capped.front().label=="p99","cap keeps most expensive");
    check(perfLabel(nullptr)=="unnamed"&&perfLabel(std::string(100,'x').c_str()).size()==PerfFrame::MaxLabel,"labels bounded");
    auto rep=perfReport(pf);
    check(rep.find("serial 77, Metal")!=std::string::npos&&rep.find("draw calls 12")!=std::string::npos&&
          rep.find("GPU pass timeline: unavailable")!=std::string::npos&&rep.find("Overdraw: not measured")!=std::string::npos,"report unavailable GPU");
    pf.gpuAvailable=true;pf.gpuFrameMs=4.25;pf.gpuEncoders=3;pf.gpu={{"shadow",1.0}};
    rep=perfReport(pf);
    check(rep.find("GPU frame span 4.250 ms, 3 encoders")!=std::string::npos&&rep.find("gpu shadow 1.000 ms")!=std::string::npos,"report GPU");

    // Replayed draws per owner appear in the region ownership report.
    const FrameKey fk{1,5,4,4};
    PixelOwnership map;map.frame=fk;map.coverage=PixelCoverage::OpaqueOnly;
    map.owners={{1,(std::uint64_t(2)<<32)|7u}};map.draws={3};
    map.rgba.resize(64);
    for(int i=0;i<16;++i){auto t=encodePixelToken(1);std::copy(t.begin(),t.end(),map.rgba.begin()+i*4);}
    Annotation a;a.frame=fk;a.comment="x";
    Stroke st;st.tool=Tool::Rectangle;st.points={{.1f,.1f},{.9f,.9f}};a.strokes.push_back(st);
    const auto ownText=pixelOwnershipReport(a,map);
    check(ownText&&ownText->find("opaqueDraws=3")!=std::string::npos,"draws in region report");
    std::puts("markup_redact: all checks passed");
    return 0;
}
