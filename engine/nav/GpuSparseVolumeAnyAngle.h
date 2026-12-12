#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include "SparseVolumeAnyAngle.h"
#include <array>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::nav {

// GPU twins of SparseVolumeAnyAngle.h, bit-identical, from one shader body (Vulkan, GLES 3.1, Metal):
//  - Line:   sparseLineWalk, one thread per segment. Segments: 2 uvec4 per query, (a.xyz, skip bricks 0 / 1) and
//            (b.xyz, 0) as int bits. Out: uvec4 (clear, crossings, plain steps, brick jumps) per segment.
//  - Search: sparseAnyAngleSearch (Theta* or Lazy Theta*, info.y), one thread per query. Queries: 2 uvec4,
//            (start.xyz, max expansions) and (goal.xyz, 0). Results: uvec4 (status, expanded, vertex count, cost);
//            path: 2 uint per vertex (key low, key high | kGpuSparseViaLink when entered over a link), keys as
//            sparseVoxelKey. Status: 1 reached, 2 heap overflow, 4 path overflow, 8 node table full,
//            16 partial (path to the nearest expanded voxel), 32 start or goal solid. A result with 2 / 4 / 8 is
//            not a valid comparison; size the buffers with the helpers below. Resumable: with step.x pops per
//            dispatch a search that is not finished writes status 64 (pending) and keeps its state in scratch; the
//            host dispatches again with step.y = 0 until no result is pending (short submissions on mobile GPUs,
//            where one long search lost the device on Adreno). Results are identical for any budget.
// Every value is an integer: the line walk compares crossings with 32 x 32 -> 64-bit products (mul32 of
// GpuFixedPoint.h) and divides 64 / 32 bits for the brick jumps; euclid is uIsqrt of 100 * d^2 in 64 bits. The
// heap orders (f, h, key high, key low) like the CPU tuple (f, h, key), a strict total order, so the pop sequence
// and every label are identical. Labels live in a per-thread open-addressing table (4 words per voxel: key low, key
// high, g, parent slot | closed << 30 | via link << 31); its layout never changes a result, only its capacity can
// overflow. Links: the link block (gpuSparseAnyWords) follows the volume words; the LinkHeuristic weights live in
// scratch after the table.
// Volume buffer (uint): SparseNavVolume::gpuWords(), then (with links) the link block at extra.y:
//   [0] K endpoints, K x (key low, key high, endpoint) sorted by key, K x (key low, key high) by endpoint,
//   then GridLinks::gpuSection() over endpoint indices.
inline constexpr uint32_t kGpuSparseViaLink = 0x80000000u;
inline constexpr uint32_t kGpuSparseReached = 1, kGpuSparseHeapOverflow = 2, kGpuSparsePathOverflow = 4, kGpuSparseTableFull = 8,
                          kGpuSparsePartial = 16, kGpuSparseInvalid = 32, kGpuSparsePending = 64;

struct alignas(16) GpuSparseAnyParams {
    std::array<uint32_t, 4> info{};    // queries (or segments), mode (0 Theta*, 1 Lazy Theta*), table capacity, heap capacity
    std::array<uint32_t, 4> extra{};   // path capacity (vertices), link block offset, links (0 = none), scratch stride
    std::array<uint32_t, 4> step{};    // search: heap pops per dispatch (0 = run to the end), 1 = first dispatch / 0 = resume
};
// table, link weights, then 16 words of resumable search state
inline uint32_t gpuSparseAnyScratchStride(uint32_t tableCapacity, uint32_t edges) { return 4 * tableCapacity + 2 * edges + 16; }

namespace gpu_sparse_any_detail {
inline constexpr char kGlslArgs[] = "#define VB\n#define VA\n#define SB\n#define SA\n#define HB\n#define HA\n";
inline constexpr char kMetalArgs[] =
    "#define VB device const uint* vox,\n#define VA vox,\n#define SB device uint* scratch,\n#define SA scratch,\n#define HB device uvec4* heap,\n#define HA heap,\n";
// Sparse volume access and the line walk (needs the GpuFixedPoint functions).
inline constexpr char kVolume[] = R"S(
#define INF 0xffffffffu
uint satAdd(uint a,uint b){uint s=a+b;return (s<a||s==INF)?INF:s;}
bool u64Eq(uvec2 a,uvec2 b){return a.x==b.x&&a.y==b.y;}
bool kLess(uvec2 a,uvec2 b){return a.y!=b.y?a.y<b.y:a.x<b.x;}
uint sEuclid(int dx,int dy,int dz){
    uint ax=uint(abs(dx)),ay=uint(abs(dy)),az=uint(abs(dz));
    uvec2 s=xAdd(xAdd(mul32(ax,ax),mul32(ay,ay)),mul32(az,az));
    uvec2 m=mul32(s.x,100u);m.y=m.y+s.y*100u;
    return uIsqrt(m).x;
}
bool sInside(VB int x,int y,int z){
    return x>=int(vox[0])&&y>=int(vox[1])&&z>=int(vox[2])&&x<int(vox[3])&&y<int(vox[4])&&z<int(vox[5]);
}
int sFind(VB int bx,int by,int bz){
    uint B=vox[7],lo=0u,hi=B;
    while(lo<hi){
        uint m=(lo+hi)/2u;
        int kx=int(vox[8u+3u*m]),ky=int(vox[9u+3u*m]),kz=int(vox[10u+3u*m]);
        bool less=kz<bz;
        if(ky!=by)less=ky<by;
        if(kx!=bx)less=kx<bx;
        if(less)lo=m+1u;else hi=m;
    }
    if(lo<B&&int(vox[8u+3u*lo])==bx&&int(vox[9u+3u*lo])==by&&int(vox[10u+3u*lo])==bz)return int(lo);
    return -1;
}
uint sState(VB int b){
    uint st=0u;
    if(b<0){if(vox[6]!=0u)st=1u;}
    else st=vox[8u+3u*vox[7]+uint(b)]&3u;
    return st;
}
bool sSolid(VB int x,int y,int z){
    if(!sInside(VA x,y,z))return true;
    int b=sFind(VA x>>3,y>>3,z>>3);
    if(b<0)return vox[6]!=0u;
    uint B=vox[7];
    uint w=vox[8u+3u*B+uint(b)];
    uint st=w&3u;
    if(st!=2u)return st==1u;
    uint l=uint(x&7)+8u*(uint(y&7)+8u*uint(z&7));
    return ((vox[8u+4u*B+(w>>2)+(l>>5)]>>(l&31u))&1u)!=0u;
}
bool sStep(VB int cx,int cy,int cz,int dx,int dy,int dz){
    if(sSolid(VA cx+dx,cy+dy,cz+dz))return false;
    int axes=abs(dx)+abs(dy)+abs(dz);
    if(axes>1&&((dx!=0&&sSolid(VA cx+dx,cy,cz))||(dy!=0&&sSolid(VA cx,cy+dy,cz))||(dz!=0&&sSolid(VA cx,cy,cz+dz))))return false;
    return true;
}
// Component access with plain ifs: no private arrays or dynamically indexed vectors (Adreno, Galaxy A05s, lost the
// device in this kernel; the same driver mis-evaluates nested selects).
int gI(ivec3 v,int k){int r=v.x;if(k==1)r=v.y;if(k==2)r=v.z;return r;}
uint gU(uvec3 v,int k){uint r=v.x;if(k==1)r=v.y;if(k==2)r=v.z;return r;}
// sparseLineWalk: (clear, crossings, steps, jumps). Every iteration advances at least one axis, so the walk ends
// within |d.x| + |d.y| + |d.z| + 1 iterations (fixed bound).
uvec4 sLine(VB int ax,int ay,int az,int bx,int by,int bz,bool skip){
    if(sSolid(VA ax,ay,az))return uvec4(0u,0u,0u,0u);
    ivec3 a0=ivec3(ax,ay,az),dd=ivec3(bx-ax,by-ay,bz-az);
    ivec3 c=a0,sg=ivec3(1,1,1),lo=ivec3(int(vox[0]),int(vox[1]),int(vox[2])),hi=ivec3(int(vox[3]),int(vox[4]),int(vox[5]));
    if(dd.x<0)sg.x=-1;
    if(dd.y<0)sg.y=-1;
    if(dd.z<0)sg.z=-1;
    uvec3 ad=uvec3(uint(abs(dd.x)),uint(abs(dd.y)),uint(abs(dd.z))),n=uvec3(0u,0u,0u);
    uint crs=0u,steps=0u,jumps=0u;
    ivec3 ck=ivec3(0,0,0);bool have=false;uint cst=2u;
    uint bound=ad.x+ad.y+ad.z+1u;
    for(uint it=0u;it<=bound;++it){
        if(n.x==ad.x&&n.y==ad.y&&n.z==ad.z)return uvec4(1u,crs,steps,jumps);
        if(skip){
            ivec3 kb=ivec3(c.x>>3,c.y>>3,c.z>>3);
            if(!have||kb.x!=ck.x||kb.y!=ck.y||kb.z!=ck.z){ck=kb;have=true;cst=sState(VA sFind(VA kb.x,kb.y,kb.z));}
            if(cst==0u){
                uvec3 E=uvec3(0u,0u,0u);int best=-1;uint eB=0u,aB=0u;
                for(int k=0;k<3;++k){
                    uint adk=gU(ad,k);
                    if(adk==0u)continue;
                    int ckk=gI(c,k),kbk=gI(kb,k);
                    int blo=max(kbk*8,gI(lo,k)),bhi=min(kbk*8+8,gI(hi,k));
                    uint m=uint(ckk-blo);
                    if(gI(sg,k)>0)m=uint(bhi-1-ckk);
                    uint ek=gU(n,k)+m+1u;
                    if(k==0)E.x=ek;
                    if(k==1)E.y=ek;
                    if(k==2)E.z=ek;
                    if(ek>adk)continue;
                    bool take=best<0;
                    if(!take)take=uLt(mul32(2u*ek-1u,aB),mul32(2u*eB-1u,adk));
                    if(take){best=k;eB=ek;aB=adk;}
                }
                uvec3 nn=ad;
                if(best>=0){
                    for(int k=0;k<3;++k){
                        uint adk=gU(ad,k),v=0u;
                        if(k==best)v=gU(E,k)-1u;
                        else if(adk!=0u){
                            uvec2 num=xAdd(mul32(2u*eB-1u,adk),uvec2(aB-1u,0u));
                            uvec2 q=uvec2(0u,0u);uvec2 r=uvec2(0u,0u);
                            uDivMod(num,uvec2(2u*aB,0u),q,r);
                            v=q.x;
                            if(q.y!=0u||q.x>adk)v=adk;
                        }
                        if(k==0)nn.x=v;
                        if(k==1)nn.y=v;
                        if(k==2)nn.z=v;
                    }
                }
                uint prog=(nn.x-n.x)+(nn.y-n.y)+(nn.z-n.z);
                if(prog!=0u){
                    crs=crs+prog;
                    n=nn;c=a0+sg*ivec3(n);
                    jumps=jumps+1u;
                }
                if(best<0)return uvec4(1u,crs,steps,jumps);
            }
        }
        int bs=-1;uint nB=0u,aS=0u;
        for(int k=0;k<3;++k){
            uint nk=gU(n,k),adk=gU(ad,k);
            if(nk>=adk)continue;
            bool take=bs<0;
            if(!take)take=uLt(mul32(2u*nk+1u,aS),mul32(2u*nB+1u,adk));
            if(take){bs=k;nB=nk;aS=adk;}
        }
        ivec3 dl=ivec3(0,0,0);
        for(int k=0;k<3;++k){
            uint nk=gU(n,k),adk=gU(ad,k);
            if(nk>=adk)continue;
            bool on=k==bs;
            if(!on)on=u64Eq(mul32(2u*nk+1u,aS),mul32(2u*nB+1u,adk));
            if(!on)continue;
            if(k==0)dl.x=sg.x;
            if(k==1)dl.y=sg.y;
            if(k==2)dl.z=sg.z;
        }
        if(!sStep(VA c.x,c.y,c.z,dl.x,dl.y,dl.z))return uvec4(0u,crs,steps,jumps);
        uvec3 mv=uvec3(uint(abs(dl.x)),uint(abs(dl.y)),uint(abs(dl.z)));
        c=c+dl;n=n+mv;crs=crs+mv.x+mv.y+mv.z;
        steps=steps+1u;
    }
    return uvec4(0u,crs,steps,jumps);
}
uvec2 sKey(VB int x,int y,int z){
    uint rx=uint(x-int(vox[0])),ry=uint(y-int(vox[1])),rz=uint(z-int(vox[2]));
    return uvec2(((ry&0xfffu)<<20)|rz,(rx<<8)|(ry>>12));
}
ivec3 sVox(VB uvec2 k){
    return ivec3(int(vox[0])+int(k.y>>8),int(vox[1])+int(((k.y&0xffu)<<12)|(k.x>>20)),int(vox[2])+int(k.x&0xfffffu));
}
uint eucl3(ivec3 a,ivec3 b){return sEuclid(a.x-b.x,a.y-b.y,a.z-b.z);}
)S";
// Node table, heap, links.
inline constexpr char kSearchFns[] = R"S(
uint tHash(uint klo,uint khi,uint HC){uint h=(klo*0x9E3779B1u)^(khi*0x85EBCA77u);h=h^(h>>15);return h%HC;}
uint tFind(SB uint sb,uint HC,uvec2 k){
    uint s=tHash(k.x,k.y,HC);
    for(uint t=0u;t<HC;++t){
        uint b=sb+4u*s;uint kh=scratch[b+1u];
        if(kh==INF)return INF;
        if(kh==k.y&&scratch[b]==k.x)return s;
        s=s+1u;if(s==HC)s=0u;
    }
    return INF;
}
uint tInsert(SB uint sb,uint HC,uvec2 k){
    uint s=tHash(k.x,k.y,HC);
    for(uint t=0u;t<HC;++t){
        uint b=sb+4u*s;uint kh=scratch[b+1u];
        if(kh==INF){scratch[b]=k.x;scratch[b+1u]=k.y;scratch[b+2u]=INF;scratch[b+3u]=0x3fffffffu;return s;}
        if(kh==k.y&&scratch[b]==k.x)return s;
        s=s+1u;if(s==HC)s=0u;
    }
    return INF;
}
bool qLess(uvec4 a,uvec4 b){   // plain ifs (Adreno mis-evaluates nested selects)
    bool r=a.w<b.w;
    if(a.z!=b.z)r=a.z<b.z;
    if(a.y!=b.y)r=a.y<b.y;
    if(a.x!=b.x)r=a.x<b.x;
    return r;
}
bool hPush(HB uint base,uint cap,INOUT(uint) n,uvec4 e){
    if(n>=cap)return false;
    uint k=n;n=n+1u;
    while(k>0u){uint pa=(k-1u)/2u;if(!qLess(e,heap[base+pa]))break;heap[base+k]=heap[base+pa];k=pa;}
    heap[base+k]=e;
    return true;
}
uvec4 hPop(HB uint base,INOUT(uint) n){
    uvec4 top=heap[base];
    n=n-1u;
    uvec4 last=heap[base+n];
    uint k=0u;
    for(;;){
        uint c=2u*k+1u;
        if(c>=n)break;
        if(c+1u<n&&qLess(heap[base+c+1u],heap[base+c]))c=c+1u;
        if(!qLess(heap[base+c],last))break;
        heap[base+k]=heap[base+c];k=c;
    }
    if(n>0u)heap[base+k]=last;
    return top;
}
ivec3 epVox(VB uint LB,uint id){uint K=vox[LB];uint b=LB+1u+3u*K+2u*id;return sVox(VA uvec2(vox[b],vox[b+1u]));}
int epFind(VB uint LB,uvec2 k){
    uint K=vox[LB],lo=0u,hi=K;
    while(lo<hi){uint m=(lo+hi)/2u;uint b=LB+1u+3u*m;if(kLess(uvec2(vox[b],vox[b+1u]),k))lo=m+1u;else hi=m;}
    if(lo<K){uint b=LB+1u+3u*lo;if(vox[b]==k.x&&vox[b+1u]==k.y)return int(vox[b+2u]);}
    return -1;
}
uvec4 lkAt(VB uint ls,uint sec,uint j){uint n=vox[ls],b=ls+1u+sec*4u*n+4u*j;return uvec4(vox[b],vox[b+1u],vox[b+2u],vox[b+3u]);}
uint lkFirst(VB uint ls,uint sec,uint key){
    uint n=vox[ls],b=ls+1u+sec*4u*n,lo=0u,hi=n;
    while(lo<hi){uint m=(lo+hi)/2u;if(vox[b+4u*m]<key)lo=m+1u;else hi=m;}
    return lo;
}
// LinkHeuristic (target mode) over euclid: weights at scratch[wb..wb+E), done flags after them
void lkSolve(VB SB uint LB,uint wb,ivec3 goal){
    uint K=vox[LB],ls=LB+1u+5u*K,E=vox[ls];
    for(uint e=0u;e<E;++e){uvec4 x=lkAt(VA ls,2u,e);scratch[wb+e]=satAdd(x.z,eucl3(epVox(VA LB,x.y),goal));scratch[wb+E+e]=0u;}
    for(uint it=0u;it<E;++it){
        uint u=E;
        for(uint e=0u;e<E;++e)if(scratch[wb+E+e]==0u&&(u==E||scratch[wb+e]<scratch[wb+u]))u=e;
        if(u==E||scratch[wb+u]==INF)break;
        scratch[wb+E+u]=1u;
        uvec4 xu=lkAt(VA ls,2u,u);uint wu=scratch[wb+u];
        ivec3 fu=epVox(VA LB,xu.x);
        for(uint f=0u;f<E;++f){
            if(scratch[wb+E+f]!=0u)continue;
            uvec4 xf=lkAt(VA ls,2u,f);
            uint c=satAdd(satAdd(xf.z,eucl3(epVox(VA LB,xf.y),fu)),wu);
            if(c<scratch[wb+f])scratch[wb+f]=c;
        }
    }
}
uint lkH(VB SB uint LB,uint wb,ivec3 goal,ivec3 v){
    uint K=vox[LB],ls=LB+1u+5u*K,E=vox[ls];
    uint h=eucl3(v,goal);
    for(uint e=0u;e<E;++e){uvec4 x=lkAt(VA ls,2u,e);h=min(h,satAdd(eucl3(v,epVox(VA LB,x.x)),scratch[wb+e]));}
    return h;
}
)S";
inline constexpr char kSearchBody[] = R"S(
    if(i>=p.info.x)return;
    uint mode=p.info.y,HC=p.info.z,cap=p.info.w,PC=p.extra.x,LB=p.extra.y;
    bool LK=p.extra.z!=0u;
    uint sb=i*p.extra.w,WB=sb+4u*HC,hb=i*cap,hn=0u,status=0u,expanded=0u;
    uint ST=sb+p.extra.w-16u;   // resumable state: hn, status, expanded, nearest, nearestH, nearestK (2), ss, done
    uvec4 q0=queries[2u*i],q1=queries[2u*i+1u];
    int sx=int(q0.x),sy=int(q0.y),sz=int(q0.z),gx=int(q1.x),gy=int(q1.y),gz=int(q1.z);
    uint maxE=q0.w;
    ivec3 goal=ivec3(gx,gy,gz);
    uint ss=0u,nearest=0u,nearestH=0u;
    uvec2 nearestK=uvec2(0u,0u);
    if(p.step.y!=0u){
        scratch[ST+8u]=1u;
        if(sSolid(VA sx,sy,sz)||sSolid(VA gx,gy,gz)){results[i]=uvec4(32u,0u,0u,INF);return;}
        for(uint c=0u;c<HC;++c)scratch[sb+4u*c+1u]=INF;
        if(LK)lkSolve(VA SA LB,WB,goal);
        uvec2 skey=sKey(VA sx,sy,sz);
        ss=tInsert(SA sb,HC,skey);
        scratch[sb+4u*ss+2u]=0u;scratch[sb+4u*ss+3u]=ss;
        uint hs=eucl3(ivec3(sx,sy,sz),goal);
        if(LK)hs=lkH(VA SA LB,WB,goal,ivec3(sx,sy,sz));
        hPush(HA hb,cap,hn,uvec4(hs,hs,skey.y,skey.x));
        nearest=ss;nearestH=hs;nearestK=skey;
        scratch[ST+8u]=0u;
    }else{
        if(scratch[ST+8u]!=0u)return;   // finished in an earlier dispatch
        hn=scratch[ST];status=scratch[ST+1u];expanded=scratch[ST+2u];nearest=scratch[ST+3u];nearestH=scratch[ST+4u];
        nearestK=uvec2(scratch[ST+5u],scratch[ST+6u]);ss=scratch[ST+7u];
    }
    uint endSlot=ss,pops=0u;
    bool reached=false,full=false;
    while(hn>0u&&!full){
        if(p.step.x!=0u&&pops>=p.step.x){
            scratch[ST]=hn;scratch[ST+1u]=status;scratch[ST+2u]=expanded;scratch[ST+3u]=nearest;scratch[ST+4u]=nearestH;
            scratch[ST+5u]=nearestK.x;scratch[ST+6u]=nearestK.y;scratch[ST+7u]=ss;
            results[i]=uvec4(64u,expanded,0u,INF);
            return;
        }
        pops=pops+1u;
        uvec4 e=hPop(HA hb,hn);
        uvec2 uk=uvec2(e.w,e.z);
        uint us=tFind(SA sb,HC,uk);
        uint ub=sb+4u*us;
        uint pw=scratch[ub+3u];
        if((pw&0x40000000u)!=0u||e.x!=satAdd(scratch[ub+2u],e.y))continue;
        ivec3 u=sVox(VA uk);
        if(mode==1u&&us!=ss&&(pw&0x80000000u)==0u){
            uint ps0=pw&0x3fffffffu;
            ivec3 pv0=sVox(VA uvec2(scratch[sb+4u*ps0],scratch[sb+4u*ps0+1u]));
            if(sLine(VA pv0.x,pv0.y,pv0.z,u.x,u.y,u.z,true).x==0u){
                // SetVertex: best closed predecessor over the 26 steps, then the enabled link edges entering u
                uint best=INF,bp=ps0,bvia=0u;
                for(int dz=-1;dz<=1;++dz)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
                    if(dx==0&&dy==0&&dz==0)continue;
                    int wx=u.x+dx,wy=u.y+dy,wz=u.z+dz;
                    if(!sInside(VA wx,wy,wz))continue;
                    uint ws=tFind(SA sb,HC,sKey(VA wx,wy,wz));
                    if(ws==INF||(scratch[sb+4u*ws+3u]&0x40000000u)==0u)continue;
                    if(!sStep(VA wx,wy,wz,-dx,-dy,-dz))continue;
                    uint c=satAdd(scratch[sb+4u*ws+2u],sEuclid(dx,dy,dz));
                    if(c<best){best=c;bp=ws;bvia=0u;}
                }
                if(LK){
                    int id=epFind(VA LB,uk);
                    if(id>=0){
                        uint K=vox[LB],ls=LB+1u+5u*K,E=vox[ls];
                        for(uint j=lkFirst(VA ls,1u,uint(id));j<E;++j){
                            uvec4 x=lkAt(VA ls,1u,j);
                            if(x.x!=uint(id))break;
                            if((x.w&0x80000000u)!=0u)continue;
                            ivec3 w=epVox(VA LB,x.y);
                            uint ws=tFind(SA sb,HC,sKey(VA w.x,w.y,w.z));
                            if(ws==INF||(scratch[sb+4u*ws+3u]&0x40000000u)==0u)continue;
                            uint c=satAdd(scratch[sb+4u*ws+2u],x.z);
                            if(c<best){best=c;bp=ws;bvia=0x80000000u;}
                        }
                    }
                }
                scratch[ub+2u]=best;pw=bp|bvia;
            }
        }
        scratch[ub+3u]=pw|0x40000000u;
        if(u.x==gx&&u.y==gy&&u.z==gz){reached=true;endSlot=us;break;}
        if(expanded>=maxE)break;
        expanded=expanded+1u;
        if(e.y<nearestH||(e.y==nearestH&&kLess(uk,nearestK))){nearest=us;nearestH=e.y;nearestK=uk;}
        uint gu=scratch[ub+2u],ps=pw&0x3fffffffu;
        bool ul=(pw&0x80000000u)!=0u;
        ivec3 pv=sVox(VA uvec2(scratch[sb+4u*ps],scratch[sb+4u*ps+1u]));
        uint gp=scratch[sb+4u*ps+2u];
        for(int dz=-1;dz<=1&&!full;++dz)for(int dy=-1;dy<=1&&!full;++dy)for(int dx=-1;dx<=1&&!full;++dx){
            if(dx==0&&dy==0&&dz==0)continue;
            if(!sStep(VA u.x,u.y,u.z,dx,dy,dz))continue;
            ivec3 v=ivec3(u.x+dx,u.y+dy,u.z+dz);
            uvec2 vk=sKey(VA v.x,v.y,v.z);
            uint vs=tFind(SA sb,HC,vk);
            if(vs!=INF&&(scratch[sb+4u*vs+3u]&0x40000000u)!=0u)continue;
            uint nd,np;
            if(!ul&&(mode==1u||sLine(VA pv.x,pv.y,pv.z,v.x,v.y,v.z,true).x!=0u)){nd=satAdd(gp,eucl3(pv,v));np=ps;}
            else{nd=satAdd(gu,sEuclid(dx,dy,dz));np=us;}
            if(vs==INF){vs=tInsert(SA sb,HC,vk);if(vs==INF){status|=8u;full=true;break;}}
            if(nd<scratch[sb+4u*vs+2u]){
                scratch[sb+4u*vs+2u]=nd;scratch[sb+4u*vs+3u]=np;
                uint h=LK?lkH(VA SA LB,WB,goal,v):eucl3(v,goal);
                if(!hPush(HA hb,cap,hn,uvec4(satAdd(nd,h),h,vk.y,vk.x)))status|=2u;
            }
        }
        if(LK&&!full){
            int id=epFind(VA LB,uk);
            if(id>=0){
                uint K=vox[LB],ls=LB+1u+5u*K,E=vox[ls];
                for(uint j=lkFirst(VA ls,0u,uint(id));j<E;++j){
                    uvec4 x=lkAt(VA ls,0u,j);
                    if(x.x!=uint(id))break;
                    if((x.w&0x80000000u)!=0u)continue;
                    ivec3 t=epVox(VA LB,x.y);
                    if(sSolid(VA t.x,t.y,t.z))continue;
                    uvec2 tk=sKey(VA t.x,t.y,t.z);
                    uint ts=tFind(SA sb,HC,tk);
                    if(ts!=INF&&(scratch[sb+4u*ts+3u]&0x40000000u)!=0u)continue;
                    if(ts==INF){ts=tInsert(SA sb,HC,tk);if(ts==INF){status|=8u;full=true;break;}}
                    uint nd=satAdd(gu,x.z);
                    if(nd<scratch[sb+4u*ts+2u]){
                        scratch[sb+4u*ts+2u]=nd;scratch[sb+4u*ts+3u]=us|0x80000000u;
                        uint h=lkH(VA SA LB,WB,goal,t);
                        if(!hPush(HA hb,cap,hn,uvec4(satAdd(nd,h),h,tk.y,tk.x)))status|=2u;
                    }
                }
            }
        }
    }
    scratch[ST+8u]=1u;
    if(full){results[i]=uvec4(status,expanded,0u,INF);return;}
    uint end=nearest,len=0u;
    if(reached)end=endSlot;
    for(uint c=end;;){len=len+1u;if(c==ss)break;c=scratch[sb+4u*c+3u]&0x3fffffffu;}
    if(len>PC)status|=4u;
    else{
        uint k=len;
        for(uint c=end;;){
            k=k-1u;
            uint w=scratch[sb+4u*c+3u];
            path[2u*(i*PC+k)]=scratch[sb+4u*c];
            path[2u*(i*PC+k)+1u]=scratch[sb+4u*c+1u]|(c!=ss?(w&0x80000000u):0u);
            if(c==ss)break;
            c=w&0x3fffffffu;
        }
    }
    status|=reached?1u:16u;
    results[i]=uvec4(status,expanded,len,scratch[sb+4u*end+2u]);
)S";
inline constexpr char kLineBody[] = R"S(
    if(i>=p.info.x)return;
    uvec4 a=seg[2u*i],b=seg[2u*i+1u];
    outv[i]=sLine(VA int(a.x),int(a.y),int(a.z),int(b.x),int(b.y),int(b.z),a.w!=0u);
)S";
inline std::vector<GpuKernelSet::Source> sources() {
    const std::string params = "uvec4 info; uvec4 extra; uvec4 step;";
    auto search = [&](bool metal) {
        const std::string fn = std::string(metal ? kMetalArgs : kGlslArgs) + "// @functions\n" + spatial::kGpuFixedFunctions + kVolume + kSearchFns;
        return gpuKernelSource(metal, {{"uint", "vox"}, {"uvec4", "queries"}, {"uint", "scratch", false}, {"uvec4", "heap", false}, {"uvec4", "results", false}, {"uint", "path", false}},
                               params, fn, kSearchBody);
    };
    auto line = [&](bool metal) {
        const std::string fn = std::string(metal ? kMetalArgs : kGlslArgs) + "// @functions\n" + spatial::kGpuFixedFunctions + kVolume;
        return gpuKernelSource(metal, {{"uint", "vox"}, {"uvec4", "seg"}, {"uvec4", "outv", false}}, params, fn, kLineBody);
    };
    return {GpuKernelSet::Source{search(true), search(false), 6}, GpuKernelSet::Source{line(true), line(false), 3}};
}
} // namespace gpu_sparse_any_detail

// Volume words (SparseNavVolume::gpuWords) plus the link block; linkOffset receives the block offset (extra.y).
inline std::vector<uint32_t> gpuSparseAnyWords(const SparseNavVolume& v, const SparseVolumeLinks* links, uint32_t* linkOffset = nullptr) {
    if (!sparseAnyAngleBoundsOk(v)) throw std::invalid_argument("NAV: sparse any-angle volume too large");
    std::vector<uint32_t> w = v.gpuWords();
    if (linkOffset) *linkOffset = uint32_t(w.size());
    if (links && !links->empty()) {
        const uint32_t K = uint32_t(links->endpoints.size());
        w.push_back(K);
        for (const auto& [k, id] : links->byKey) { w.push_back(uint32_t(k)); w.push_back(uint32_t(k >> 32)); w.push_back(id); }
        for (const auto& e : links->endpoints) { const uint64_t k = sparseVoxelKey(v, e); w.push_back(uint32_t(k)); w.push_back(uint32_t(k >> 32)); }
        const auto s = links->links.gpuSection();
        w.insert(w.end(), s.begin(), s.end());
    } else w.push_back(0);
    return w;
}
inline GpuSparseAnyParams gpuSparseAnyParams(uint32_t queries, SparseAnyAngleMode mode, uint32_t tableCapacity, uint32_t heapCapacity, uint32_t pathCapacity,
                                             uint32_t linkOffset, const SparseVolumeLinks* links) {
    const bool L = links && !links->empty();
    GpuSparseAnyParams p;
    p.info = {queries, uint32_t(mode), tableCapacity, heapCapacity};
    p.extra = {pathCapacity, linkOffset, L ? 1u : 0u, gpuSparseAnyScratchStride(tableCapacity, L ? uint32_t(links->links.edgeCount()) : 0u)};
    p.step = {0, 1, 0, 0};
    return p;
}

class GpuSparseVolumeAnyAngle {
    GpuKernelSet set_;
public:
    enum Kernel : uint32_t { Search, Line };
    static bool supported(const gfx::Device& d) { return gpuKernelSupported(d, 6); }
    bool initialize(gfx::Device& d) { return supported(d) && set_.initialize(d, gpu_sparse_any_detail::sources(), "NAV GPU sparse any-angle"); }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
    bool encodeSearch(gfx::Device& d, gfx::BufferHandle vox, gfx::BufferHandle queries, gfx::BufferHandle scratch, gfx::BufferHandle heap,
                      gfx::BufferHandle results, gfx::BufferHandle path, const GpuSparseAnyParams& p) {
        if (!p.info[0] || p.info[0] > kMaxGpuQueryEntries || !p.info[2] || p.info[2] > 0x3fffffffu || p.extra[3] < 4 * p.info[2] + 16 ||
            !gpuBuffersDistinct({vox, queries, scratch, heap, results, path}))
            return false;
        return set_.encode(d, Search, {vox, queries, scratch, heap, results, path}, &p, sizeof p, p.info[0]);
    }
    bool encodeLines(gfx::Device& d, gfx::BufferHandle vox, gfx::BufferHandle segments, gfx::BufferHandle out, const GpuSparseAnyParams& p) {
        if (!p.info[0] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({vox, segments, out})) return false;
        return set_.encode(d, Line, {vox, segments, out}, &p, sizeof p, p.info[0]);
    }
};

} // namespace aiverse::nav
