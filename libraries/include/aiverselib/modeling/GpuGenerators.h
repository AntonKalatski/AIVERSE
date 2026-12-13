// Modeling library: GPU twin of the generator element meshing in Generators.h (Vulkan / GLES 3.1 / Metal, one body).
// One thread per output vertex: element = i / verticesPerElement, vertex k = i % verticesPerElement, the same float
// formulas as genBoxVertex / genTubeVertex / genCardVertex (the box corner table travels in the uniforms as 3-bit
// codes). Indices are fixed per element and built on the CPU (genQuadIndices / genTubeIndices) for both paths.
// Check: Tolerance (authoring geometry, not simulation state): positions |gpu - cpu| <= 1e-4 + 1e-4 |p| metres,
// normals and UVs <= 1e-3 (catalog modeling.generator_mesh, fixture tests/render/compute_gpu_modeling_fixture.h;
// GPU sin / cos and fused multiply-add are the only differences).
#pragma once
#include "Generators.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>
#include <vector>

namespace aiverse::modeling {

enum class GpuGenElement : uint32_t { Box = 0, Tube = 1, Card = 2 };

struct alignas(16) GpuGeneratorParams {
    std::array<uint32_t, 4> info{};    // vertex count, element kind, tube sides, vertices per element
    std::array<uint32_t, 4> table{};   // box face corners: 24 x 3-bit codes (bit 0 +x, 1 +y, 2 +z), 8 per word
};

namespace gpu_generators_detail {
inline constexpr char kDecl[] = R"S(
vec3 gUnit(vec3 v){float l=sqrt(v.x*v.x+v.y*v.y+v.z*v.z);return l>1e-12?vec3(v.x/l,v.y/l,v.z/l):vec3(0.0,1.0,0.0);}
vec3 gCross(vec3 a,vec3 b){return vec3(a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x);}
vec3 gRot(vec3 r,vec3 v){
    float cx=cos(r.x);float sx=sin(r.x);float cy=cos(r.y);float sy=sin(r.y);float cz=cos(r.z);float sz=sin(r.z);
    vec3 a=vec3(v.x,cx*v.y-sx*v.z,sx*v.y+cx*v.z);
    vec3 b=vec3(cy*a.x+sy*a.z,a.y,cy*a.z-sy*a.x);
    return vec3(cz*b.x-sz*b.y,sz*b.x+cz*b.y,b.z);
}
vec3 gBoxLocal(vec4 e0,vec4 e1,vec4 e2,vec4 e3,uint idx,uvec4 t){
    uint w=idx<8u?t.x:(idx<16u?t.y:t.z);
    uint b=(w>>((idx%8u)*3u))&7u;
    float x=(b&1u)!=0u?1.0:-1.0;float y=(b&2u)!=0u?1.0:-1.0;float z=(b&4u)!=0u?1.0:-1.0;
    if(y>0.0){x=x*e2.y+e2.w;z=z*e2.z+e3.x;}
    return vec3(x*e0.w*0.5,y*e1.x*0.5,z*e1.y*0.5);
}
vec3 gBox(vec4 e0,vec4 e1,vec4 e2,vec4 e3,uint idx,uvec4 t){
    vec3 q=gRot(vec3(e1.z,e1.w,e2.x),gBoxLocal(e0,e1,e2,e3,idx,t));
    return vec3(e0.x+q.x,e0.y+q.y,e0.z+q.z);
}
vec3 gFrameU(vec3 a){vec3 h=abs(a.y)<0.99?vec3(0.0,1.0,0.0):vec3(1.0,0.0,0.0);return gUnit(gCross(h,a));}
)S";
inline constexpr char kBody[] = R"S(
    uint n=p.info.x;
    if(i>=n)return;
    uint per=p.info.w;
    uint e=i/per;uint k=i%per;
    vec4 e0=el[e*4u];vec4 e1=el[e*4u+1u];vec4 e2=el[e*4u+2u];vec4 e3=el[e*4u+3u];
    vec3 P=vec3(0.0,0.0,0.0);vec3 N=vec3(0.0,1.0,0.0);float u=0.0;float v=0.0;
    if(p.info.y==0u){
        uint f=k/4u;uint c=k%4u;
        vec3 q0=gBox(e0,e1,e2,e3,f*4u,p.table);vec3 q1=gBox(e0,e1,e2,e3,f*4u+1u,p.table);
        vec3 q2=gBox(e0,e1,e2,e3,f*4u+2u,p.table);vec3 q3=gBox(e0,e1,e2,e3,f*4u+3u,p.table);
        P=c==0u?q0:(c==1u?q1:(c==2u?q2:q3));
        vec3 l0=gBoxLocal(e0,e1,e2,e3,f*4u,p.table);vec3 l1=gBoxLocal(e0,e1,e2,e3,f*4u+1u,p.table);
        vec3 l2=gBoxLocal(e0,e1,e2,e3,f*4u+2u,p.table);vec3 l3=gBoxLocal(e0,e1,e2,e3,f*4u+3u,p.table);
        vec3 fn=gCross(vec3(l2.x-l0.x,l2.y-l0.y,l2.z-l0.z),vec3(l3.x-l1.x,l3.y-l1.y,l3.z-l1.z));
        if(!(fn.x*fn.x+fn.y*fn.y+fn.z*fn.z>1e-20)){
            float sg=(f&1u)!=0u?-1.0:1.0;
            fn=f<2u?vec3(sg,0.0,0.0):(f<4u?vec3(0.0,sg,0.0):vec3(0.0,0.0,sg));
        }
        N=gUnit(gRot(vec3(e1.z,e1.w,e2.x),fn));
        u=(c==1u||c==2u)?1.0:0.0;v=c>=2u?1.0:0.0;
    }else if(p.info.y==1u){
        uint sides=p.info.z;
        uint ring=k/(sides+1u);uint j=k%(sides+1u);
        vec3 a=vec3(e0.x,e0.y,e0.z);vec3 b=vec3(e0.w,e1.x,e1.y);
        vec3 d=vec3(b.x-a.x,b.y-a.y,b.z-a.z);
        float len=sqrt(d.x*d.x+d.y*d.y+d.z*d.z);
        vec3 ax=gUnit(d);vec3 fu=gFrameU(ax);vec3 fv=gCross(ax,fu);
        float t=6.2831853*float(j)/float(sides);
        float c=cos(t);float s=sin(t);
        vec3 o=vec3(fu.x*c+fv.x*s,fu.y*c+fv.y*s,fu.z*c+fv.z*s);
        float r=ring!=0u?e1.w:e1.z;
        vec3 base=ring!=0u?b:a;
        float slope=len>1e-12?(e1.z-e1.w)/len:0.0;
        P=vec3(base.x+o.x*r,base.y+o.y*r,base.z+o.z*r);
        N=gUnit(vec3(o.x+ax.x*slope,o.y+ax.y*slope,o.z+ax.z*slope));
        u=float(j)/float(sides);v=ring!=0u?len:0.0;
    }else{
        uint q=k/8u;uint side=(k/4u)%2u;uint c=k%4u;
        vec3 ax=gUnit(vec3(e0.w,e1.x,e1.y));vec3 fu=gFrameU(ax);vec3 fv=gCross(ax,fu);
        float ang=e1.w+1.0471976*float(q);
        float ca=cos(ang);float sa=sin(ang);
        vec3 t=vec3(fu.x*ca+fv.x*sa,fu.y*ca+fv.y*sa,fu.z*ca+fv.z*sa);
        if(side!=0u)t=vec3(-t.x,-t.y,-t.z);
        float h=e1.z*0.5;
        float x=(c==1u||c==2u)?h:-h;float y=c>=2u?h:-h;
        P=vec3(e0.x+t.x*x+ax.x*y,e0.y+t.y*x+ax.y*y,e0.z+t.z*x+ax.z*y);
        N=gUnit(gCross(t,ax));
        u=(c==1u||c==2u)?1.0:0.0;v=c>=2u?1.0:0.0;
    }
    pos[i]=vec4(P.x,P.y,P.z,u);
    nrm[i]=vec4(N.x,N.y,N.z,v);
)S";
inline std::string source(bool metal) {
    return spatial::gpuKernelSource(metal, {{"vec4", "el"}, {"vec4", "pos", false}, {"vec4", "nrm", false}}, "uvec4 info; uvec4 table;", kDecl, kBody);
}
inline std::array<uint32_t, 4> cornerTable() {
    std::array<uint32_t, 4> t{};
    for (uint32_t idx = 0; idx < 24; ++idx) {
        const auto& c = gen_detail::kCorner[idx];
        const uint32_t code = (c[0] > 0 ? 1u : 0u) | (c[1] > 0 ? 2u : 0u) | (c[2] > 0 ? 4u : 0u);
        t[idx / 8] |= code << ((idx % 8) * 3);
    }
    return t;
}
} // namespace gpu_generators_detail

// Element buffers: 4 vec4 per element.
//   box:  (cx,cy,cz,sx) (sy,sz,rx,ry) (rz,taperX,taperZ,shiftX) (shiftZ,0,0,0)
//   tube: (ax,ay,az,bx) (by,bz,ra,rb) 0 0      card: (cx,cy,cz,nx) (ny,nz,size,angle) 0 0  (element arrays as stored)
template<size_t W> inline std::vector<std::array<float, 4>> gpuGenPack(const std::vector<std::array<float, W>>& elements) {
    std::vector<std::array<float, 4>> out(elements.size() * 4, std::array<float, 4>{0, 0, 0, 0});
    for (size_t e = 0; e < elements.size(); ++e)
        for (size_t k = 0; k < W; ++k) out[e * 4 + k / 4][k % 4] = elements[e][k];
    return out;
}
inline uint32_t gpuGenVerticesPerElement(GpuGenElement kind, uint32_t sides) {
    return kind == GpuGenElement::Box ? kGenBoxVertices : kind == GpuGenElement::Card ? kGenCardVertices : genTubeVertices(sides);
}

class GpuGenerators {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 3); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        return set_.initialize(d, {{gpu_generators_detail::source(true), gpu_generators_detail::source(false), 3}}, "GPU modeling generators");
    }
    // elements: 4 vec4 per element (gpuGenPack); pos / nrm: one vec4 per output vertex (xyz, then uv.x / uv.y in w).
    bool mesh(gfx::Device& d, gfx::BufferHandle elements, gfx::BufferHandle pos, gfx::BufferHandle nrm, GpuGenElement kind, uint32_t count,
              uint32_t sides = 7) {
        if (!set_.ready(d) || !d.frameSerial() || !count || (kind == GpuGenElement::Tube && (sides < 3 || sides > 16)) ||
            !spatial::gpuBuffersDistinct({elements, pos, nrm}))
            return false;
        const uint32_t per = gpuGenVerticesPerElement(kind, sides);
        const uint64_t vertices = uint64_t(count) * per;
        if (vertices > spatial::kMaxGpuQueryEntries) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, elements, size_t(count) * 64) || !bufferFits(d, pos, size_t(vertices) * 16) || !bufferFits(d, nrm, size_t(vertices) * 16))
            return false;
        GpuGeneratorParams p;
        p.info = {uint32_t(vertices), uint32_t(kind), sides, per};
        p.table = gpu_generators_detail::cornerTable();
        return set_.encode(d, 0, {elements, pos, nrm}, &p, sizeof p, uint32_t(vertices));
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::modeling
