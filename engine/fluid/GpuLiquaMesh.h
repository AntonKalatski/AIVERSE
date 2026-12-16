#pragma once
#include "LiquaMesh.h"
#include "engine/spatial/GpuComputeKernel.h"

namespace aiverse::fluid {
namespace mesh_detail {
struct alignas(16) Params {
    std::array<uint32_t,4> size;
    render::float3 origin;
    float step;
    float iso;
    uint32_t particles;
    uint32_t pad[2];
};
static_assert(sizeof(Params)==48);

inline std::string source(bool metal, bool extract) {
    const char* uniforms = "uvec4 dims; vec4 base; float iso; uint particles; uvec2 pad;";
    if (!extract) return spatial::gpuKernelSource(metal, {{"vec4","points"},{"vec4","field",false}},
        uniforms, "", R"S(
if (i>=p.dims.w) return;
uint nx=p.dims.x, ny=p.dims.y;
vec3 pos=p.base.xyz+vec3(float(i%nx),float(i/nx%ny),float(i/(nx*ny)))*p.base.w;
vec4 value=vec4(0.0);
for (uint k=0u;k<p.particles;++k) {
    vec4 center=points[2u*k], velocity=points[2u*k+1u];
    vec3 v=velocity.xyz*velocity.w;
    float stretch=min(3.0,dot(v,v));
    vec3 axis=v*inversesqrt(max(1.0,dot(v,v)/3.0));
    vec3 d=pos-center.xyz;
    vec3 grad=(d-axis*(dot(axis,d)/(1.0+stretch)))*(1.0/(center.w*center.w));
    float w=max(0.0,1.0-dot(d,grad));
    float scale=w*w*inversesqrt(1.0+stretch);
    value+=vec4(grad*(6.0*scale),scale*w);
}
field[i]=value;
)S");
    return spatial::gpuKernelSource(metal, {{"vec4","field"},{"uint","cases"},
        {"vec4","vertices",false},{"uint","triangles",false}}, uniforms, R"S(
uint cornerOffset(uint k,uint nx,uint ny) {
    return (k&1u)+((k>>1u)&1u)*nx+(k>>2u)*nx*ny;
}
)S", R"S(
if (i>=p.dims.w) return;
uint nx=p.dims.x, ny=p.dims.y;
uvec3 cell=uvec3(i%nx,i/nx%ny,i/(nx*ny));
vec4 a=field[i];
bool interior=true;
for (uint axis=0u;axis<3u;++axis) {
    uint dst=(i*3u+axis)*2u;
    vertices[dst]=vec4(0.0);
    vertices[dst+1u]=vec4(0.0);
    if (cell[axis]+1u>=p.dims[axis]) { interior=false; continue; }
    vec4 b=field[i+cornerOffset(1u<<axis,nx,ny)];
    if ((a.w>=p.iso)==(b.w>=p.iso)) continue;
    float t=(p.iso-a.w)/(b.w-a.w);
    vec3 start=p.base.xyz+vec3(cell)*p.base.w;
    uvec3 nextCell=cell;
    nextCell[axis]+=1u;
    vec3 endPoint=p.base.xyz+vec3(nextCell)*p.base.w;
    vec3 gradient=a.xyz+(b.xyz-a.xyz)*t;
    float norm=length(gradient);
    vec3 normal=norm>1e-8 ? gradient/norm : vec3(0.0,1.0,0.0);
    vertices[dst]=vec4(start+(endPoint-start)*t,1.0);
    vertices[dst+1u]=vec4(normal,0.0);
}
uint at=i*31u;
for (uint j=0u;j<31u;++j) triangles[at+j]=0u;
if (!interior) return;
uint code=0u;
for (uint k=0u;k<8u;++k) if (field[i+cornerOffset(k,nx,ny)].w>=p.iso) code|=1u<<k;
uint row=code*11u;
uint count=min(cases[row],10u);
triangles[at]=count;
for (uint k=0u;k<count*3u;++k) {
    uint e=(cases[row+1u+k/3u]>>(4u*(k%3u)))&15u;
    uint q=e%4u;
    uint low=e<4u ? 2u*q : (e<8u ? (q&1u)+4u*(q>>1u) : q);
    triangles[at+k+1u]=(i+cornerOffset(low,nx,ny))*3u+e/4u;
}
)S");
}
} // namespace mesh_detail

class GpuLiquaMesh {
    spatial::GpuKernelSet kernel_;
public:
    bool initialize(gfx::Device& d) {
        using mesh_detail::source;
        return spatial::gpuKernelSupported(d,4) && kernel_.initialize(d,
            {{source(true,false),source(false,false),2},{source(true,true),source(false,true),4}}, "LIQUA mesh");
    }
    void shutdown(gfx::Device& d) { kernel_.shutdown(d); }
    // Upload liquaMeshCases() once, and packed LiquaMeshParticle[] each frame.
    // Allocate n samples, 3*n edge vertices and n triangle lists, all as storage.
    bool encode(gfx::Device& d, const LiquaMeshGrid& g, uint32_t particles,
                gfx::BufferHandle points, gfx::BufferHandle table, gfx::BufferHandle field,
                gfx::BufferHandle vertices, gfx::BufferHandle triangles) {
        using spatial::gpu_query_detail::bufferFits;
        const uint32_t n = liquaMeshNodes(g,particles);
        if (!n || !kernel_.ready(d) || !d.frameSerial() ||
            !spatial::gpuBuffersDistinct({points,table,field,vertices,triangles}) ||
            !bufferFits(d,points,std::max<size_t>(16,particles*sizeof(LiquaMeshParticle))) ||
            !bufferFits(d,table,sizeof(liquaMeshCases())) || !bufferFits(d,field,n*sizeof(LiquaMeshSample)) ||
            !bufferFits(d,vertices,n*3*sizeof(LiquaMeshVertex)) || !bufferFits(d,triangles,n*sizeof(LiquaMeshTriangles)))
            return false;
        const mesh_detail::Params p{{g.nx,g.ny,g.nz,n},g.origin,g.step,g.iso,particles,{}};
        return kernel_.encode(d,0,{points,field},&p,sizeof p,n) &&
               kernel_.encode(d,1,{field,table,vertices,triangles},&p,sizeof p,n);
    }
};
} // namespace aiverse::fluid
