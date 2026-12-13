#pragma once
// GPU twins of the TerraWeave Caverns density and marching-tetrahedra mesh (engine/world/TerraWeaveCavernsMesh.h),
// Vulkan / GLES 3.1 / Metal from one kernel body. Both are bit-identical to the CPU.
//  - Density (points and chunk grid): caveFieldCmUnchecked. The field is the signed-centimetre authority, so every
//    hash, floor division, Q16 projection and truncating division gives the CPU's int64 result. Values that provably
//    fit 32 bits take int32 paths (the chance roll, the jitter, floor division of in-range coordinates, the Q16
//    projection as a 16-step division, the final division by 2r); anything else falls back to the int64 emulation
//    of engine/core/GpuInt64.h. The hash mixes of a cell's coordinates are shared by its five salted hashes.
//  - Mesh: one thread per crossing lattice edge (edgeVertices: the exact rational crossing rounded half away from
//    zero, a tie flag, the integer field gradient at +-spacing/2), then one cheap thread per cube (emitTriangles:
//    the CPU's classification, triangle order and orientation, as references to edge vertices). gpuCaveCompact on the
//    CPU turns the references into the CaveMesh with the CPU's formulas: normals from the integer gradients in
//    double, the zero-area cull, and the rare tie vertices (exact x.5, where the CPU's double llround decides)
//    recomputed by caveEdgeVertex in the mesher's own argument order. The result equals generateCaveMesh exactly.
// Flow: gridValues (n+1)^3 samples -> countTriangles per cube and edgeMasks per node -> CPU gpuCavePrefix and
// gpuCaveEdgeTable -> edgeVertices -> emitTriangles -> gpuCaveCompact.
// Mobile GPUs kill long dispatches (Adreno 610: KGSL timestamp timeout). gridValues and edgeVertices take a window
// (first, count) so a chunk can be split over several submissions; kGridPassSamples / kEdgePassVertices are the
// recommended sizes. Per-thread work is bounded: one field evaluation per sample, six per edge vertex, none in emit.
#include "engine/core/GpuInt64.h"
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include "engine/world/TerraWeaveCavernsMesh.h"
#include <algorithm>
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
// hash(seed, x, y, z, salt) = mix(seed ^ mix(x + kx) ^ mix(y + ky) ^ mix(z + kz) ^ mix(salt)). base is everything
// before the salt; the salt mixes are constants: mix(11), mix(19), mix(101 + axis).
uvec2 cavMixAxis(uvec2 v,int axis){
    uvec2 k=uvec2(0x7f4a7c15u,0x9e3779b9u);
    if(axis==1)k=uvec2(0xd192ed03u,0xd1b54a32u);
    if(axis==2)k=uvec2(0x133111ebu,0x94d049bbu);
    return cavMix(xAdd(v,k));
}
uvec2 cavSalted(uvec2 base,uvec2 saltMix){return cavMix(lXor(base,saltMix));}
uvec2 cavSaltTunnel(int axis){
    if(axis==0)return uvec2(0x47130317u,0xa7d485d7u);
    if(axis==1)return uvec2(0xfc81e7f3u,0x973d7f79u);
    return uvec2(0xeb969d89u,0x51b6e610u);
}
bool cavFits32(uvec2 a){return a.y==((a.x&0x80000000u)!=0u?0xffffffffu:0u);}
uint cavMag(int v){return v<0?uint(-(v+1))+1u:uint(v);}
// C++ truncating a / b for int32 a and b > 0 (GLSL leaves negative integer division to the implementation).
int cavDivTrunc(int a,uint b){uint q=cavMag(a)/b;return a<0?-int(q):int(q);}
uvec2 cavFloorDiv(uvec2 a,int b){
    if(cavFits32(a)){
        int v=int(a.x);uint m=cavMag(v),ub=uint(b);
        return L(v>=0?int(m/ub):-int((m+ub-1u)/ub));
    }
    uvec2 q=uvec2(0u,0u),r=uvec2(0u,0u);xDivMod(a,L(b),q,r);
    return xNegative(r)?xSub(q,L(1)):q;
}
// (v & 65535) * 2 - 65535 times spread (<= 1250, validate) fits int32.
uvec2 cavJitter(uvec2 v,int spread){return L(cavDivTrunc((int(v.x&65535u)*2-65535)*spread,65535u));}
C3 cavCenter(CavS s,uvec2 base,uvec2 cx,uvec2 cy,uvec2 cz){
    uvec2 h=cavSalted(base,uvec2(0xf53abb6du,0x3462d848u));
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
    // t = clamp(dp * 65536 / den, 0, 65536): 0 for dp <= 0, 65536 for dp >= den, else a 16-bit quotient.
    uvec2 t=uvec2(0u,0u);
    if(xIsZero(den)||!xPositive(dp))t=uvec2(0u,0u);
    else if(!xLt(dp,den))t=L(65536);
    else if(den.y==0u&&den.x<0x80000000u){
        uint rr=dp.x,dd=den.x,qq=0u;
        for(int k=0;k<16;++k){rr=rr<<1;qq=qq<<1;if(rr>=dd){rr=rr-dd;qq=qq|1u;}}
        t=uvec2(qq,0u);
    }else t=xClamp(lDiv(lMul(dp,L(65536)),den),uvec2(0u,0u),L(65536));
    uvec2 ex=xSub(vx,lDivP2(lMul(dx,t),16u)),ey=xSub(vy,lDivP2(lMul(dy,t),16u)),ez=xSub(vz,lDivP2(lMul(dz,t),16u));
    uvec2 num=xSub(xSub(xSub(L(r*r),lMul(ex,ex)),lMul(ey,ey)),lMul(ez,ez));
    // clamp(num / (2r), -100000, 100000): |num| < 100000 * 2r <= 1e9 is the only case that divides.
    int r2=2*r;
    if(xLe(num,L(-100000*r2)))return L(-100000);
    if(!xLt(num,L(100000*r2)))return L(100000);
    return L(cavDivTrunc(int(num.x),uint(r2)));
}
// hash % 1000 from 32-bit halves: 2^32 % 1000 = 296.
uint cavChanceRoll(uvec2 h){return ((h.y%1000u)*296u+h.x%1000u)%1000u;}
// caveFieldCmUnchecked
uvec2 cavField(CavS s,C3 p){
    if(xLt(p.y,s.minY)||!xLt(p.y,s.maxY))return L(-100000);
    uvec2 cx=cavFloorDiv(p.x,s.cell),cy=cavFloorDiv(p.y,s.cell),cz=cavFloorDiv(p.z,s.cell);
    uvec2 best=L(-100000);
    for(int dz=-1;dz<=1;++dz)
    for(int dy=-1;dy<=1;++dy)
    for(int dx=-1;dx<=1;++dx){
        uvec2 x=xAdd(cx,L(dx)),y=xAdd(cy,L(dy)),z=xAdd(cz,L(dz));
        uvec2 mx=cavMixAxis(x,0),my=cavMixAxis(y,1),mz=cavMixAxis(z,2);
        uvec2 base=lXor(lXor(lXor(s.seed,mx),my),mz);
        C3 a=cavCenter(s,base,x,y,z);
        if(cavChanceRoll(cavSalted(base,uvec2(0x9841f857u,0xe34a1ed0u)))<s.chamberChance)best=xMax(best,cavEval(p,a,a,s.chamberR));
        for(int axis=0;axis<3;++axis){
            if(cavChanceRoll(cavSalted(base,cavSaltTunnel(axis)))>=s.tunnelChance)continue;
            uvec2 nx=x,ny=y,nz=z,nmx=mx,nmy=my,nmz=mz;
            uvec2 moved=cavMixAxis(xAdd(axis==0?x:axis==1?y:z,L(1)),axis);
            if(axis==0){nx=xAdd(x,L(1));nmx=moved;}
            if(axis==1){ny=xAdd(y,L(1));nmy=moved;}
            if(axis==2){nz=xAdd(z,L(1));nmz=moved;}
            C3 b=cavCenter(s,lXor(lXor(lXor(s.seed,nmx),nmy),nmz),nx,ny,nz);
            best=xMax(best,cavEval(p,a,b,s.tunnelR));
        }
    }
    return xMin(xMin(best,xSub(p.y,s.minY)),xSub(s.maxY,p.y));
}
// Cube corners and the six tetrahedra of generateCaveMeshSampled (kCaveCorners, kCaveTetra).
ivec3 cavCorner(int j){return ivec3(((j+1)>>1)&1,(j>>1)&1,j>>2);}
ivec2 cavTetra(int t){
    if(t==0)return ivec2(1,2);
    if(t==1)return ivec2(2,3);
    if(t==2)return ivec2(3,7);
    if(t==3)return ivec2(7,4);
    if(t==4)return ivec2(4,5);
    return ivec2(5,1);
}
// The seven lattice edge directions of the tetrahedra from a node (kCaveEdgeDirs): every tetrahedron edge runs
// along +x, +y, +z, +x+y, +x+z, +y+z or +x+y+z from its lower endpoint.
ivec3 cavEdgeDir(int k){
    if(k==0)return ivec3(1,0,0);
    if(k==1)return ivec3(0,1,0);
    if(k==2)return ivec3(0,0,1);
    if(k==3)return ivec3(1,1,0);
    if(k==4)return ivec3(1,0,1);
    if(k==5)return ivec3(0,1,1);
    return ivec3(1,1,1);
}
int cavEdgeType(ivec3 d){
    int code=d.x+2*d.y+4*d.z;
    if(code==1)return 0;
    if(code==2)return 1;
    if(code==4)return 2;
    if(code==3)return 3;
    if(code==5)return 4;
    if(code==6)return 5;
    return 6;
}
uint cavBits7(uint m){m=m-((m>>1)&0x55u);m=(m&0x33u)+((m>>2)&0x33u);return (m+(m>>4))&0x0fu;}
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
// Samples [chunk.z, chunk.w) of the lattice (window from GpuCaveMesh::gridValues).
inline constexpr char kGrid[] = R"S(
    uint n=p.chunk.x+1u;
    uint g=i+p.chunk.z;
    if(g>=p.chunk.w||g>=n*n*n)return;
    int sp=int(p.chunk.y);
    C3 q;
    q.x=xAdd(uvec2(p.origin.x,p.origin.y),L(int(g%n)*sp));
    q.y=xAdd(uvec2(p.origin.z,p.origin.w),L(int((g/n)%n)*sp));
    q.z=xAdd(uvec2(p.originZ.x,p.originZ.y),L(int(g/(n*n))*sp));
    res[g]=cavField(s,q);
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
// Per lattice node: bit k set when the edge along cavEdgeDir(k) stays in the chunk and changes sign (v > 0 inside).
inline constexpr char kEdgeMask[] = R"S(
    uint res3=p.chunk.x;uint n=res3+1u;
    if(i>=n*n*n)return;
    uint x=i%n,y=(i/n)%n,z=i/(n*n);
    bool in0=xPositive(samples[i]);
    uint mask=0u;
    for(int k=0;k<7;++k){
        ivec3 e=cavEdgeDir(k);
        uint ux=x+uint(e.x),uy=y+uint(e.y),uz=z+uint(e.z);
        if(ux>res3||uy>res3||uz>res3)continue;
        if(xPositive(samples[(uz*n+uy)*n+ux])!=in0)mask=mask|(1u<<uint(k));
    }
    masks[i]=mask;
)S";
inline constexpr char kEdgeFunctions[] = R"S(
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
// Per crossing edge [chunk.z, chunk.w) of gpuCaveEdgeTable's list: ids[e] = node * 8 + direction. Writes 8 ints at
// edges[e * 8]: crossing x, y, z (cm from the chunk origin), field gradient x, y, z, the id, tie flag.
// D * va fits int32: |D| <= 10000 cm, |va| <= 100000.
inline constexpr char kEdgeVerts[] = R"S(
    uint e=i+p.chunk.z;
    if(e>=p.chunk.w)return;
    uint n=p.chunk.x+1u;
    int sp=int(p.chunk.y);
    uvec2 ox=uvec2(p.origin.x,p.origin.y),oy=uvec2(p.origin.z,p.origin.w),oz=uvec2(p.originZ.x,p.originZ.y);
    uint id=ids[e];
    uint node=id>>3;int k=int(id&7u);
    uint x=node%n,y=(node/n)%n,z=node/(n*n);
    ivec3 dir=cavEdgeDir(k);
    uint upper=((z+uint(dir.z))*n+(y+uint(dir.y)))*n+(x+uint(dir.x));
    int va=int(samples[node].x),vb=int(samples[upper].x);
    ivec3 relA=ivec3(int(x)*sp,int(y)*sp,int(z)*sp);
    ivec3 D=dir*sp;
    int num=va,den=va-vb;
    ivec3 r=relA;
    bool tie=false;
    if(D.x!=0){r.x=cavRound(ox,relA.x,D.x*num,den);tie=tie||2*(abs(D.x*num)%abs(den))==abs(den);}
    if(D.y!=0){r.y=cavRound(oy,relA.y,D.y*num,den);tie=tie||2*(abs(D.y*num)%abs(den))==abs(den);}
    if(D.z!=0){r.z=cavRound(oz,relA.z,D.z*num,den);tie=tie||2*(abs(D.z*num)%abs(den))==abs(den);}
    C3 P;P.x=xAdd(ox,L(r.x));P.y=xAdd(oy,L(r.y));P.z=xAdd(oz,L(r.z));
    // Central differences at +-d, one cavField call site in a loop (inlined copies made Adreno fault).
    int d=max(1,sp/2);
    int gx=0,gy=0,gz=0;uvec2 fPlus=uvec2(0u,0u);
    for(int a=0;a<6;++a){
        int ax=a>>1;bool plus=(a&1)==0;
        C3 Q=P;
        uvec2 delta=plus?L(d):L(-d);
        if(ax==0)Q.x=xAdd(P.x,delta);
        if(ax==1)Q.y=xAdd(P.y,delta);
        if(ax==2)Q.z=xAdd(P.z,delta);
        uvec2 f=cavField(s,Q);
        if(plus){fPlus=f;continue;}
        int diff=int(xSub(fPlus,f).x);
        if(ax==0)gx=diff;
        if(ax==1)gy=diff;
        if(ax==2)gz=diff;
    }
    uint o=e*8u;
    edges[o]=r.x;edges[o+1u]=r.y;edges[o+2u]=r.z;
    edges[o+3u]=gx;edges[o+4u]=gy;edges[o+5u]=gz;
    edges[o+6u]=int(id);edges[o+7u]=tie?1:0;
)S";
// Per cube: its candidate triangles at offsets[i] in the CPU's order, 3 ints each (output vertex order, after the
// orientation swap): edge vertex index * 2 + 1 when the mesher's call is vert(upper, lower). No array is indexed by
// data (Adreno miscompiles that): corner signs are a bit mask, tetrahedron corner lists 4 bits per entry.
inline constexpr char kEmit[] = R"S(
    uint res3=p.chunk.x;uint n=res3+1u;
    if(i>=res3*res3*res3)return;
    uint x=i%res3,y=(i/res3)%res3,z=i/(res3*res3);
    uint inside=0u;
    for(int j=0;j<8;++j){
        ivec3 c=cavCorner(j);
        if(xPositive(samples[((z+uint(c.z))*n+(y+uint(c.y)))*n+(x+uint(c.x))]))inside=inside|(1u<<uint(j));
    }
    if(inside==0u||inside==255u)return;
    uint slot=offsets[i];
    for(int t=0;t<6;++t){
        ivec2 e=cavTetra(t);
        int ins=0,outs=0,ic=0,oc=0;
        if((inside&1u)!=0u){ic++;}else{oc++;}
        if(((inside>>uint(e.x))&1u)!=0u){ins|=e.x<<(4*ic);ic++;}else{outs|=e.x<<(4*oc);oc++;}
        if(((inside>>uint(e.y))&1u)!=0u){ins|=e.y<<(4*ic);ic++;}else{outs|=e.y<<(4*oc);oc++;}
        if(((inside>>6u)&1u)!=0u){ins|=6<<(4*ic);ic++;}else{outs|=6<<(4*oc);oc++;}
        if(ic==0||ic==4)continue;
        int in0=ins&15,in1=(ins>>4)&15,in2=(ins>>8)&15;
        int out0=outs&15,out1=(outs>>4)&15,out2=(outs>>8)&15;
        int ntri=ic==2?2:1;
        for(int k=0;k<ntri;++k){
            // mesher's edge(a, b) per triangle vertex, 4 bits per vertex
            int ea,eb;
            if(ic==1){ea=in0|(in0<<4)|(in0<<8);eb=out0|(out1<<4)|(out2<<8);}
            else if(ic==3){ea=out0|(out0<<4)|(out0<<8);eb=in0|(in1<<4)|(in2<<8);}
            else if(k==0){ea=in0|(in0<<4)|(in1<<8);eb=out0|(out1<<4)|(out0<<8);}
            else{ea=in0|(in1<<4)|(in1<<8);eb=out1|(out1<<4)|(out0<<8);}
            // orientation of the sampled tetrahedron (CPU orientation(origin, i, j, k))
            int o0,o1,o2,o3;
            if(ic==1){o0=in0;o1=out0;o2=out1;o3=out2;}
            else if(ic==3){o0=out0;o1=in0;o2=in1;o3=in2;}
            else{o0=in0;o1=out0;o2=out1;o3=in1;}
            ivec3 a1=cavCorner(o1)-cavCorner(o0),a2=cavCorner(o2)-cavCorner(o0),a3=cavCorner(o3)-cavCorner(o0);
            int det=a1.x*(a2.y*a3.z-a2.z*a3.y)-a1.y*(a2.x*a3.z-a2.z*a3.x)+a1.z*(a2.x*a3.y-a2.y*a3.x);
            bool reverse=ic==3?det>0:det<0;
            for(int m=0;m<3;++m){
                int A=(ea>>(4*m))&15,B=(eb>>(4*m))&15;
                ivec3 cA=cavCorner(A),cB=cavCorner(B);
                ivec3 lo=min(cA,cB);
                int k7=cavEdgeType(abs(cB-cA));
                uint node=((z+uint(lo.z))*n+(y+uint(lo.y)))*n+(x+uint(lo.x));
                uint entry=table[node];
                uint ev=(entry>>7)+cavBits7((entry&127u)&((1u<<uint(k7))-1u));
                bool aUpper=cA.x+cA.y+cA.z>cB.x+cB.y+cB.z;
                uint om=uint(m);
                if(reverse&&m==1)om=2u;
                if(reverse&&m==2)om=1u;
                tris[slot*3u+om]=int(ev*2u+(aUpper?1u:0u));
            }
            slot++;
        }
    }
)S";
inline constexpr char kParams[] = "uvec4 info; uvec4 chance; uvec4 band; uvec4 chunk; uvec4 origin; uvec4 originZ;";
inline std::string src(bool metal, std::initializer_list<spatial::GpuKernelBinding> b, const std::string& body, bool edge = false) {
    const std::string decl = std::string(spatial::kGpuFixedFunctions) + kGpuInt64Functions + kField + (edge ? kEdgeFunctions : "");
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
// Edge vertex table from the per-node crossing masks (GpuCaveMesh::edgeMasks): table[node] = first edge vertex << 7 |
// mask, ids[e] = node * 8 + direction for each crossing edge in node order. Returns the edge vertex count.
inline uint32_t gpuCaveEdgeTable(const std::vector<uint32_t>& masks, std::vector<uint32_t>& table, std::vector<uint32_t>& ids) {
    table.resize(masks.size());
    ids.clear();
    for (size_t node = 0; node < masks.size(); ++node) {
        const uint32_t mask = masks[node] & 127u;
        table[node] = uint32_t(ids.size()) << 7 | mask;
        for (uint32_t k = 0; k < 7; ++k)
            if (mask >> k & 1u) ids.push_back(uint32_t(node) << 3 | k);
    }
    return uint32_t(ids.size());
}
inline constexpr int kCaveEdgeDirs[7][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 0}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1}};
// Edge vertices (8 ints each, GpuCaveMesh::edgeVertices) and candidate triangles (3 references each,
// emitTriangles) to the CPU mesh: same vertices, normals, culling and layout as generateCaveMeshSampled with field.
// ties (optional) counts triangle vertices that sat on an exact x.5 and were recomputed on the CPU.
template <class Field>
inline CaveMesh gpuCaveCompact(const Field& field, ChunkKey3 key, uint32_t resolution, int32_t spacingCm, const std::vector<int32_t>& edges,
                               const std::vector<int32_t>& tris, uint32_t total, size_t* ties = nullptr) {
    CaveMesh out; out.key = key;
    const int64_t span = int64_t(resolution) * spacingCm;
    const PointCm origin{key.x * span, key.y * span, key.z * span};
    const uint32_t n = resolution + 1;
    size_t tieCount = 0;
    const auto vertex = [&](int32_t ref) -> MeshVertex {
        const int32_t* e = edges.data() + size_t(uint32_t(ref) >> 1) * 8;
        if (!e[7]) return caveMeshVertex({origin.x + e[0], origin.y + e[1], origin.z + e[2]}, origin, double(e[3]), double(e[4]), double(e[5]));
        ++tieCount;
        const uint32_t node = uint32_t(e[6]) >> 3, k = uint32_t(e[6]) & 7u;
        const PointCm lo{origin.x + int64_t(node % n) * spacingCm, origin.y + int64_t(node / n % n) * spacingCm,
                         origin.z + int64_t(node / (n * n)) * spacingCm};
        const PointCm hi{lo.x + kCaveEdgeDirs[k][0] * spacingCm, lo.y + kCaveEdgeDirs[k][1] * spacingCm, lo.z + kCaveEdgeDirs[k][2] * spacingCm};
        const int64_t vlo = field(lo), vhi = field(hi);
        return ref & 1 ? caveEdgeVertex(field, origin, spacingCm, hi, vhi, lo, vlo) : caveEdgeVertex(field, origin, spacingCm, lo, vlo, hi, vhi);
    };
    for (uint32_t t = 0; t < total; ++t) {
        const int32_t* r = tris.data() + size_t(t) * 3;
        const MeshVertex a = vertex(r[0]), b = vertex(r[1]), c = vertex(r[2]);
        if (caveFacetDegenerate(a, b, c)) continue;
        const uint32_t base = uint32_t(out.vertices.size());
        out.vertices.insert(out.vertices.end(), {a, b, c});
        out.indices.insert(out.indices.end(), {base, base + 1, base + 2});
    }
    if (ties) *ties = tieCount;
    return out;
}
inline CaveMesh gpuCaveCompact(const Settings& s, ChunkKey3 key, uint32_t resolution, int32_t spacingCm, const std::vector<int32_t>& edges,
                               const std::vector<int32_t>& tris, uint32_t total, size_t* ties = nullptr) {
    return gpuCaveCompact([&](PointCm p) { return caveFieldCmUnchecked(s, p); }, key, resolution, spacingCm, edges, tris, total, ties);
}

class GpuCaveMesh {
    spatial::GpuKernelSet set_;
    enum K { Points, Grid, Count, EdgeMask, EdgeVerts, Emit };
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 4); }
    // Chunk mesh kernels. Every per-thread cost is bounded (see the header), so they run on every supported device.
    static bool meshSupported(const gfx::Device& d) { return supported(d); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        using namespace gpu_cave_detail;
        auto pair = [](std::initializer_list<spatial::GpuKernelBinding> b, const char* body, uint32_t n, bool edge = false) {
            return spatial::GpuKernelSet::Source{src(true, b, body, edge), src(false, b, body, edge), n};
        };
        return set_.initialize(d, {
            pair({{"uvec2", "pts"}, {"uvec2", "res", false}}, kPoints, 2),
            pair({{"uvec2", "res", false}}, kGrid, 1),
            pair({{"uvec2", "samples"}, {"uint", "counts", false}}, kCount, 2),
            pair({{"uvec2", "samples"}, {"uint", "masks", false}}, kEdgeMask, 2),
            pair({{"uvec2", "samples"}, {"uint", "ids"}, {"int", "edges", false}}, kEdgeVerts, 3, true),
            pair({{"uvec2", "samples"}, {"uint", "offsets"}, {"uint", "table"}, {"int", "tris", false}}, kEmit, 4),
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
    // Recommended window sizes for one submission on mobile GPUs (one field evaluation per sample, six per edge
    // vertex). Desktop GPUs can pass 0 (everything in one dispatch).
    static constexpr uint32_t kGridPassSamples = 8192;
    static constexpr uint32_t kEdgePassVertices = 2048;
    static uint32_t sampleCount(const GpuCaveParams& p) { const uint32_t n = p.chunk[0] + 1; return n * n * n; }
    static uint32_t cubeCount(const GpuCaveParams& p) { return p.chunk[0] * p.chunk[0] * p.chunk[0]; }
    static uint32_t passCount(uint32_t total, uint32_t perPass) { return perPass ? (total + perPass - 1) / perPass : (total ? 1u : 0u); }
    // samples: int64 per lattice node ((resolution+1)^3, x fastest). p from gpuCaveChunkParams. Writes samples
    // [first, first + count) (count 0 = to the end).
    bool gridValues(gfx::Device& d, gfx::BufferHandle samples, const GpuCaveParams& p, uint32_t first = 0, uint32_t count = 0) {
        if (!set_.ready(d) || !d.frameSerial() || !p.chunk[0]) return false;
        if (!spatial::gpu_query_detail::bufferFits(d, samples, size_t(sampleCount(p)) * 8)) return false;
        const uint32_t all = sampleCount(p);
        if (first >= all) return false;
        GpuCaveParams q = p;
        q.chunk[2] = first;
        q.chunk[3] = count ? std::min(all, first + count) : all;
        return set_.encode(d, Grid, {samples}, &q, sizeof q, q.chunk[3] - first);
    }
    bool countTriangles(gfx::Device& d, gfx::BufferHandle samples, gfx::BufferHandle counts, const GpuCaveParams& p) {
        if (!set_.ready(d) || !d.frameSerial() || !p.chunk[0] || !spatial::gpuBuffersDistinct({samples, counts})) return false;
        if (!spatial::gpu_query_detail::bufferFits(d, counts, size_t(cubeCount(p)) * 4)) return false;
        return set_.encode(d, Count, {samples, counts}, &p, sizeof p, cubeCount(p));
    }
    // masks: uint per lattice node, input of gpuCaveEdgeTable.
    bool edgeMasks(gfx::Device& d, gfx::BufferHandle samples, gfx::BufferHandle masks, const GpuCaveParams& p) {
        if (!set_.ready(d) || !d.frameSerial() || !p.chunk[0] || !spatial::gpuBuffersDistinct({samples, masks})) return false;
        if (!spatial::gpu_query_detail::bufferFits(d, masks, size_t(sampleCount(p)) * 4)) return false;
        return set_.encode(d, EdgeMask, {samples, masks}, &p, sizeof p, sampleCount(p));
    }
    // ids: gpuCaveEdgeTable's list (edgeCount entries); edges: 8 ints per edge vertex. Writes edge vertices
    // [first, first + count) (count 0 = to the end).
    bool edgeVertices(gfx::Device& d, gfx::BufferHandle samples, gfx::BufferHandle ids, gfx::BufferHandle edges, uint32_t edgeCount,
                      const GpuCaveParams& p, uint32_t first = 0, uint32_t count = 0) {
        if (!set_.ready(d) || !d.frameSerial() || !p.chunk[0] || first >= edgeCount || !spatial::gpuBuffersDistinct({samples, ids, edges})) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, ids, size_t(edgeCount) * 4) || !bufferFits(d, edges, size_t(edgeCount) * 32)) return false;
        GpuCaveParams q = p;
        q.chunk[2] = first;
        q.chunk[3] = count ? std::min(edgeCount, first + count) : edgeCount;
        return set_.encode(d, EdgeVerts, {samples, ids, edges}, &q, sizeof q, q.chunk[3] - first);
    }
    // offsets: gpuCavePrefix of the counts; table: gpuCaveEdgeTable; tris: 3 ints per candidate triangle.
    bool emitTriangles(gfx::Device& d, gfx::BufferHandle samples, gfx::BufferHandle offsets, gfx::BufferHandle table,
                       gfx::BufferHandle tris, uint32_t total, const GpuCaveParams& p) {
        if (!set_.ready(d) || !d.frameSerial() || !p.chunk[0] || !total || !spatial::gpuBuffersDistinct({samples, offsets, table, tris})) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, table, size_t(sampleCount(p)) * 4) || !bufferFits(d, tris, size_t(total) * 12)) return false;
        return set_.encode(d, Emit, {samples, offsets, table, tris}, &p, sizeof p, cubeCount(p));
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::terraweave::caverns
