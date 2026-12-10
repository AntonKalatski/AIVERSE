#include "engine/spatial/GpuMortonBvhTypes.h"
#include "engine/spatial/MortonKeyMergeShader.h"
#include <string_view>
#include <cstdlib>
#include <iostream>
#include <limits>
using namespace aiverse::spatial;

static void check(bool ok){
    if(!ok){std::cerr<<"SPATIUM Morton BVH parity failure\n";std::exit(1);}
}
static void compare(const GpuWidePacket& packet,std::span<const GpuBounds> rows){
    const auto plan=planMortonBvh(uint32_t(rows.size()));
    check(packet.roots==plan.roots&&packet.nodes.size()==plan.nodes);
    check(packet.entries.size()==rows.size());
    std::vector<uint32_t> seen(rows.size());
    uint32_t previous=packet.roots;
    auto inspect=[&](auto&& self,uint32_t at,uint32_t end)->uint32_t{
        const auto& n=packet.nodes.at(at);
        check(n.info[2]>at&&n.info[2]<=end);
        if(n.info[1]){
            check(n.info[1]<=8&&n.info[2]==at+1);
            for(uint32_t j=0;j<n.info[1];++j){
                const auto& e=packet.entries.at(n.info[0]+j);
                check(e.info[0]<rows.size());++seen[e.info[0]];
                if(!n.info[3]){
                    check(validGpuBounds(e.bounds));
                    for(size_t a=0;a<3;++a)
                        check(n.bounds.lo[a]<=e.bounds.lo[a]&&n.bounds.hi[a]>=e.bounds.hi[a]);
                }
            }
        }else{
            uint32_t child=at+1,count=0;
            while(child<n.info[2]){
                const auto& b=packet.nodes.at(child);
                if(!n.info[3]){
                    check(!b.info[3]);
                    for(size_t a=0;a<3;++a)
                        check(n.bounds.lo[a]<=b.bounds.lo[a]&&n.bounds.hi[a]>=b.bounds.hi[a]);
                }
                child=self(self,child,n.info[2]);++count;
            }
            check(count>=2&&count<=8&&child==n.info[2]);
        }
        return n.info[2];
    };
    for(uint32_t r=0;r<packet.roots;++r){
        const auto dir=packet.nodes[r].info;
        check(dir[0]==previous&&dir[2]-dir[0]<=73);
        check(inspect(inspect,dir[0],dir[2])==dir[2]);previous=dir[2];
    }
    check(previous==packet.nodes.size());
    for(auto count:seen)check(count==1);
    for(int q=-8;q<=8;++q){
        const float x=float(q)*128.f;
        GpuQueryParams p{};
        p.info[0]=uint32_t(rows.size());
        p.box={{x,-50,-50,0},{x+90,300,50,0}};
        p.planes={{{1,0,0,-x},{-1,0,0,x+90},{0,1,0,50},
                   {0,-1,0,300},{0,0,1,50},{0,0,-1,50}}};
        for(auto mode:{QueryMode::Aabb,QueryMode::Frustum}){
            p.info[1]=uint32_t(mode);p.info[2]=mode==QueryMode::Frustum?6u:0u;
            std::vector<uint32_t> expected,actual;
            for(uint32_t i=0;i<rows.size();++i)
                if(gpuQueryVisible(rows[i],p))expected.push_back(i);
            for(uint32_t r=0;r<packet.roots;++r){
                uint32_t at=packet.nodes[r].info[0],end=packet.nodes[r].info[2];
                while(at<end){
                    const auto& n=packet.nodes[at];
                    if(!wideNodeVisible(n,p)){at=n.info[2];continue;}
                    if(!n.info[1]){++at;continue;}
                    for(uint32_t j=0;j<n.info[1];++j){
                        const auto& e=packet.entries[n.info[0]+j];
                        if(gpuQueryVisible(e.bounds,p))actual.push_back(e.info[0]);
                    }
                    at=n.info[2];
                }
            }
            std::sort(actual.begin(),actual.end());check(actual==expected);
        }
    }
}
// CPU reference of the shader's relative-index merge, with explicit
// nonzero storage bases and guard elements. This is not GPU execution.
static void offsetMergeParity(){
    const MortonKey guard{0xdeadbeefu,0xfedcba98u};
    for(uint32_t n:{1u,2u,3u,7u,8u,9u,17u,63u,65u,127u,129u,1025u}){
        constexpr uint32_t inBase=13,outBase=29;
        std::vector<MortonKey> input(inBase+n+5,guard),output(outBase+n+7,guard);
        for(uint32_t i=0;i<n;++i)input[inBase+i]={i%5==0?UINT32_MAX:(i*17u)%11u,i};
        std::vector<MortonKey> expected(input.begin()+inBase,input.begin()+inBase+n);
        std::sort(expected.begin(),expected.end(),mortonLess);
        for(uint32_t width=1;width<n;width*=2){
            auto in=std::span<const MortonKey>(input).subspan(inBase,n);
            auto out=std::span<MortonKey>(output).subspan(outBase,n);
            mergeMortonRound(in,out,width);
            for(uint32_t i=0;i<outBase;++i)check(output[i].key==guard.key&&output[i].index==guard.index);
            for(size_t i=outBase+n;i<output.size();++i)check(output[i].key==guard.key&&output[i].index==guard.index);
            std::copy(out.begin(),out.end(),input.begin()+inBase);
        }
        for(uint32_t i=0;i<n;++i)check(input[inBase+i].key==expected[i].key&&input[inBase+i].index==expected[i].index);
    }
    const std::string_view source(kMortonKeyMergeShader);
    check(source.find("0x09249249u")!=std::string_view::npos);
    check(source.find("SPATIUM_MORTON_MERGE")!=std::string_view::npos);
    check(source.find("lessMorton(INPUT[(INBASE)+smM],smKey)")!=std::string_view::npos);
    check(source.find("OUTPUT[(OUTBASE)+smBase+smRank]")!=std::string_view::npos);
}
int main(){
    offsetMergeParity();
    const GpuBounds domain{{-1024,-1024,-1024,0},{1024,1024,1024,0}};
    size_t cases=0,queries=0;
    for(uint32_t n:{0u,1u,7u,8u,9u,63u,64u,65u,71u,72u,73u,127u,128u,129u,
                    511u,512u,513u,1023u,1024u,1025u,2182u,4097u}){
        std::vector<GpuBounds> rows;
        for(uint32_t i=0;i<n;++i){
            float x=float(int(i%17)-8)*128.f,y=float((i/17)%11)*32.f;
            if(i%5==0)x=y=0;
            rows.push_back({{x,y,-1,0},{x+2,y+2,1,0}});
        }
        if(n>2){
            rows[0]={{2,0,0,0},{1,0,0,0}};
            rows[1].lo[0]=std::numeric_limits<float>::quiet_NaN();
            rows.back()={{-1e15f,-1e15f,-1e15f,0},{1e15f,1e15f,1e15f,0}};
        }
        auto keys=sortMortonCpu(rows,domain);
        auto reference=keys;
        for(uint32_t i=0;i<n;++i)reference[i]=mortonKey(rows[i],domain,i);
        std::sort(reference.begin(),reference.end(),mortonLess);
        for(uint32_t i=0;i<n;++i)check(keys[i].key==reference[i].key&&keys[i].index==reference[i].index);
        const auto packet=buildMortonBvhCpu(rows,keys);
        compare(packet,rows);
        if(n){
            rows[0]={{800,200,0,0},{801,201,1,0}};
            rows.back()={{-900,-40,-10,0},{-899,-39,-9,0}};
            const auto refit=buildMortonBvhCpu(rows,keys);
            compare(refit,rows);
            check(refit.nodes.size()==packet.nodes.size());
            for(size_t i=0;i<packet.nodes.size();++i)
                for(size_t a=0;a<3;++a)check(refit.nodes[i].info[a]==packet.nodes[i].info[a]);
            ++cases;queries+=34;
        }
        ++cases;queries+=34;
    }
    for(uint32_t x=0;x<1024;++x){
        uint32_t expected=0;
        for(uint32_t bit=0;bit<10;++bit)expected|=((x>>bit)&1u)<<(3u*bit);
        check(spreadMortonBits(x)==expected);
    }
    auto plan=planMortonBvh(1000000);
    check(plan.valid&&plan.mergeRounds==20&&plan.buildWork>plan.refitWork);
    check(!planMortonBvh(kMortonMaxEntries+1).valid);
    std::cout<<"SPATIUM Morton CPU reference PASS cases="<<cases<<" queries="<<queries
             <<" millionNodes="<<plan.nodes<<" buildWork="<<plan.buildWork
             <<" refitWork="<<plan.refitWork<<"\n";
}
