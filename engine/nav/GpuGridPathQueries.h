#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "BidirectionalSearch.h"
#include "GridAnyAngle.h"
#include "GridJumpPoint.h"
#include "IncrementalPath.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::nav {

// GPU kernel scaffolding shared with SPATIUM (engine/spatial/GpuComputeKernel.h).
using spatial::GpuKernelBinding;
using spatial::GpuKernelSet;
using spatial::gpuBuffersDistinct;
using spatial::gpuKernelSource;
using spatial::gpuKernelSupported;
using spatial::kMaxGpuQueryEntries;
namespace gpu_query_detail = spatial::gpu_query_detail;

// GPU twins of the SPATIUM stage 46 grid searches: one thread runs one whole
// query (or one persistent planner) with the CPU algorithm step for step.
// Each thread owns a scratch region (labels) and a binary heap in global
// memory; heap entries are (key1, key2, cell) under the same strict total
// order as the CPU SearchFrontier, so the pop sequence (and with it every
// label, expansion count and path) is identical: bit for bit, not
// approximately. Kernels:
//  - ThetaStar   gridThetaStar         (vertices, cost, expansions)
//  - JumpPoint   gridJumpPointSearch   (jump points, cost, expansions)
//  - Bidirect    gridBidirectionalAStar(nodes, cost, expansions, meet)
//  - Pull        gridStringPull over uploaded cell paths
//  - Planner*    GridIncrementalPlanner (LPA* or D* Lite per thread): init,
//                cell changes, compute, path (+ optional move of the start)
//  - AStar       gridAStar / GridAStarQuery (cells, cost, expansions)
// Off-mesh links (GridLinks.h, NAV stage 2): GridLinks::gpuSection() is
// appended to the cost buffer at extra.z (queries: after the grid; planners:
// after every planner's grid) and extra.w = number of links (0: none). Every
// kernel then expands the same link edges in the same order as the CPU and
// builds the same LinkHeuristic per thread (scratch); a path cell entered
// over a link is written with bit 31 set (kGpuPathViaLink). Planners keep
// their own link on/off flags; a change (0x80000000 | link, on) switches one.
// Status bits in results.w: 1 found, 2 heap overflow, 4 path buffer
// overflow, 8 grid not uniform (JPS). A query with overflow bits is not a
// valid comparison; size the buffers with the helpers below.
inline constexpr uint32_t kGpuPathFound=1,kGpuPathHeapOverflow=2,kGpuPathOutOverflow=4,kGpuPathNotUniform=8;
inline constexpr uint32_t kGpuPathViaLink=0x80000000u,kGpuPlannerLinkChange=0x80000000u;

struct alignas(16) GpuGridPathParams {
    std::array<uint32_t,4> info{};   // width, height, queries (or planners), cells
    std::array<uint32_t,4> caps{};   // scratch stride, heap capacity per heap, path capacity, JPS unit cost / max expansions
    std::array<uint32_t,4> extra{};  // changes, move step (+1, 0 = no move), link section offset, links (0 = none)
};
// Per-thread storage the kernels need for a grid of `cells` cells (+ the link heuristic of `edges` directed edges).
inline uint32_t gpuPathScratchStride(uint32_t cells,bool bidirectional,uint32_t edges=0){return (bidirectional?6u:3u)*cells+(bidirectional?4u:2u)*edges;}
inline uint32_t gpuPlannerStride(uint32_t cells,uint32_t links=0,uint32_t edges=0){return 8u+5u*cells+2u+links+2u*edges;}
inline uint32_t gpuPathHeapCapacity(uint32_t cells){return 8u*cells+16u;}

namespace gpu_path_detail {
// LINK_ON reads a link switch in kPlannerChange. Adreno (Galaxy A05s, driver
// 0615) returned a stale 0 for the plain load there while the buffer held 1;
// an atomic read returns the stored value.
inline constexpr char kGlslArgs[]="#define CB\n#define CA\n#define SB\n#define SA\n#define HB\n#define HA\n"
    "#define LINK_ON(at) atomicAdd(scratch[at],0u)\n";
inline constexpr char kMetalArgs[]=
    "#define CB device const uint* cost,\n#define CA cost,\n"
    "#define SB device uint* scratch,\n#define SA scratch,\n"
    "#define HB device uvec4* heap,\n#define HA heap,\n"
    "#define LINK_ON(at) scratch[at]\n";
inline constexpr char kPure[]=R"S(
// @functions
#define INF 0xffffffffu
int dirX(int k){return (k==0||k==4||k==6)?1:((k==1||k==5||k==7)?-1:0);}
int dirY(int k){return (k==2||k==4||k==5)?1:((k==3||k==6||k==7)?-1:0);}
uint gIsqrt(uint v){
    uint res=0u,bit=1u<<30;
    while(bit>v)bit>>=2;
    while(bit!=0u){
        if(v>=res+bit){v-=res+bit;res=(res>>1)+bit;}else res>>=1;
        bit>>=2;
    }
    return res;
}
uint gOctile(uint W,uint a,uint b){
    uint dx=uint(abs(int(a%W)-int(b%W))),dy=uint(abs(int(a/W)-int(b/W)));
    return 10u*max(dx,dy)+4u*min(dx,dy);
}
uint gEuclid(uint W,uint a,uint b){
    int dx=int(a%W)-int(b%W),dy=int(a/W)-int(b/W);
    return gIsqrt(100u*uint(dx*dx+dy*dy));
}
uint satAdd(uint a,uint b){uint s=a+b;return (s<a||s==INF)?INF:s;}
bool hLess(uvec4 a,uvec4 b){return a.x!=b.x?a.x<b.x:(a.y!=b.y?a.y<b.y:a.z<b.z);}
)S";
// Off-mesh link section (GridLinks::gpuSection) in the cost buffer at lb.
inline constexpr char kLinkGrid[]=R"S(
uint lkFirst(CB uint lb,uint sec,uint key){
    uint n=cost[lb],b=lb+1u+sec*4u*n,lo=0u,hi=n;
    while(lo<hi){uint m=(lo+hi)/2u;if(cost[b+4u*m]<key)lo=m+1u;else hi=m;}
    return lo;
}
uvec4 lkAt(CB uint lb,uint sec,uint j){uint n=cost[lb],b=lb+1u+sec*4u*n+4u*j;return uvec4(cost[b],cost[b+1u],cost[b+2u],cost[b+3u]);}
bool lkHas(CB uint lb,uint u){uint n=cost[lb];uint j=lkFirst(CA lb,0u,u);return j<n&&cost[lb+1u+4u*j]==u;}
uint lkBase(uint W,uint m,uint unit,uint a,uint b){return m==1u?gEuclid(W,a,b):gOctile(W,a,b)*unit;}
uint pm(uint x){return x==INF?INF:(x&0x7fffffffu);}
)S";
// LinkHeuristic (GridLinks.h): weights at scratch[wb..wb+E), done flags at [wb+E..wb+2E).
inline constexpr char kLinkHeur[]=R"S(
void lkSolve(CB SB uint lb,uint wb,uint W,uint m,uint unit,uint pt,bool src){
    uint E=cost[lb];
    for(uint e=0u;e<E;++e){
        uvec4 x=lkAt(CA lb,2u,e);
        scratch[wb+e]=src?satAdd(lkBase(W,m,unit,pt,x.x),x.z):satAdd(x.z,lkBase(W,m,unit,x.y,pt));
        scratch[wb+E+e]=0u;
    }
    for(uint it=0u;it<E;++it){
        uint u=E;
        for(uint e=0u;e<E;++e)if(scratch[wb+E+e]==0u&&(u==E||scratch[wb+e]<scratch[wb+u]))u=e;
        if(u==E||scratch[wb+u]==INF)break;
        scratch[wb+E+u]=1u;
        uvec4 xu=lkAt(CA lb,2u,u);
        uint wu=scratch[wb+u];
        for(uint f=0u;f<E;++f){
            if(scratch[wb+E+f]!=0u)continue;
            uvec4 xf=lkAt(CA lb,2u,f);
            uint c=src?satAdd(satAdd(wu,lkBase(W,m,unit,xu.y,xf.x)),xf.z):satAdd(satAdd(xf.z,lkBase(W,m,unit,xf.y,xu.x)),wu);
            if(c<scratch[wb+f])scratch[wb+f]=c;
        }
    }
}
uint lkH(CB SB uint lb,uint wb,uint W,uint m,uint unit,uint pt,bool src,uint v){
    uint h=lkBase(W,m,unit,v,pt),E=cost[lb];
    for(uint e=0u;e<E;++e){
        uvec4 x=lkAt(CA lb,2u,e);
        h=min(h,satAdd(lkBase(W,m,unit,v,src?x.y:x.x),scratch[wb+e]));
    }
    return h;
}
)S";
inline constexpr char kGrid[]=R"S(
bool gOpen(CB uint gb,uint W,uint H,int x,int y){return x>=0&&y>=0&&uint(x)<W&&uint(y)<H&&cost[gb+uint(y)*W+uint(x)]!=0u;}
bool gCanStep(CB uint gb,uint W,uint H,int ax,int ay,int bx,int by){
    if(!gOpen(CA gb,W,H,bx,by))return false;
    if(ax!=bx&&ay!=by&&(!gOpen(CA gb,W,H,bx,ay)||!gOpen(CA gb,W,H,ax,by)))return false;
    return true;
}
// NavGrid::step: target cell or -1, c = step cost (10 / 14 x cost entered)
int gStep(CB uint gb,uint W,uint H,uint u,int k,INOUT(uint) c){
    int x=int(u%W),y=int(u/W),nx=x+dirX(k),ny=y+dirY(k);
    if(!gOpen(CA gb,W,H,nx,ny))return -1;
    if(k>=4&&(!gOpen(CA gb,W,H,nx,y)||!gOpen(CA gb,W,H,x,ny)))return -1;
    uint v=uint(ny)*W+uint(nx);
    c=(k>=4?14u:10u)*cost[gb+v];
    return int(v);
}
// gridLineWalk with NavGrid's rules (gridLineOfSight)
bool gLos(CB uint gb,uint W,uint H,uint a,uint b){
    int x=int(a%W),y=int(a/W),x1=int(b%W),y1=int(b/W);
    int dx=abs(x1-x),dy=abs(y1-y),sx=x<x1?1:-1,sy=y<y1?1:-1,err=dx-dy;
    if(!gOpen(CA gb,W,H,x,y))return false;
    for(;;){
        if(!gOpen(CA gb,W,H,x,y))return false;
        if(x==x1&&y==y1)return true;
        int e2=2*err,nx=x,ny=y;
        if(e2>-dy){err-=dy;nx+=sx;}
        if(e2<dx){err+=dx;ny+=sy;}
        if(nx!=x&&ny!=y&&(!gCanStep(CA gb,W,H,x,y,nx,y)||!gCanStep(CA gb,W,H,x,y,x,ny)||
                          !gCanStep(CA gb,W,H,nx,y,nx,ny)||!gCanStep(CA gb,W,H,x,ny,nx,ny)))return false;
        if(!gCanStep(CA gb,W,H,x,y,nx,ny))return false;
        x=nx;y=ny;
    }
    return false;
}
// JPS (GridJumpPoint.h): straight / any-direction jumps
bool jLegal(CB uint W,uint H,int x,int y,int dx,int dy){
    if(!gOpen(CA 0u,W,H,x+dx,y+dy))return false;
    return (dx==0||dy==0)||(gOpen(CA 0u,W,H,x+dx,y)&&gOpen(CA 0u,W,H,x,y+dy));
}
int jStraight(CB uint W,uint H,int x,int y,int dx,int dy,uint goal,uint lb,bool lk){
    for(;;){
        if(!jLegal(CA W,H,x,y,dx,dy))return -1;
        x+=dx;y+=dy;
        uint c=uint(y)*W+uint(x);
        if(c==goal||(lk&&lkHas(CA lb,c)))return int(c);
        if(dx!=0){
            if((gOpen(CA 0u,W,H,x,y-1)&&!gOpen(CA 0u,W,H,x-dx,y-1))||(gOpen(CA 0u,W,H,x,y+1)&&!gOpen(CA 0u,W,H,x-dx,y+1)))return int(c);
        }else{
            if((gOpen(CA 0u,W,H,x-1,y)&&!gOpen(CA 0u,W,H,x-1,y-dy))||(gOpen(CA 0u,W,H,x+1,y)&&!gOpen(CA 0u,W,H,x+1,y-dy)))return int(c);
        }
    }
    return -1;
}
int jJump(CB uint W,uint H,int x,int y,int dx,int dy,uint goal,uint lb,bool lk){
    if(dx==0||dy==0)return jStraight(CA W,H,x,y,dx,dy,goal,lb,lk);
    for(;;){
        if(!jLegal(CA W,H,x,y,dx,dy))return -1;
        x+=dx;y+=dy;
        uint c=uint(y)*W+uint(x);
        if(c==goal||(lk&&lkHas(CA lb,c)))return int(c);
        if(jStraight(CA W,H,x,y,dx,0,goal,lb,lk)>=0||jStraight(CA W,H,x,y,0,dy,goal,lb,lk)>=0)return int(c);
    }
    return -1;
}
)S";
inline constexpr char kHeap[]=R"S(
bool hPush(HB uint base,uint cap,INOUT(uint) n,uvec4 e){
    if(n>=cap)return false;
    uint k=n;n=n+1u;
    while(k>0u){
        uint pa=(k-1u)/2u;
        if(!hLess(e,heap[base+pa]))break;
        heap[base+k]=heap[base+pa];k=pa;
    }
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
        if(c+1u<n&&hLess(heap[base+c+1u],heap[base+c]))c=c+1u;
        if(!hLess(heap[base+c],last))break;
        heap[base+k]=heap[base+c];k=c;
    }
    if(n>0u)heap[base+k]=last;
    return top;
}
)S";
inline constexpr char kPlanner[]=R"S(
// GridIncrementalPlanner (IncrementalPath.h). Planner region at sb:
// [0] root [1] target [2] km [3] forward [4] heap size [5] expanded [6] updated [7] status,
// then g[N], rhs[N], k1[N], k2[N], inOpen[N], then the link region X:
// [0] link section offset [1] links L, on/off flags[L], heuristic weights[E], done[E].
// Its grid is cost[gb..gb+N).
uint pX(uint sb,uint N){return sb+8u+5u*N;}
uint pH(CB SB uint sb,uint W,uint N,uint s){
    uint X=pX(sb,N);
    if(scratch[X+1u]==0u)return gOctile(W,s,scratch[sb+1u]);
    return lkH(CA SA scratch[X],X+2u+scratch[X+1u],W,0u,1u,scratch[sb+1u],scratch[sb+3u]==0u,s);
}
void pSolve(CB SB uint sb,uint W,uint N){
    uint X=pX(sb,N);
    if(scratch[X+1u]!=0u)lkSolve(CA SA scratch[X],X+2u+scratch[X+1u],W,0u,1u,scratch[sb+1u],scratch[sb+3u]==0u);
}
bool pLinkOn(CB SB uint sb,uint N,uint edge){uint X=pX(sb,N);return scratch[X+2u+lkAt(CA scratch[X],2u,edge).w]!=0u;}
uvec2 pKey(CB SB uint sb,uint W,uint N,uint s){
    uint gv=scratch[sb+8u+s],r=scratch[sb+8u+N+s],m=min(gv,r);
    if(m==INF)return uvec2(INF,INF);
    return uvec2(satAdd(satAdd(m,pH(CA SA sb,W,N,s)),scratch[sb+2u]),m);
}
bool pSetOpen(CB SB HB uint sb,uint hb,uint cap,uint W,uint N,uint s){
    uvec2 k=pKey(CA SA sb,W,N,s);
    scratch[sb+8u+2u*N+s]=k.x;scratch[sb+8u+3u*N+s]=k.y;scratch[sb+8u+4u*N+s]=1u;
    uint n=scratch[sb+4u];
    bool ok=hPush(HA hb,cap,n,uvec4(k.x,k.y,s,0u));
    scratch[sb+4u]=n;
    return ok;
}
bool pUpdate(CB SB HB uint gb,uint sb,uint hb,uint cap,uint W,uint H,uint s){
    uint N=W*H;
    scratch[sb+6u]=scratch[sb+6u]+1u;
    if(s!=scratch[sb]){
        uint best=INF;
        bool fwd=scratch[sb+3u]!=0u;
        if(cost[gb+s]!=0u){
            for(int k=0;k<8;++k){
                uint c=0u;
                int n=gStep(CA gb,W,H,s,k,c);
                if(n<0)continue;
                uint gn=scratch[sb+8u+uint(n)];
                if(gn==INF)continue;
                uint w=fwd?(k>=4?14u:10u)*cost[gb+s]:c;
                best=min(best,satAdd(gn,w));
            }
            uint X=pX(sb,N);
            if(scratch[X+1u]!=0u){
                uint lb=scratch[X],E=cost[lb],sec=fwd?1u:0u;
                for(uint j=lkFirst(CA lb,sec,s);j<E;++j){
                    uvec4 x=lkAt(CA lb,sec,j);
                    if(x.x!=s)break;
                    if(!pLinkOn(CA SA sb,N,x.w&0x7fffffffu)||cost[gb+x.y]==0u)continue;
                    uint gn=scratch[sb+8u+x.y];
                    if(gn!=INF)best=min(best,satAdd(gn,x.z));
                }
            }
        }
        scratch[sb+8u+N+s]=best;
    }
    if(scratch[sb+8u+s]!=scratch[sb+8u+N+s])return pSetOpen(CA SA HA sb,hb,cap,W,N,s);
    scratch[sb+8u+4u*N+s]=0u;
    return true;
}
bool pUpdateAround(CB SB HB uint gb,uint sb,uint hb,uint cap,uint W,uint H,uint s,bool self){
    bool ok=true;
    if(self)ok=pUpdate(CA SA HA gb,sb,hb,cap,W,H,s)&&ok;
    int x=int(s%W),y=int(s/W);
    for(int k=0;k<8;++k){
        int nx=x+dirX(k),ny=y+dirY(k);
        if(nx<0||ny<0||uint(nx)>=W||uint(ny)>=H)continue;
        ok=pUpdate(CA SA HA gb,sb,hb,cap,W,H,uint(ny)*W+uint(nx))&&ok;
    }
    return ok;
}
// Vertices whose rhs reads g(s) or cost[s] through links: sec 0 = targets of edges leaving s, 1 = sources of edges entering s.
bool pUpdateLinked(CB SB HB uint gb,uint sb,uint hb,uint cap,uint W,uint H,uint s,uint sec){
    uint N=W*H,X=pX(sb,N);
    if(scratch[X+1u]==0u)return true;
    uint lb=scratch[X],E=cost[lb];
    bool ok=true;
    for(uint j=lkFirst(CA lb,sec,s);j<E;++j){
        uvec4 x=lkAt(CA lb,sec,j);
        if(x.x!=s)break;
        ok=pUpdate(CA SA HA gb,sb,hb,cap,W,H,x.y)&&ok;
    }
    return ok;
}
bool pLive(SB uint sb,uint N,uvec4 e){
    return scratch[sb+8u+4u*N+e.z]!=0u&&scratch[sb+8u+2u*N+e.z]==e.x&&scratch[sb+8u+3u*N+e.z]==e.y;
}
)S";


inline constexpr char kTheta[]=R"S(
    if(i>=p.info.z)return;
    uint W=p.info.x,H=p.info.y,N=p.info.w,LB=p.extra.z;
    bool LK=p.extra.w!=0u;
    uvec4 q=queries[i];
    uint s=q.x,t=q.y,maxE=q.z,sb=i*p.caps.x,hb=i*p.caps.y,cap=p.caps.y,hn=0u,status=0u,expanded=0u;
    uint G=sb,P=sb+N,C=sb+2u*N,WB=sb+3u*N;
    if(s>=N||t>=N||cost[s]==0u||cost[t]==0u){results[i]=uvec4(INF,0u,0u,0u);return;}
    for(uint c=0u;c<N;++c){scratch[G+c]=INF;scratch[P+c]=INF;scratch[C+c]=0u;}
    if(LK)lkSolve(CA SA LB,WB,W,1u,1u,t,false);
    scratch[G+s]=0u;scratch[P+s]=s;
    uint hs=LK?lkH(CA SA LB,WB,W,1u,1u,t,false,s):gEuclid(W,s,t);
    hPush(HA hb,cap,hn,uvec4(hs,hs,s,0u));
    bool reached=false;
    while(hn>0u){
        if(maxE!=0u&&expanded>=maxE)break;
        uvec4 e=hPop(HA hb,hn);
        uint u=e.z;
        if(scratch[C+u]!=0u||e.x!=scratch[G+u]+e.y)continue;
        scratch[C+u]=1u;expanded=expanded+1u;
        if(u==t){reached=true;break;}
        uint pr=scratch[P+u],pp=pr&0x7fffffffu;
        bool viaLink=(pr&0x80000000u)!=0u;
        for(int k=0;k<8;++k){
            uint c=0u;
            int sv=gStep(CA 0u,W,H,u,k,c);
            if(sv<0)continue;
            uint v=uint(sv);
            if(scratch[C+v]!=0u)continue;
            uint nd,np;
            if(!viaLink&&gLos(CA 0u,W,H,pp,v)){nd=scratch[G+pp]+gEuclid(W,pp,v);np=pp;}
            else{nd=scratch[G+u]+gEuclid(W,u,v);np=u;}
            if(nd<scratch[G+v]){
                scratch[G+v]=nd;scratch[P+v]=np;
                uint h=LK?lkH(CA SA LB,WB,W,1u,1u,t,false,v):gEuclid(W,v,t);
                if(!hPush(HA hb,cap,hn,uvec4(nd+h,h,v,0u)))status|=2u;
            }
        }
        if(LK){
            uint E=cost[LB];
            for(uint j=lkFirst(CA LB,0u,u);j<E;++j){
                uvec4 x=lkAt(CA LB,0u,j);
                if(x.x!=u)break;
                if((x.w&0x80000000u)!=0u||cost[x.y]==0u||scratch[C+x.y]!=0u)continue;
                uint nd=satAdd(scratch[G+u],x.z);
                if(nd<scratch[G+x.y]){
                    scratch[G+x.y]=nd;scratch[P+x.y]=u|0x80000000u;
                    uint h=lkH(CA SA LB,WB,W,1u,1u,t,false,x.y);
                    if(!hPush(HA hb,cap,hn,uvec4(satAdd(nd,h),h,x.y,0u)))status|=2u;
                }
            }
        }
    }
    uint len=0u;
    if(reached){
        status|=1u;
        for(uint c=t;;c=scratch[P+c]&0x7fffffffu){len=len+1u;if(c==s)break;}
        if(len>p.caps.z)status|=4u;
        else{uint k=len;for(uint c=t;;c=scratch[P+c]&0x7fffffffu){k=k-1u;path[i*p.caps.z+k]=c|(c!=s?(scratch[P+c]&0x80000000u):0u);if(c==s)break;}}
    }
    results[i]=uvec4(reached?scratch[G+t]:INF,expanded,len,status);
)S";

inline constexpr char kJump[]=R"S(
    if(i>=p.info.z)return;
    uint W=p.info.x,H=p.info.y,N=p.info.w,unit=p.caps.w,LB=p.extra.z;
    bool LK=p.extra.w!=0u;
    uvec4 q=queries[i];
    uint s=q.x,t=q.y,maxE=q.z,sb=i*p.caps.x,hb=i*p.caps.y,cap=p.caps.y,hn=0u,status=0u,expanded=0u;
    uint G=sb,P=sb+N,C=sb+2u*N,WB=sb+3u*N;
    if(unit==0u){results[i]=uvec4(INF,0u,0u,8u);return;}
    if(s>=N||t>=N||cost[s]==0u||cost[t]==0u){results[i]=uvec4(INF,0u,0u,0u);return;}
    for(uint c=0u;c<N;++c){scratch[G+c]=INF;scratch[P+c]=INF;scratch[C+c]=0u;}
    if(LK)lkSolve(CA SA LB,WB,W,0u,unit,t,false);
    scratch[G+s]=0u;scratch[P+s]=s;
    uint hs=LK?lkH(CA SA LB,WB,W,0u,unit,t,false,s):gOctile(W,s,t)*unit;
    hPush(HA hb,cap,hn,uvec4(hs,hs,s,0u));
    bool reached=false;
    while(hn>0u){
        if(maxE!=0u&&expanded>=maxE)break;
        uvec4 e=hPop(HA hb,hn);
        uint u=e.z;
        if(scratch[C+u]!=0u||e.x!=scratch[G+u]+e.y)continue;
        scratch[C+u]=1u;expanded=expanded+1u;
        if(u==t){reached=true;break;}
        uint pr=scratch[P+u]&0x7fffffffu;
        int x=int(u%W),y=int(u/W),px=int(pr%W),py=int(pr/W);
        int ddx[8];int ddy[8];int nd=0;
        if(u==s||(LK&&(scratch[P+u]&0x80000000u)!=0u)){
            for(int k=0;k<8;++k)if(jLegal(CA W,H,x,y,dirX(k),dirY(k))){ddx[nd]=dirX(k);ddy[nd]=dirY(k);nd++;}
        }else{
            int dx=(x>px?1:0)-(x<px?1:0),dy=(y>py?1:0)-(y<py?1:0);
            if(dx!=0&&dy!=0){
                bool vo=gOpen(CA 0u,W,H,x,y+dy),ho=gOpen(CA 0u,W,H,x+dx,y);
                if(vo){ddx[nd]=0;ddy[nd]=dy;nd++;}
                if(ho){ddx[nd]=dx;ddy[nd]=0;nd++;}
                if(vo&&ho&&gOpen(CA 0u,W,H,x+dx,y+dy)){ddx[nd]=dx;ddy[nd]=dy;nd++;}
            }else if(dx!=0){
                bool nx=gOpen(CA 0u,W,H,x+dx,y),top=gOpen(CA 0u,W,H,x,y+1),bot=gOpen(CA 0u,W,H,x,y-1);
                if(nx){
                    ddx[nd]=dx;ddy[nd]=0;nd++;
                    if(top&&gOpen(CA 0u,W,H,x+dx,y+1)){ddx[nd]=dx;ddy[nd]=1;nd++;}
                    if(bot&&gOpen(CA 0u,W,H,x+dx,y-1)){ddx[nd]=dx;ddy[nd]=-1;nd++;}
                }
                if(top){ddx[nd]=0;ddy[nd]=1;nd++;}
                if(bot){ddx[nd]=0;ddy[nd]=-1;nd++;}
            }else{
                bool ny=gOpen(CA 0u,W,H,x,y+dy),ri=gOpen(CA 0u,W,H,x+1,y),le=gOpen(CA 0u,W,H,x-1,y);
                if(ny){
                    ddx[nd]=0;ddy[nd]=dy;nd++;
                    if(ri&&gOpen(CA 0u,W,H,x+1,y+dy)){ddx[nd]=1;ddy[nd]=dy;nd++;}
                    if(le&&gOpen(CA 0u,W,H,x-1,y+dy)){ddx[nd]=-1;ddy[nd]=dy;nd++;}
                }
                if(ri){ddx[nd]=1;ddy[nd]=0;nd++;}
                if(le){ddx[nd]=-1;ddy[nd]=0;nd++;}
            }
        }
        for(int k=0;k<nd;++k){
            int j=jJump(CA W,H,x,y,ddx[k],ddy[k],t,LB,LK);
            if(j<0||scratch[C+uint(j)]!=0u)continue;
            uint v=uint(j),ng=scratch[G+u]+gOctile(W,u,v)*unit;
            if(ng<scratch[G+v]){
                scratch[G+v]=ng;scratch[P+v]=u;
                uint h=LK?lkH(CA SA LB,WB,W,0u,unit,t,false,v):gOctile(W,v,t)*unit;
                if(!hPush(HA hb,cap,hn,uvec4(ng+h,h,v,0u)))status|=2u;
            }
        }
        if(LK){
            uint E=cost[LB];
            for(uint jj=lkFirst(CA LB,0u,u);jj<E;++jj){
                uvec4 xl=lkAt(CA LB,0u,jj);
                if(xl.x!=u)break;
                if((xl.w&0x80000000u)!=0u||cost[xl.y]==0u||scratch[C+xl.y]!=0u)continue;
                uint ng=satAdd(scratch[G+u],xl.z);
                if(ng<scratch[G+xl.y]){
                    scratch[G+xl.y]=ng;scratch[P+xl.y]=u|0x80000000u;
                    uint h=lkH(CA SA LB,WB,W,0u,unit,t,false,xl.y);
                    if(!hPush(HA hb,cap,hn,uvec4(satAdd(ng,h),h,xl.y,0u)))status|=2u;
                }
            }
        }
    }
    uint len=0u;
    if(reached){
        status|=1u;
        for(uint c=t;;c=scratch[P+c]&0x7fffffffu){len=len+1u;if(c==s)break;}
        if(len>p.caps.z)status|=4u;
        else{uint k=len;for(uint c=t;;c=scratch[P+c]&0x7fffffffu){k=k-1u;path[i*p.caps.z+k]=c|(c!=s?(scratch[P+c]&0x80000000u):0u);if(c==s)break;}}
    }
    results[i]=uvec4(reached?scratch[G+t]:INF,expanded,len,status);
)S";

inline constexpr char kBidirect[]=R"S(
    if(i>=p.info.z)return;
    uint W=p.info.x,H=p.info.y,N=p.info.w,LB=p.extra.z;
    bool LK=p.extra.w!=0u;
    uvec4 q=queries[i];
    uint s=q.x,t=q.y,maxE=q.z,sb=i*p.caps.x,cap=p.caps.y,status=0u,expanded=0u;
    uint E=LK?cost[LB]:0u,WF=sb+6u*N,WR=WF+2u*E;
    if(s>=N||t>=N||cost[s]==0u||cost[t]==0u){results[i]=uvec4(INF,0u,0u,0u);return;}
    if(s==t){path[i*p.caps.z]=s;results[i]=uvec4(0u,0u,1u,1u);return;}
    for(uint c=0u;c<N;++c){scratch[sb+c]=INF;scratch[sb+N+c]=INF;scratch[sb+2u*N+c]=0u;scratch[sb+3u*N+c]=INF;scratch[sb+4u*N+c]=INF;scratch[sb+5u*N+c]=0u;}
    uint hn0=0u,hn1=0u,hb0=2u*i*cap,hb1=hb0+cap;
    scratch[sb+s]=0u;scratch[sb+3u*N+t]=0u;
    uint h0=gOctile(W,s,t),h1=h0;
    if(LK){
        lkSolve(CA SA LB,WF,W,0u,1u,t,false);lkSolve(CA SA LB,WR,W,0u,1u,s,true);
        h0=lkH(CA SA LB,WF,W,0u,1u,t,false,s);h1=lkH(CA SA LB,WR,W,0u,1u,s,true,t);
    }
    hPush(HA hb0,cap,hn0,uvec4(h0,h0,s,0u));
    hPush(HA hb1,cap,hn1,uvec4(h1,h1,t,0u));
    uint mu=INF,meet=INF;
    bool budget=false;
    for(;;){
        // drop stale tops on both sides
        for(int side=0;side<2;++side){
            uint o=sb+uint(side)*3u*N,hb=side==0?hb0:hb1;
            for(;;){
                uint n=side==0?hn0:hn1;
                if(n==0u)break;
                uvec4 e=heap[hb];
                if(scratch[o+2u*N+e.z]==0u&&e.x==scratch[o+e.z]+e.y)break;
                if(side==0)hPop(HA hb,hn0);else hPop(HA hb,hn1);
            }
        }
        if(hn0==0u||hn1==0u)break;
        if(heap[hb0].x>=mu||heap[hb1].x>=mu)break;
        if(maxE!=0u&&expanded>=maxE){budget=true;break;}
        int side=hn0<=hn1?0:1;
        uint o=sb+uint(side)*3u*N,oo=sb+uint(1-side)*3u*N;
        uvec4 e=side==0?hPop(HA hb0,hn0):hPop(HA hb1,hn1);
        uint u=e.z;
        scratch[o+2u*N+u]=1u;expanded=expanded+1u;
        for(int k=0;k<8;++k){
            uint c=0u;
            int sv=gStep(CA 0u,W,H,u,k,c);
            if(sv<0)continue;
            uint v=uint(sv);
            if(side==1)c=(k>=4?14u:10u)*cost[u];
            if(scratch[o+2u*N+v]!=0u)continue;
            uint nd=satAdd(scratch[o+u],c);
            if(nd==INF)continue;
            if(nd<scratch[o+v]){
                scratch[o+v]=nd;scratch[o+N+v]=u;
                uint h=LK?(side==0?lkH(CA SA LB,WF,W,0u,1u,t,false,v):lkH(CA SA LB,WR,W,0u,1u,s,true,v)):(side==0?gOctile(W,v,t):gOctile(W,s,v));
                bool ok=side==0?hPush(HA hb0,cap,hn0,uvec4(nd+h,h,v,0u)):hPush(HA hb1,cap,hn1,uvec4(nd+h,h,v,0u));
                if(!ok)status|=2u;
                uint og=scratch[oo+v];
                if(og!=INF){uint cc=satAdd(nd,og);if(cc<mu){mu=cc;meet=v;}}
            }
        }
        if(LK){
            uint sec=uint(side);
            for(uint j=lkFirst(CA LB,sec,u);j<E;++j){
                uvec4 x=lkAt(CA LB,sec,j);
                if(x.x!=u)break;
                uint v=x.y;
                if((x.w&0x80000000u)!=0u||cost[v]==0u||scratch[o+2u*N+v]!=0u)continue;
                uint nd=satAdd(scratch[o+u],x.z);
                if(nd==INF)continue;
                if(nd<scratch[o+v]){
                    scratch[o+v]=nd;scratch[o+N+v]=u|0x80000000u;
                    uint h=side==0?lkH(CA SA LB,WF,W,0u,1u,t,false,v):lkH(CA SA LB,WR,W,0u,1u,s,true,v);
                    bool ok=side==0?hPush(HA hb0,cap,hn0,uvec4(nd+h,h,v,0u)):hPush(HA hb1,cap,hn1,uvec4(nd+h,h,v,0u));
                    if(!ok)status|=2u;
                    uint og=scratch[oo+v];
                    if(og!=INF){uint cc=satAdd(nd,og);if(cc<mu){mu=cc;meet=v;}}
                }
            }
        }
    }
    if(budget||mu==INF){results[i]=uvec4(INF,budget?0u:expanded,0u,status);return;}
    status|=1u;
    uint l0=0u,l1=0u;
    for(uint c=meet;c!=INF;c=pm(scratch[sb+N+c]))l0=l0+1u;
    for(uint c=pm(scratch[sb+4u*N+meet]);c!=INF;c=pm(scratch[sb+4u*N+c]))l1=l1+1u;
    uint len=l0+l1;
    if(len>p.caps.z)status|=4u;
    else{
        uint k=l0;
        for(uint c=meet;c!=INF;c=pm(scratch[sb+N+c])){k=k-1u;uint pr=scratch[sb+N+c];path[i*p.caps.z+k]=c|(pr!=INF?(pr&0x80000000u):0u);}
        k=l0;
        // backward side: the flag on the parent entry of the previous cell marks this step
        for(uint prev=meet,c=pm(scratch[sb+4u*N+meet]);c!=INF;prev=c,c=pm(scratch[sb+4u*N+c])){path[i*p.caps.z+k]=c|(scratch[sb+4u*N+prev]&0x80000000u);k=k+1u;}
    }
    results[i]=uvec4(mu,expanded,len,status);
)S";

// String pulling: queries = (offset into cells, count, window, 0).
inline constexpr char kPull[]=R"S(
    if(i>=p.info.z)return;
    uint W=p.info.x,H=p.info.y;
    uvec4 q=queries[i];
    uint base=q.x,count=q.y,window=q.z,len=0u,status=0u;
    if(count==0u){results[i]=uvec4(0u,0u,0u,0u);return;}
    path[i*p.caps.z]=cells[base];len=1u;
    uint a=0u;
    while(a+1u<count){
        uint j=window>=count-1u-a?count-1u:a+window;
        while(j>a+1u&&!gLos(CA 0u,W,H,cells[base+a],cells[base+j]))j=j-1u;
        if(len<p.caps.z)path[i*p.caps.z+len]=cells[base+j];else status|=4u;
        len=len+1u;a=j;
    }
    results[i]=uvec4(0u,0u,len,status|1u);
)S";

// Planner init: planners = (start, goal, lpa, 0); copies the base grid and
// takes the link on/off flags from the link section (extra.z, extra.w links).
inline constexpr char kPlannerInit[]=R"S(
    if(i>=p.info.z)return;
    uint W=p.info.x,H=p.info.y,N=p.info.w,sb=i*p.caps.x,gb=i*N,hb=i*p.caps.y,cap=p.caps.y;
    uvec4 pl=planners[i];
    for(uint c=0u;c<N;++c){cost[gb+c]=base[c];scratch[sb+8u+c]=INF;scratch[sb+8u+N+c]=INF;scratch[sb+8u+2u*N+c]=0u;scratch[sb+8u+3u*N+c]=0u;scratch[sb+8u+4u*N+c]=0u;}
    bool lpa=pl.z!=0u;
    uint root=lpa?pl.x:pl.y;
    scratch[sb]=root;scratch[sb+1u]=lpa?pl.y:pl.x;scratch[sb+2u]=0u;scratch[sb+3u]=lpa?1u:0u;
    scratch[sb+4u]=0u;scratch[sb+5u]=0u;scratch[sb+6u]=0u;scratch[sb+7u]=0u;
    uint X=pX(sb,N),L=p.extra.w;
    scratch[X]=p.extra.z;scratch[X+1u]=L;
    if(L!=0u){
        uint lb=p.extra.z,E=cost[lb];
        for(uint j=0u;j<E;++j){uvec4 x=lkAt(CA lb,0u,j);scratch[X+2u+lkAt(CA lb,2u,x.w&0x7fffffffu).w]=(x.w&0x80000000u)!=0u?0u:1u;}
        pSolve(CA SA sb,W,N);
    }
    scratch[sb+8u+N+root]=cost[gb+root]!=0u?0u:INF;
    if(scratch[sb+8u+N+root]==0u&&!pSetOpen(CA SA HA sb,hb,cap,W,N,root))scratch[sb+7u]|=2u;
)S";
// Changes, in order: (cell, cost), or (0x80000000 | link, on) to switch a link.
inline constexpr char kPlannerChange[]=R"S(
    if(i>=p.info.z)return;
    uint W=p.info.x,H=p.info.y,N=p.info.w,sb=i*p.caps.x,gb=i*N,hb=i*p.caps.y,cap=p.caps.y;
    uint X=pX(sb,N);
    for(uint c=0u;c<p.extra.x;++c){
        uvec2 ch=changes[c];
        if((ch.x&0x80000000u)!=0u){
            uint link=ch.x&0x7fffffffu,L=scratch[X+1u],on=ch.y!=0u?1u:0u;
            if(L==0u||link>=L||LINK_ON(X+2u+link)==on)continue;
            scratch[X+2u+link]=on;
            uint lb=scratch[X],E=cost[lb];
            bool ok=true;
            for(uint e=0u;e<E;++e){
                uvec4 x=lkAt(CA lb,2u,e);
                if(x.w!=link)continue;
                ok=pUpdate(CA SA HA gb,sb,hb,cap,W,H,x.x)&&ok;
                ok=pUpdate(CA SA HA gb,sb,hb,cap,W,H,x.y)&&ok;
            }
            if(!ok)scratch[sb+7u]|=2u;
            continue;
        }
        if(ch.x>=N||cost[gb+ch.x]==ch.y)continue;
        cost[gb+ch.x]=ch.y;
        if(ch.x==scratch[sb])scratch[sb+8u+N+ch.x]=ch.y!=0u?0u:INF;
        bool ok=pUpdateAround(CA SA HA gb,sb,hb,cap,W,H,ch.x,true);
        ok=pUpdateLinked(CA SA HA gb,sb,hb,cap,W,H,ch.x,0u)&&ok;
        ok=pUpdateLinked(CA SA HA gb,sb,hb,cap,W,H,ch.x,1u)&&ok;
        if(!ok)scratch[sb+7u]|=2u;
    }
)S";
// computeShortestPath; results = (target cost, pops this call, 0, status).
inline constexpr char kPlannerCompute[]=R"S(
    if(i>=p.info.z)return;
    uint W=p.info.x,H=p.info.y,N=p.info.w,sb=i*p.caps.x,gb=i*N,hb=i*p.caps.y,cap=p.caps.y,maxE=p.caps.w;
    uint pops=0u,t=scratch[sb+1u];
    uint dep=scratch[sb+3u]!=0u?0u:1u;   // LPA*: link targets of u read g(u); D* Lite: link sources
    for(;;){
        uint n=scratch[sb+4u];
        while(n>0u&&!pLive(SA sb,N,heap[hb])){hPop(HA hb,n);}
        scratch[sb+4u]=n;
        uvec2 kt=pKey(CA SA sb,W,N,t);
        if(n==0u)break;
        uvec4 top=heap[hb];
        bool less=top.x!=kt.x?top.x<kt.x:top.y<kt.y;
        if(!less&&scratch[sb+8u+N+t]==scratch[sb+8u+t])break;
        if(maxE!=0u&&pops>=maxE)break;
        pops=pops+1u;scratch[sb+5u]=scratch[sb+5u]+1u;
        hPop(HA hb,n);scratch[sb+4u]=n;
        uint u=top.z;
        uvec2 kn=pKey(CA SA sb,W,N,u);
        bool older=top.x!=kn.x?top.x<kn.x:top.y<kn.y;
        bool ok=true;
        if(older){ok=pSetOpen(CA SA HA sb,hb,cap,W,N,u);}
        else if(scratch[sb+8u+u]>scratch[sb+8u+N+u]){
            scratch[sb+8u+u]=scratch[sb+8u+N+u];scratch[sb+8u+4u*N+u]=0u;
            ok=pUpdateAround(CA SA HA gb,sb,hb,cap,W,H,u,false);
            ok=pUpdateLinked(CA SA HA gb,sb,hb,cap,W,H,u,dep)&&ok;
        }else{
            scratch[sb+8u+u]=INF;
            ok=pUpdateAround(CA SA HA gb,sb,hb,cap,W,H,u,true);
            ok=pUpdateLinked(CA SA HA gb,sb,hb,cap,W,H,u,dep)&&ok;
        }
        if(!ok)scratch[sb+7u]|=2u;
    }
    uint gt=scratch[sb+8u+t];
    results[i]=uvec4(gt==scratch[sb+8u+N+t]?gt:INF,pops,0u,scratch[sb+7u]);
)S";
// Path root..target (GridIncrementalPlanner::path); with extra.y = step + 1
// a D* Lite planner then moves its start to path[min(len - 1, 1 + (step + i) % 4)]
// when the path has more than two cells (the fixture's robot rule).
inline constexpr char kPlannerPath[]=R"S(
    if(i>=p.info.z)return;
    uint W=p.info.x,H=p.info.y,N=p.info.w,sb=i*p.caps.x,gb=i*N,P=p.caps.z;
    uint t=scratch[sb+1u],root=scratch[sb],len=0u,status=0u;
    bool fwd=scratch[sb+3u]!=0u;
    uint X=pX(sb,N),lb=scratch[X];
    bool LK=scratch[X+1u]!=0u;
    uint gt=scratch[sb+8u+t];
    if(gt!=INF&&gt==scratch[sb+8u+N+t]){
        uint s=t;
        path[i*P]=s;len=1u;
        bool broken=false;
        while(s!=root&&len<=N){
            uint best=INF,next=INF,flag=0u;
            for(int k=0;k<8;++k){
                uint c=0u;
                int n=gStep(CA gb,W,H,s,k,c);
                if(n<0)continue;
                uint gn=scratch[sb+8u+uint(n)];
                if(gn==INF)continue;
                uint w=fwd?(k>=4?14u:10u)*cost[gb+s]:c;
                uint tt=satAdd(gn,w);
                if(tt<best){best=tt;next=uint(n);}
            }
            if(LK&&cost[gb+s]!=0u){
                uint E=cost[lb],sec=fwd?1u:0u;
                for(uint j=lkFirst(CA lb,sec,s);j<E;++j){
                    uvec4 x=lkAt(CA lb,sec,j);
                    if(x.x!=s)break;
                    if(!pLinkOn(CA SA sb,N,x.w&0x7fffffffu)||cost[gb+x.y]==0u)continue;
                    uint gn=scratch[sb+8u+x.y];
                    if(gn==INF)continue;
                    uint tt=satAdd(gn,x.z);
                    if(tt<best){best=tt;next=x.y;flag=0x80000000u;}
                }
            }
            if(next==INF){broken=true;break;}
            if(fwd&&flag!=0u&&len-1u<P)path[i*P+len-1u]|=flag;   // s was entered over the link from next
            s=next;
            if(len<P)path[i*P+len]=s|(fwd?0u:flag);else status|=4u;
            len=len+1u;
        }
        if(broken)len=0u;
        else if(fwd&&len<=P){for(uint a=0u,b=len-1u;a<b;a=a+1u,b=b-1u){uint x=path[i*P+a];path[i*P+a]=path[i*P+b];path[i*P+b]=x;}}
        if(len>0u)status|=1u;
        if(!fwd&&p.extra.y!=0u&&len>2u&&len<=P){
            uint pick=min(len-1u,1u+((p.extra.y-1u)+i)%4u);
            uint ns=path[i*P+pick]&0x7fffffffu;
            scratch[sb+2u]=satAdd(scratch[sb+2u],LK?pH(CA SA sb,W,N,ns):gOctile(W,t,ns));
            scratch[sb+1u]=ns;
            pSolve(CA SA sb,W,N);
        }
    }
    results[i]=uvec4(gt,0u,len,status);
)S";

// gridAStar / GridAStarQuery: keys (f, ~g, cell), links after the 8 steps.
inline constexpr char kAStar[]=R"S(
    if(i>=p.info.z)return;
    uint W=p.info.x,H=p.info.y,N=p.info.w,LB=p.extra.z;
    bool LK=p.extra.w!=0u;
    uvec4 q=queries[i];
    uint s=q.x,t=q.y,maxE=q.z,sb=i*p.caps.x,hb=i*p.caps.y,cap=p.caps.y,hn=0u,status=0u,expanded=0u;
    uint G=sb,P=sb+N,WB=sb+3u*N;
    if(s>=N||t>=N||cost[s]==0u||cost[t]==0u){results[i]=uvec4(INF,0u,0u,0u);return;}
    for(uint c=0u;c<N;++c){scratch[G+c]=INF;scratch[P+c]=INF;}
    if(LK)lkSolve(CA SA LB,WB,W,0u,1u,t,false);
    scratch[G+s]=0u;
    uint hs=LK?lkH(CA SA LB,WB,W,0u,1u,t,false,s):gOctile(W,s,t);
    hPush(HA hb,cap,hn,uvec4(hs,0xffffffffu,s,0u));
    bool reached=false;
    while(hn>0u){
        if(maxE!=0u&&expanded>=maxE)break;
        uvec4 e=hPop(HA hb,hn);
        uint u=e.z;
        if(~e.y!=scratch[G+u])continue;
        expanded=expanded+1u;
        if(u==t){reached=true;break;}
        for(int k=0;k<8;++k){
            uint c=0u;
            int sv=gStep(CA 0u,W,H,u,k,c);
            if(sv<0)continue;
            uint v=uint(sv),nd=scratch[G+u]+c;
            if(nd<scratch[G+v]){
                scratch[G+v]=nd;scratch[P+v]=u;
                uint h=LK?lkH(CA SA LB,WB,W,0u,1u,t,false,v):gOctile(W,v,t);
                if(!hPush(HA hb,cap,hn,uvec4(nd+h,~nd,v,0u)))status|=2u;
            }
        }
        if(LK){
            uint E=cost[LB];
            for(uint j=lkFirst(CA LB,0u,u);j<E;++j){
                uvec4 x=lkAt(CA LB,0u,j);
                if(x.x!=u)break;
                if((x.w&0x80000000u)!=0u||cost[x.y]==0u)continue;
                uint nd=satAdd(scratch[G+u],x.z);
                if(nd<scratch[G+x.y]){
                    scratch[G+x.y]=nd;scratch[P+x.y]=u|0x80000000u;
                    uint h=lkH(CA SA LB,WB,W,0u,1u,t,false,x.y);
                    if(!hPush(HA hb,cap,hn,uvec4(satAdd(nd,h),~nd,x.y,0u)))status|=2u;
                }
            }
        }
    }
    uint len=0u;
    if(reached){
        status|=1u;
        for(uint c=t;c!=INF;c=pm(scratch[P+c]))len=len+1u;
        if(len>p.caps.z)status|=4u;
        else{uint k=len;for(uint c=t;c!=INF;c=pm(scratch[P+c])){k=k-1u;uint pr=scratch[P+c];path[i*p.caps.z+k]=c|(pr!=INF?(pr&0x80000000u):0u);}}
    }
    results[i]=uvec4(reached?scratch[G+t]:INF,expanded,len,status);
)S";

inline std::vector<GpuKernelSet::Source> sources(){
    const std::string params="uvec4 info; uvec4 caps; uvec4 extra;";
    // GLSL functions name their buffers directly, so a kernel only gets the
    // function groups whose buffers it binds (Metal passes them as CB/SB/HB).
    enum Groups {Grid=1,Heap=2,Plan=4,Heur=8};
    auto both=[&](std::initializer_list<GpuKernelBinding> b,const char* body,uint32_t n,int groups){
        std::string f=kPure;
        if(groups&Grid){f+=kLinkGrid;f+=kGrid;}
        if(groups&Heap)f+=kHeap;
        if(groups&Heur)f+=kLinkHeur;
        if(groups&Plan)f+=kPlanner;
        return GpuKernelSet::Source{gpuKernelSource(true,b,params,std::string(kMetalArgs)+f,body),
                                    gpuKernelSource(false,b,params,std::string(kGlslArgs)+f,body),n};
    };
    const std::initializer_list<GpuKernelBinding> query{{"uint","cost"},{"uvec4","queries"},{"uint","scratch",false},{"uvec4","heap",false},{"uvec4","results",false},{"uint","path",false}};
    return {
        both(query,kTheta,6,Grid|Heap|Heur),
        both(query,kJump,6,Grid|Heap|Heur),
        both(query,kBidirect,6,Grid|Heap|Heur),
        both({{"uint","cost"},{"uvec4","queries"},{"uint","cells"},{"uvec4","results",false},{"uint","path",false}},kPull,5,Grid),
        both({{"uint","base"},{"uvec4","planners"},{"uint","cost",false},{"uint","scratch",false},{"uvec4","heap",false}},kPlannerInit,5,Grid|Heap|Heur|Plan),
        both({{"uvec2","changes"},{"uint","cost",false},{"uint","scratch",false},{"uvec4","heap",false}},kPlannerChange,4,Grid|Heap|Heur|Plan),
        both({{"uint","cost"},{"uint","scratch",false},{"uvec4","heap",false},{"uvec4","results",false}},kPlannerCompute,4,Grid|Heap|Heur|Plan),
        both({{"uint","cost"},{"uint","scratch",false},{"uvec4","heap",false},{"uvec4","results",false},{"uint","path",false}},kPlannerPath,5,Grid|Heap|Heur|Plan),
        both(query,kAStar,6,Grid|Heap|Heur)};
}
} // namespace gpu_path_detail

struct GpuGridPathBuffers {
    gfx::BufferHandle cost;      // uint per cell (planners: uint per cell per planner)
    gfx::BufferHandle queries;   // uvec4 per query: start, goal, max expansions, 0 (Pull: offset, count, window, 0)
    gfx::BufferHandle scratch;   // uint, caps[0] per thread
    gfx::BufferHandle heap;      // uvec4, caps[1] per heap (bidirectional: two heaps per query)
    gfx::BufferHandle results;   // uvec4 per query
    gfx::BufferHandle path;      // uint, caps[2] per query
    gfx::BufferHandle cells;     // Pull: concatenated cell paths
    gfx::BufferHandle base;      // planners: the initial grid (uint per cell)
    gfx::BufferHandle changes;   // planners: uvec2 (cell, cost)
};

class GpuGridPathQueries {
    GpuKernelSet set_;
    static bool valid(const GpuGridPathParams& p){
        return p.info[0]&&p.info[1]&&p.info[2]&&p.info[3]==p.info[0]*p.info[1]&&p.info[0]<=kGridAnyAngleMaxSide&&
               p.info[1]<=kGridAnyAngleMaxSide&&p.info[2]<=kMaxGpuQueryEntries;
    }
public:
    enum Kernel : uint32_t {ThetaStar,JumpPoint,Bidirect,Pull,PlannerInit,PlannerChange,PlannerCompute,PlannerPath,AStar};
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,6);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,gpu_path_detail::sources(),"SPATIUM GPU grid path queries");
    }
    // ThetaStar / JumpPoint / Bidirect over b.cost (caps: scratch stride,
    // heap capacity, path capacity, JPS unit = gridUniformCost).
    bool encodeQueries(gfx::Device& d,Kernel k,const GpuGridPathBuffers& b,const GpuGridPathParams& p){
        if(!valid(p)||(k>Bidirect&&k!=AStar)||!gpuBuffersDistinct({b.cost,b.queries,b.scratch,b.heap,b.results,b.path}))return false;
        return set_.encode(d,k,{b.cost,b.queries,b.scratch,b.heap,b.results,b.path},&p,sizeof p,p.info[2]);
    }
    bool encodePull(gfx::Device& d,const GpuGridPathBuffers& b,const GpuGridPathParams& p){
        if(!valid(p)||!gpuBuffersDistinct({b.cost,b.queries,b.cells,b.results,b.path}))return false;
        return set_.encode(d,Pull,{b.cost,b.queries,b.cells,b.results,b.path},&p,sizeof p,p.info[2]);
    }
    // Planners: queries = (start, goal, lpa ? 1 : 0, 0); b.cost holds one grid per planner.
    bool encodePlannerInit(gfx::Device& d,const GpuGridPathBuffers& b,const GpuGridPathParams& p){
        if(!valid(p)||!gpuBuffersDistinct({b.base,b.queries,b.cost,b.scratch,b.heap}))return false;
        return set_.encode(d,PlannerInit,{b.base,b.queries,b.cost,b.scratch,b.heap},&p,sizeof p,p.info[2]);
    }
    bool encodePlannerChanges(gfx::Device& d,const GpuGridPathBuffers& b,const GpuGridPathParams& p){
        if(!valid(p)||!p.extra[0]||!gpuBuffersDistinct({b.changes,b.cost,b.scratch,b.heap}))return false;
        return set_.encode(d,PlannerChange,{b.changes,b.cost,b.scratch,b.heap},&p,sizeof p,p.info[2]);
    }
    bool encodePlannerCompute(gfx::Device& d,const GpuGridPathBuffers& b,const GpuGridPathParams& p){
        if(!valid(p)||!gpuBuffersDistinct({b.cost,b.scratch,b.heap,b.results}))return false;
        return set_.encode(d,PlannerCompute,{b.cost,b.scratch,b.heap,b.results},&p,sizeof p,p.info[2]);
    }
    bool encodePlannerPath(gfx::Device& d,const GpuGridPathBuffers& b,const GpuGridPathParams& p){
        if(!valid(p)||!gpuBuffersDistinct({b.cost,b.scratch,b.heap,b.results,b.path}))return false;
        return set_.encode(d,PlannerPath,{b.cost,b.scratch,b.heap,b.results,b.path},&p,sizeof p,p.info[2]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::nav
