#pragma once
#include "GpuComputeKernel.h"
#include "PortalVisibility.h"

namespace aiverse::spatial {

// GPU twin of PortalGraph::visibleCells (SPATIUM stage 45) for many viewers
// at once (AI sight, server-side relevance, split screen): one thread per eye
// runs the same depth-first portal walk with an explicit stack. Polygons are
// clipped in float with a small outward tolerance and every narrowed plane is
// pushed out by the same tolerance, so the GPU set is a superset of the CPU
// set (never hides a cell the CPU sees) and equal away from grazing portals.
// Limits (else the row's overflow flag is set and the host uses the CPU walk):
// <= kGpuPortalMaxCells cells, portal polygons <= 8 vertices, view <= 6
// planes, walk depth <= 16, visits <= the visit budget.
inline constexpr uint32_t kGpuPortalMaxCells=1024;
inline constexpr uint32_t kGpuPortalMaxPolygon=8;
struct alignas(16) GpuPortalEye {
    std::array<float,4> eye{};           // xyz, w unused
    std::array<uint32_t,4> info{};       // start cell, view plane count (<= 6)
    std::array<std::array<float,4>,6> planes{}; // n.xyz, d (inside: n.p + d >= 0)
};
struct alignas(16) GpuPortalParams {
    std::array<uint32_t,4> info{}; // eyes, cells, visit budget, row words (cells/32 rounded up) + 1
    std::array<float,4> tolerance{}; // clip tolerance (world units)
};
static_assert(sizeof(GpuPortalEye)==128);
// Packed graph: per cell [begin,end) into `links` (uvec4: portal, other cell,
// first vertex, vertex count), vertices float4.
struct GpuPortalGraph {
    std::vector<std::array<uint32_t,2>> cellRanges;
    std::vector<std::array<uint32_t,4>> links;
    std::vector<std::array<float,4>> vertices;
};
// Output row per eye: word 0 = flags (1 overflow), then the visible bitset.
inline uint32_t gpuPortalRowWords(uint32_t cells){return (cells+31)/32+1;}
inline bool packGpuPortalGraph(const PortalGraph& g,GpuPortalGraph& out){
    out={};
    if(g.cellCount()>kGpuPortalMaxCells)return false;
    std::vector<uint32_t> firstVertex(g.portals().size());
    for(size_t pi=0;pi<g.portals().size();++pi){
        const auto& poly=g.portals()[pi].polygon;
        if(poly.size()>kGpuPortalMaxPolygon)return false;
        firstVertex[pi]=uint32_t(out.vertices.size());
        for(const auto& v:poly)out.vertices.push_back({float(v[0]),float(v[1]),float(v[2]),0});
    }
    for(uint32_t c=0;c<g.cellCount();++c){
        const uint32_t begin=uint32_t(out.links.size());
        for(uint32_t pi:g.portalsOf(c)){
            const auto& p=g.portals()[pi];
            out.links.push_back({pi,p.a==c?p.b:p.a,firstVertex[pi],uint32_t(p.polygon.size())});
        }
        out.cellRanges.push_back({begin,uint32_t(out.links.size())});
    }
    return true;
}

namespace gpu_portal_detail {
inline constexpr char kDecl[]=R"S(
struct Eye { vec4 eye; uvec4 info; vec4 planes[6]; };
)S";
// Stack frame: cell, next link index, first plane in the pool, plane count.
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    Eye e=eyes[i];
    uint words=p.info.w,row=i*words;
    for(uint w=0u;w<words;++w)rows[row+w]=0u;
    float tol=p.tolerance.x;
    vec4 pool[160];uint poolTop=0u;
    uvec4 stack[17];uint top=0u;
    uint onPath[32];for(uint w=0u;w<32u;++w)onPath[w]=0u;
    uint visits=0u;bool overflow=e.info.y>6u||e.info.x>=p.info.y;
    vec3 eye=e.eye.xyz;
    if(!overflow){
        for(uint k=0u;k<e.info.y;++k)pool[k]=e.planes[k];
        poolTop=e.info.y;
        uint c0=e.info.x;
        rows[row+1u+(c0>>5u)]|=1u<<(c0&31u);
        onPath[c0>>5u]|=1u<<(c0&31u);
        stack[0]=uvec4(c0,cellRanges[c0].x,0u,e.info.y);top=1u;visits=1u;
    }
    vec3 polyA[24];vec3 polyB[24];
    while(top>0u&&!overflow){
        uvec4 f=stack[top-1u];
        uint cell=f.x;
        if(f.y>=cellRanges[cell].y){
            onPath[cell>>5u]&=~(1u<<(cell&31u));
            poolTop=f.z;--top;continue;
        }
        stack[top-1u].y=f.y+1u;
        uvec4 L=links[f.y];
        uint next=L.y;
        if((onPath[next>>5u]&(1u<<(next&31u)))!=0u)continue;
        uint n=L.w;
        for(uint k=0u;k<n;++k)polyA[k]=verts[L.z+k].xyz;
        for(uint pl=0u;pl<f.w&&n>=3u;++pl){
            vec4 P=pool[f.z+pl];
            uint m=0u;
            for(uint k=0u;k<n&&m<22u;++k){
                vec3 a=polyA[k],b=polyA[(k+1u)%n];
                float da=dot(P.xyz,a)+P.w+tol,db=dot(P.xyz,b)+P.w+tol;
                if(da>=0.0){polyB[m]=a;++m;}
                if((da>=0.0)!=(db>=0.0)){float t=da/(da-db);polyB[m]=a+(b-a)*t;++m;}
            }
            if(m>=22u){overflow=true;break;}
            n=m;for(uint k=0u;k<n;++k)polyA[k]=polyB[k];
        }
        if(overflow)break;
        if(n<3u)continue;
        ++visits;
        if(visits>p.info.z||top>=16u||poolTop+n+1u>160u){overflow=true;break;}
        rows[row+1u+(next>>5u)]|=1u<<(next&31u);
        vec3 ctr=vec3(0.0);for(uint k=0u;k<n;++k)ctr+=polyA[k]/float(n);
        vec3 normal=cross(polyA[1]-polyA[0],polyA[2]-polyA[0]);
        float nl=length(normal);
        float scale=1.0;for(uint k=0u;k<n;++k)scale=max(scale,max(abs(polyA[k].x),max(abs(polyA[k].y),abs(polyA[k].z))));
        float eyeDist=nl>0.0?abs(dot(normal,eye-polyA[0]))/nl:0.0;
        uint first=poolTop,count=0u;
        if(nl<=1e-6*scale*scale||eyeDist<=1e-4*scale){
            for(uint k=0u;k<f.w;++k)pool[first+k]=pool[f.z+k];
            count=f.w;
        }else{
            for(uint k=0u;k<n;++k){
                vec3 en=cross(polyA[k]-eye,polyA[(k+1u)%n]-eye);
                float ed=-dot(en,eye);
                if(dot(en,ctr)+ed<0.0){en=-en;ed=-ed;}
                float l=length(en);
                pool[first+count]=vec4(en,ed+tol*l);++count;
            }
            vec3 bn=normal;float bd=-dot(normal,polyA[0]);
            if(dot(bn,eye)+bd>0.0){bn=-bn;bd=-bd;}
            pool[first+count]=vec4(bn,bd+tol*nl);++count;
        }
        poolTop=first+count;
        onPath[next>>5u]|=1u<<(next&31u);
        stack[top]=uvec4(next,cellRanges[next].x,first,count);++top;
    }
    if(overflow)rows[row]=1u;
)S";
inline std::string source(bool metal){
    return gpuKernelSource(metal,{{"Eye","eyes"},{"uvec2","cellRanges"},{"uvec4","links"},{"vec4","verts"},{"uint","rows",false}},
                           "uvec4 info; vec4 tolerance;",kDecl,kBody);
}
} // namespace gpu_portal_detail

class GpuPortalVisibility {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,5);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_portal_detail::source(true),gpu_portal_detail::source(false),5}},"SPATIUM GPU portal visibility");
    }
    bool dispatch(gfx::Device& d,gfx::BufferHandle eyes,gfx::BufferHandle cellRanges,gfx::BufferHandle links,
                  gfx::BufferHandle vertices,gfx::BufferHandle rows,const GpuPortalParams& p,uint32_t linkCount,uint32_t vertexCount){
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||p.info[1]>kGpuPortalMaxCells||
           p.info[3]!=gpuPortalRowWords(p.info[1])||!(p.tolerance[0]>=0))return false;
        if(!gpuBuffersDistinct({eyes,cellRanges,links,vertices,rows}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,eyes,size_t(p.info[0])*sizeof(GpuPortalEye))||!bufferFits(d,cellRanges,size_t(p.info[1])*8)||
           !bufferFits(d,links,size_t(linkCount)*16)||!bufferFits(d,vertices,size_t(vertexCount)*16)||
           !bufferFits(d,rows,size_t(p.info[0])*p.info[3]*4))return false;
        return set_.encode(d,0,{eyes,cellRanges,links,vertices,rows},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
