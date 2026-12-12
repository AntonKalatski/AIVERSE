#pragma once
// GPU twins of the TerraWeave Caverns density and marching-tetrahedra mesh (engine/world/TerraWeaveCavernsMesh.h),
// Vulkan / GLES 3.1 / Metal from one kernel body.
//  - Density (points and chunk grid): caveFieldCmUnchecked, bit-identical. The field is the signed-centimetre
//    authority, so every hash, floor division, Q16 projection and truncating division is done in int64 on
//    (lo, hi) pairs (engine/core/GpuInt64.h).
//  - Mesh: GPU-TWIN: exempt — derived visual/collision geometry, not the authoritative field; tolerance-verified.
//    The cube/tetrahedron classification and the triangle order are the CPU's (integer signs; per-cube counts, a
//    prefix sum, then each cube writes its triangles at its offset). Vertex positions are the exact rational
//    a + D * va / (va - vb) rounded half away from zero, which is what the CPU's double llround gives except where
//    the exact value is a tie (x.5); those vertices are flagged and may differ by 1 cm. Normals use float instead of
//    double (check: 1e-4). Zero-area facets are culled from the integer centimetre positions like the CPU.
// Flow: gridValues (n+1)^3 samples -> countTriangles per cube -> CPU prefix (gpuCavePrefix) -> emitTriangles ->
// gpuCaveCompact gives a CaveMesh with the CPU's layout (three vertices per triangle).
#include "engine/core/GpuInt64.h"
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include "engine/world/TerraWeaveCavernsMesh.h"
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace aiverse::terraweave::caverns {

struct alignas(16) GpuCaveParams {
    std::array<uint32_t, 4> info{};    // count (points / samples / cubes), cellCm, tunnelRadiusCm, chamberRadiusCm
    std::array<uint32_t, 4> chance{};  // tunnelChance, chamberChance, seed lo, seed hi
    std::array<uint32_t, 4> band{};    // minYcm lo, hi, maxYcm lo, hi
    std::array<uint32_t, 4> chunk{};   // resolution, spacingCm
    std::array<uint32_t, 4> origin{};  // origin x lo, hi, y lo, hi
    std::array<uint32_t, 4> originZ{}; // origin z lo, hi
};

inline GpuCaveParams gpuCaveParams(const Settings& s, uint32_t count) {
    validate(s);
    GpuCaveParams p;
    p.info = {count, uint32_t(s.cellCm), uint32_t(s.tunnelRadiusCm), uint32_t(s.chamberRadiusCm)};
    p.chance = {s.tunnelChance, s.chamberChance, uint32_t(s.seed), uint32_t(s.seed >> 32)};
    const uint64_t lo = uint64_t(s.minYcm), hi = uint64_t(s.maxYcm);
    p.band = {uint32_t(lo), uint32_t(lo >> 32), uint32_t(hi), uint32_t(hi >> 32)};
    return p;
}
// Chunk lattice as generateCaveMeshSampled lays it out (same validation and extent checks).
inline GpuCaveParams gpuCaveChunkParams(const Settings& s, ChunkKey3 key, uint32_t resolution, int32_t spacingCm) {
    validate(s);
    if (resolution == 0 || resolution > 64 || spacingCm <= 0 || spacingCm > 10000)
        throw std::invalid_argument("TerraWeave Caverns mesh settings");
    const int64_t span = int64_t(resolution) * spacingCm, maxKey = (kLimitCm - span - spacingCm) / span;
    if (key.x < -maxKey || key.x > maxKey || key.y < -maxKey || key.y > maxKey || key.z < -maxKey || key.z > maxKey)
        throw std::out_of_range("TerraWeave Caverns mesh extent");
    GpuCaveParams p = gpuCaveParams(s, 0);
    p.chunk = {resolution, uint32_t(spacingCm), 0, 0};
    const uint64_t ox = uint64_t(key.x * span), oy = uint64_t(key.y * span), oz = uint64_t(key.z * span);
    p.origin = {uint32_t(ox), uint32_t(ox >> 32), uint32_t(oy), uint32_t(oy >> 32)};
    p.originZ = {uint32_t(oz), uint32_t(oz >> 32), 0, 0};
    return p;
}

namespace gpu_cave_detail {
inline constexpr char kField[] = R"S(
struct CavS { uvec2 seed; int cell; int tunnelR; int chamberR; uint tunnelChance; uint chamberChance; uvec2 minY; uvec2 maxY; };
struct C3 { uvec2 x; uvec2 y; uvec2 z; };
uvec2 cavMix(uvec2 n){
    n=lXor(n,lShr(n,30u));n=lMul(n,uvec2(0x1ce4e5b9u,0xbf58476du));
    n=lXor(n,lShr(n,27u));n=lMul(n,uvec2(0x133111ebu,0x94d049bbu));
    return lXor(n,lShr(n,31u));
}
uvec2 cavHash(uvec2 seed,uvec2 x,uvec2 y,uvec2 z,uint salt){
    uvec2 h=lXor(seed,cavMix(xAdd(x,uvec2(0x7f4a7c15u,0x9e3779b9u))));
    h=lXor(h,cavMix(xAdd(y,uvec2(0xd192ed03u,0xd1b54a32u))));
    h=lXor(h,cavMix(xAdd(z,uvec2(0x133111ebu,0x94d049bbu))));
    return cavMix(lXor(h,cavMix(uvec2(salt,0u))));
}
uvec2 cavFloorDiv(uvec2 a,int b){
    uvec2 q=uvec2(0u,0u),r=uvec2(0u,0u);xDivMod(a,L(b),q,r);
    return xNegative(r)?xSub(q,L(1)):q;
}
uvec2 cavJitter(uvec2 v,int spread){return lDiv(lMul(L(int(v.x&65535u)*2-65535),L(spread)),L(65535));}
C3 cavCenter(CavS s,uvec2 cx,uvec2 cy,uvec2 cz){
    uvec2 h=cavHash(s.seed,cx,cy,cz,11u);
    int spread=s.cell/8;
    C3 c;
    c.x=xAdd(xAdd(lMul(cx,L(s.cell)),L(s.cell/2)),cavJitter(h,spread));
    c.y=xAdd(xAdd(lMul(cy,L(s.cell)),L(s.cell/2)),cavJitter(cavMix(lXor(h,uvec2(17u,0u))),spread));
    c.z=xAdd(xAdd(lMul(cz,L(s.cell)),L(s.cell/2)),cavJitter(cavMix(lXor(h,uvec2(31u,0u))),spread));
    return c;
}
uvec2 cavEval(C3 q,C3 a,C3 b,int r){
    uvec2 dx=xSub(b.x,a.x),dy=xSub(b.y,a.y),dz=xSub(b.z,a.z);
    uvec2 vx=xSub(q.x,a.x),vy=xSub(q.y,a.y),vz=xSub(q.z,a.z);
    uvec2 den=xAdd(xAdd(lMul(dx,dx),lMul(dy,dy)),lMul(dz,dz));
    uvec2 dp=xAdd(xAdd(lMul(vx,dx),lMul(vy,dy)),lMul(vz,dz));
    uvec2 t=xIsZero(den)?uvec2(0u,0u):xClamp(lDiv(lMul(dp,L(65536)),den),uvec2(0u,0u),L(65536));
    uvec2 ex=xSub(vx,lDivP2(lMul(dx,t),16u)),ey=xSub(vy,lDivP2(lMul(dy,t),16u)),ez=xSub(vz,lDivP2(lMul(dz,t),16u));
    uvec2 num=xSub(xSub(xSub(L(r*r),lMul(ex,ex)),lMul(ey,ey)),lMul(ez,ez));
    return xClamp(lDiv(num,L(2*r)),L(-100000),L(100000));
}
uvec2 cavChanceRoll(uvec2 h){uvec2 q=uvec2(0u,0u),r=uvec2(0u,0u);uDivMod(h,uvec2(1000u,0u),q,r);return r;}
// caveFieldCmUnchecked
uvec2 cavField(CavS s,C3 p){
    if(xLt(p.y,s.minY)||!xLt(p.y,s.maxY))return L(-100000);
    uvec2 cx=cavFloorDiv(p.x,s.cell),cy=cavFloorDiv(p.y,s.cell),cz=cavFloorDiv(p.z,s.cell);
    uvec2 best=L(-100000);
    for(int dz=-1;dz<=1;++dz)
    for(int dy=-1;dy<=1;++dy)
    for(int dx=-1;dx<=1;++dx){
        uvec2 x=xAdd(cx,L(dx)),y=xAdd(cy,L(dy)),z=xAdd(cz,L(dz));
        C3 a=cavCenter(s,x,y,z);
        if(cavChanceRoll(cavHash(s.seed,x,y,z,19u)).x<s.chamberChance)best=xMax(best,cavEval(p,a,a,s.chamberR));
        for(int axis=0;axis<3;++axis){
            if(cavChanceRoll(cavHash(s.seed,x,y,z,101u+uint(axis))).x>=s.tunnelChance)continue;
            C3 b=cavCenter(s,xAdd(x,L(axis==0?1:0)),xAdd(y,L(axis==1?1:0)),xAdd(z,L(axis==2?1:0)));
            best=xMax(best,cavEval(p,a,b,s.tunnelR));
        }
    }
    return xMin(xMin(best,xSub(p.y,s.minY)),xSub(s.maxY,p.y));
}
// Cube corners and the six tetrahedra of generateCaveMeshSampled.
ivec3 cavCorner(int j){return ivec3(((j+1)>>1)&1,(j>>1)&1,j>>2);}
ivec2 cavTetra(int t){
    if(t==0)return ivec2(1,2);
    if(t==1)return ivec2(2,3);
    if(t==2)return ivec2(3,7);
    if(t==3)return ivec2(7,4);
    if(t==4)return ivec2(4,5);
    return ivec2(5,1);
}
)S";

inline constexpr char kSettings[] = R"S(
    CavS s;
    s.seed=uvec2(p.chance.z,p.chance.w);s.cell=int(p.info.y);s.tunnelR=int(p.info.z);s.chamberR=int(p.info.w);
    s.tunnelChance=p.chance.x;s.chamberChance=p.chance.y;s.minY=uvec2(p.band.x,p.band.y);s.maxY=uvec2(p.band.z,p.band.w);
)S";
inline constexpr char kPoints[] = R"S(
    if(i>=p.info.x)return;
    C3 q;q.x=pts[i*3u];q.y=pts[i*3u+1u];q.z=pts[i*3u+2u];
    res[i]=cavField(s,q);
)S";
inline constexpr char kGrid[] = R"S(
    uint n=p.chunk.x+1u;
    if(i>=n*n*n)return;
    int sp=int(p.chunk.y);
    C3 q;
    q.x=xAdd(uvec2(p.origin.x,p.origin.y),L(int(i%n)*sp));
    q.y=xAdd(uvec2(p.origin.z,p.origin.w),L(int((i/n)%n)*sp));
    q.z=xAdd(uvec2(p.originZ.x,p.originZ.y),L(int(i/(n*n))*sp));
    res[i]=cavField(s,q);
)S";
// Per cube: number of candidate triangles (before the zero-area cull), from the integer signs only.
inline constexpr char kCount[] = R"S(
    uint res3=p.chunk.x;uint n=res3+1u;
    if(i>=res3*res3*res3)return;
    uint x=i%res3,y=(i/res3)%res3,z=i/(res3*res3);
    bool inside[8];bool pos=false,neg=false;
    for(int j=0;j<8;++j){
        ivec3 c=cavCorner(j);
        uvec2 v=samples[((z+uint(c.z))*n+(y+uint(c.y)))*n+(x+uint(c.x))];
        inside[j]=xPositive(v);pos=pos||inside[j];neg=neg||!inside[j];
    }
    uint count=0u;
    if(pos&&neg)
        for(int t=0;t<6;++t){
            ivec2 e=cavTetra(t);
            int ic=(inside[0]?1:0)+(inside[e.x]?1:0)+(inside[e.y]?1:0)+(inside[6]?1:0);
            if(ic==1||ic==3)count+=1u;else if(ic==2)count+=2u;
        }
    counts[i]=count;
)S";
inline constexpr char kEmitFunctions[] = R"S(
struct CavV { ivec3 rel; vec3 n; bool tie; };
int cavRound(uvec2 originAxis,int relA,int num,int den){
    // a + num / den rounded half away from zero, den != 0 (relA, result relative to originAxis).
    if(den<0){num=-num;den=-den;}
    int qf=num>=0?num/den:-((-num+den-1)/den);
    int rem=num-qf*den;
    int b=relA+qf;
    if(2*rem<den)return b;
    if(2*rem>den)return b+1;
    return xNegative(xAdd(originAxis,L(b)))?b:b+1;
}
)S";
// Per cube: write its candidate triangles at offsets[i] (CPU order), 18 floats + 10 ints per triangle.
inline constexpr char kEmit[] = R"S(
    uint res3=p.chunk.x;uint n=res3+1u;
    if(i>=res3*res3*res3)return;
    uint x=i%res3,y=(i/res3)%res3,z=i/(res3*res3);
    int sp=int(p.chunk.y);
    uvec2 ox=uvec2(p.origin.x,p.origin.y),oy=uvec2(p.origin.z,p.origin.w),oz=uvec2(p.originZ.x,p.originZ.y);
    int val[8];ivec3 rel[8];bool pos=false,neg=false;
    for(int j=0;j<8;++j){
        ivec3 c=cavCorner(j);
        uvec2 v=samples[((z+uint(c.z))*n+(y+uint(c.y)))*n+(x+uint(c.x))];
        val[j]=int(v.x);
        rel[j]=ivec3((int(x)+c.x)*sp,(int(y)+c.y)*sp,(int(z)+c.z)*sp);
        pos=pos||val[j]>0;neg=neg||val[j]<=0;
    }
    if(!(pos&&neg))return;
    uint slot=offsets[i];
    int d=max(1,sp/2);
    for(int t=0;t<6;++t){
        ivec2 e=cavTetra(t);
        int tv[4];tv[0]=0;tv[1]=e.x;tv[2]=e.y;tv[3]=6;
        int ins[4],outs[4];int ic=0,oc=0;
        for(int j=0;j<4;++j){if(val[tv[j]]>0){ins[ic]=tv[j];ic++;}else{outs[oc]=tv[j];oc++;}}
        if(ic==0||ic==4)continue;
        int ntri=ic==2?2:1;
        // edge endpoints per triangle vertex (a, b): CPU edge(i, j) = vert(c[i], c[j])
        for(int k=0;k<ntri;++k){
            int ea[3],eb[3];
            bool reverse=false;
            if(ic==1){ea[0]=ins[0];eb[0]=outs[0];ea[1]=ins[0];eb[1]=outs[1];ea[2]=ins[0];eb[2]=outs[2];}
            else if(ic==3){ea[0]=outs[0];eb[0]=ins[0];ea[1]=outs[0];eb[1]=ins[1];ea[2]=outs[0];eb[2]=ins[2];}
            else if(k==0){ea[0]=ins[0];eb[0]=outs[0];ea[1]=ins[0];eb[1]=outs[1];ea[2]=ins[1];eb[2]=outs[0];}
            else{ea[0]=ins[0];eb[0]=outs[1];ea[1]=ins[1];eb[1]=outs[1];ea[2]=ins[1];eb[2]=outs[0];}
            // orientation of the sampled tetrahedron (CPU orientation(origin, i, j, k))
            int o0,o1,o2,o3;
            if(ic==1){o0=ins[0];o1=outs[0];o2=outs[1];o3=outs[2];}
            else if(ic==3){o0=outs[0];o1=ins[0];o2=ins[1];o3=ins[2];}
            else{o0=ins[0];o1=outs[0];o2=outs[1];o3=ins[1];}
            ivec3 a1=cavCorner(o1)-cavCorner(o0),a2=cavCorner(o2)-cavCorner(o0),a3=cavCorner(o3)-cavCorner(o0);
            int det=a1.x*(a2.y*a3.z-a2.z*a3.y)-a1.y*(a2.x*a3.z-a2.z*a3.x)+a1.z*(a2.x*a3.y-a2.y*a3.x);
            reverse=ic==3?det>0:det<0;
            CavV vv[3];
            for(int m=0;m<3;++m){
                int A=ea[m],B=eb[m];
                int num=val[A],den=val[A]-val[B];
                ivec3 D=rel[B]-rel[A];
                ivec3 r;bool tie=false;
                r.x=D.x==0?rel[A].x:cavRound(ox,rel[A].x,D.x*num,den);
                r.y=D.y==0?rel[A].y:cavRound(oy,rel[A].y,D.y*num,den);
                r.z=D.z==0?rel[A].z:cavRound(oz,rel[A].z,D.z*num,den);
                if(D.x!=0&&2*(abs(D.x*num)%abs(den))==abs(den))tie=true;
                if(D.y!=0&&2*(abs(D.y*num)%abs(den))==abs(den))tie=true;
                if(D.z!=0&&2*(abs(D.z*num)%abs(den))==abs(den))tie=true;
                C3 P;P.x=xAdd(ox,L(r.x));P.y=xAdd(oy,L(r.y));P.z=xAdd(oz,L(r.z));
                C3 Q=P;
                Q.x=xAdd(P.x,L(d));uvec2 fxp=cavField(s,Q);Q.x=xSub(P.x,L(d));uvec2 fxm=cavField(s,Q);Q=P;
                Q.y=xAdd(P.y,L(d));uvec2 fyp=cavField(s,Q);Q.y=xSub(P.y,L(d));uvec2 fym=cavField(s,Q);Q=P;
                Q.z=xAdd(P.z,L(d));uvec2 fzp=cavField(s,Q);Q.z=xSub(P.z,L(d));uvec2 fzm=cavField(s,Q);
                vec3 g=vec3(float(int(xSub(fxp,fxm).x)),float(int(xSub(fyp,fym).x)),float(int(xSub(fzp,fzm).x)));
                float len=sqrt(g.x*g.x+g.y*g.y+g.z*g.z);
                vv[m].rel=r;vv[m].tie=tie;
                vv[m].n=len>0.0?-g/len:vec3(0.0,1.0,0.0);
            }
            ivec3 u=vv[1].rel-vv[0].rel,w=vv[2].rel-vv[0].rel;
            bool culled=u.y*w.z==u.z*w.y&&u.z*w.x==u.x*w.z&&u.x*w.y==u.y*w.x;
            if(reverse){CavV tmp=vv[1];vv[1]=vv[2];vv[2]=tmp;}
            for(int m=0;m<3;++m){
                uint fb=(slot*3u+uint(m))*6u;
                verts[fb]=float(vv[m].rel.x)/100.0;verts[fb+1u]=float(vv[m].rel.y)/100.0;verts[fb+2u]=float(vv[m].rel.z)/100.0;
                verts[fb+3u]=vv[m].n.x;verts[fb+4u]=vv[m].n.y;verts[fb+5u]=vv[m].n.z;
                uint ib=slot*10u+uint(m)*3u;
                tris[ib]=vv[m].rel.x;tris[ib+1u]=vv[m].rel.y;tris[ib+2u]=vv[m].rel.z;
            }
            tris[slot*10u+9u]=(culled?1:0)|((vv[0].tie||vv[1].tie||vv[2].tie)?2:0);
            slot++;
        }
    }
)S";
inline constexpr char kParams[] = "uvec4 info; uvec4 chance; uvec4 band; uvec4 chunk; uvec4 origin; uvec4 originZ;";
inline std::string src(bool metal, std::initializer_list<spatial::GpuKernelBinding> b, const std::string& body, bool emit = false) {
    const std::string decl = std::string(spatial::kGpuFixedFunctions) + kGpuInt64Functions + kField + (emit ? kEmitFunctions : "");
    return spatial::gpuKernelSource(metal, b, kParams, decl, std::string(kSettings) + body);
}
} // namespace gpu_cave_detail

// Exclusive prefix of the per-cube counts; returns the triangle total.
inline uint32_t gpuCavePrefix(const std::vector<uint32_t>& counts, std::vector<uint32_t>& offsets) {
    offsets.resize(counts.size());
    uint32_t total = 0;
    for (size_t i = 0; i < counts.size(); ++i) { offsets[i] = total; total += counts[i]; }
    return total;
}
// Candidate triangles (18 floats and 10 ints each) to the CPU mesh layout, dropping culled facets.
inline CaveMesh gpuCaveCompact(ChunkKey3 key, const std::vector<float>& verts, const std::vector<int32_t>& tris, uint32_t total,
                               size_t* ties = nullptr) {
    CaveMesh out; out.key = key;
    size_t tieCount = 0;
    for (uint32_t t = 0; t < total; ++t) {
        const int32_t flag = tris[size_t(t) * 10 + 9];
        if (flag & 2) ++tieCount;
        if (flag & 1) continue;
        const uint32_t base = uint32_t(out.vertices.size());
        for (int m = 0; m < 3; ++m) {
            const float* v = verts.data() + (size_t(t) * 3 + size_t(m)) * 6;
            out.vertices.push_back({v[0], v[1], v[2], v[3], v[4], v[5]});
        }
        out.indices.insert(out.indices.end(), {base, base + 1, base + 2});
    }
    if (ties) *ties = tieCount;
    return out;
}

class GpuCaveMesh {
    spatial::GpuKernelSet set_;
    enum K { Points, Grid, Count, Emit };
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 4); }
    // Chunk mesh kernels (gridValues, countTriangles, emitTriangles). Off on Adreno: the Galaxy A05s (Adreno 610)
    // loses the device (KGSL timestamp timeout) in the chunk grid and emit dispatches, so cave chunks are meshed on
    // the CPU there (generateCaveMesh) until the cheaper per-edge kernels land. Point density (field) still runs.
    static bool meshSupported(const gfx::Device& d) {
        return supported(d) && d.info().name.find("Adreno") == std::string::npos;
    }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        using namespace gpu_cave_detail;
        auto pair = [](std::initializer_list<spatial::GpuKernelBinding> b, const char* body, uint32_t n, bool emit = false) {
            return spatial::GpuKernelSet::Source{src(true, b, body, emit), src(false, b, body, emit), n};
        };
        return set_.initialize(d, {
            pair({{"uvec2", "pts"}, {"uvec2", "res", false}}, kPoints, 2),
            pair({{"uvec2", "res", false}}, kGrid, 1),
            pair({{"uvec2", "samples"}, {"uint", "counts", false}}, kCount, 2),
            pair({{"uvec2", "samples"}, {"uint", "offsets"}, {"float", "verts", false}, {"int", "tris", false}}, kEmit, 4, true),
        }, "GPU cave density and mesh");
    }
    // points: 3 x int64 per point; values: int64 per point (caveFieldCmUnchecked). p from gpuCaveParams(s, count).
    bool field(gfx::Device& d, gfx::BufferHandle points, gfx::BufferHandle values, const GpuCaveParams& p) {
        const uint32_t n = p.info[0];
        if (!set_.ready(d) || !d.frameSerial() || !n || n > spatial::kMaxGpuQueryEntries || !spatial::gpuBuffersDistinct({points, values})) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, points, size_t(n) * 24) || !bufferFits(d, values, size_t(n) * 8)) return false;
        return set_.encode(d, Points, {points, values}, &p, sizeof p, n);
    }
    static uint32_t sampleCount(const GpuCaveParams& p) { const uint32_t n = p.chunk[0] + 1; return n * n * n; }
    static uint32_t cubeCount(const GpuCaveParams& p) { return p.chunk[0] * p.chunk[0] * p.chunk[0]; }
    // samples: int64 per lattice node ((resolution+1)^3, x fastest). p from gpuCaveChunkParams.
    bool gridValues(gfx::Device& d, gfx::BufferHandle samples, const GpuCaveParams& p) {
        if (!set_.ready(d) || !meshSupported(d) || !d.frameSerial() || !p.chunk[0]) return false;
        if (!spatial::gpu_query_detail::bufferFits(d, samples, size_t(sampleCount(p)) * 8)) return false;
        return set_.encode(d, Grid, {samples}, &p, sizeof p, sampleCount(p));
    }
    bool countTriangles(gfx::Device& d, gfx::BufferHandle samples, gfx::BufferHandle counts, const GpuCaveParams& p) {
        if (!set_.ready(d) || !meshSupported(d) || !d.frameSerial() || !p.chunk[0] || !spatial::gpuBuffersDistinct({samples, counts})) return false;
        if (!spatial::gpu_query_detail::bufferFits(d, counts, size_t(cubeCount(p)) * 4)) return false;
        return set_.encode(d, Count, {samples, counts}, &p, sizeof p, cubeCount(p));
    }
    // offsets: gpuCavePrefix of the counts; verts: 18 floats and tris: 10 ints per candidate triangle.
    bool emitTriangles(gfx::Device& d, gfx::BufferHandle samples, gfx::BufferHandle offsets, gfx::BufferHandle verts,
                       gfx::BufferHandle tris, uint32_t total, const GpuCaveParams& p) {
        if (!set_.ready(d) || !meshSupported(d) || !d.frameSerial() || !p.chunk[0] || !total || !spatial::gpuBuffersDistinct({samples, offsets, verts, tris})) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, verts, size_t(total) * 72) || !bufferFits(d, tris, size_t(total) * 40)) return false;
        return set_.encode(d, Emit, {samples, offsets, verts, tris}, &p, sizeof p, cubeCount(p));
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::terraweave::caverns
