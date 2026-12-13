#pragma once
#include "engine/nav/GpuGridNavigation.h"
#include "engine/nav/NavMeshGeneration.h"

namespace aiverse::nav {

// GPU twin of NavMeshGeneration.h (NAV stage 2b). Every stage of GenField runs as a kernel over the same
// word layout (GenLayout) and window (GenWindows), so the buffer equals the CPU vector bit for bit:
//   Raster   one thread per column: every triangle in input order, exact clipped y range (I64 corner
//            heights by binary search), Recast span merge in local arrays.
//   Filter, Open, Connect   one thread per column, same rules.
//   Erode    init, then Jacobi relaxation src -> dst (2 * radius + 2 passes, even, ends in dist 0; the
//            fixpoint is unique, so it equals the CPU Gauss-Seidel result), then final areas.
//   Regions  min-label propagation over both-way links in a tile, pairs of passes until a pair changes
//            nothing (counter 1).
//   Contours boundary edges with their next edge, vertex and neighbour region; loop leaders (smallest key)
//            by pointer jumping; the leader thread simplifies its loop.
// Buffers: geo (ivec4: vertices, triangles a b c area, boxes as two ivec4), hf (uint, GenLayout::total()
// words, persistent between rebuilds), ctr (4 uint: 0 span overflow, 1 region changes).
struct alignas(16) GpuNavGenParams {
    std::array<uint32_t, 4> info{};   // width, depth, K, T = 2 * radius
    std::array<int32_t, 4> agent{};   // agentHeight, agentClimb, sub, tile
    std::array<uint32_t, 4> win{};    // x0, z0, x1, z1 (inclusive)
    std::array<uint32_t, 4> misc{};   // triangles, boxes, parity, filter flags (1 low hanging, 2 ledges, 4 low height)
    std::array<uint32_t, 4> more{};   // height, contourError, triangle base, box base (ivec4 index in geo)
};
struct GpuNavGenBuffers { gfx::BufferHandle geo, hf, ctr; };

namespace gpu_navgen_detail {
inline constexpr char kGlslArgs[] = "#define HB\n#define HA\n#define GB\n#define GA\n";
inline constexpr char kMetalArgs[] = "#define HB device uint* hf,\n#define HA hf,\n#define GB device const ivec4* geo,\n#define GA geo,\n";
inline constexpr char kDecl[] = R"S(
#define NONE 0xffffffffu
struct Lay { uint W; uint D; uint K; uint N; uint S; uint E; uint tile;
             uint solid; uint ocnt; uint open; uint oarea; uint con; uint farea; uint dist0; uint reg0; uint edges; };
Lay mkLay(uint W,uint D,uint K,uint tile){
    Lay l; l.W=W; l.D=D; l.K=K; l.N=W*D; l.S=l.N*K; l.E=4u*l.S; l.tile=tile;
    l.solid=l.N; l.ocnt=l.N+2u*l.S; l.open=2u*l.N+2u*l.S; l.oarea=2u*l.N+3u*l.S; l.con=2u*l.N+4u*l.S;
    l.farea=2u*l.N+5u*l.S; l.dist0=2u*l.N+6u*l.S; l.reg0=2u*l.N+8u*l.S; l.edges=2u*l.N+10u*l.S;
    return l;
}
int dxOf(int d){return d==0?-1:(d==2?1:0);}
int dzOf(int d){return d==1?1:(d==3?-1:0);}
int navFloorDiv(int a,int b){return a>=0?a/b:-((-a+b-1)/b);}
int navCeilDiv(int a,int b){return -navFloorDiv(-a,b);}
bool sameTileOf(Lay l,uint s,uint n){
    uint c=s/l.K,nc=n/l.K;
    return (c%l.W)/l.tile==(nc%l.W)/l.tile&&(c/l.W)/l.tile==(nc/l.W)/l.tile;
}
// floor(num / area) for area > 0 and num / area in [ylo, yhi]
int i64floor(I64 num,int area,int ylo,int yhi){
    int lo=ylo,hi=yhi;
    while(lo<hi){int mid=lo+(hi-lo+1)/2; if(i64cmp(i64mul(mid,area),num)<=0)lo=mid; else hi=mid-1;}
    return lo;
}
bool triRange(ivec4 A,ivec4 B,ivec4 C,int X0,int X1,int Z0,int Z1,OUT(int) lo,OUT(int) hi){
    lo=0;hi=0;
    int minX=min(A.x,min(B.x,C.x)),maxX=max(A.x,max(B.x,C.x)),minZ=min(A.z,min(B.z,C.z)),maxZ=max(A.z,max(B.z,C.z));
    if(maxX<X0||minX>X1||maxZ<Z0||minZ>Z1)return false;
    int l=2147483647,h=-2147483647;bool any=false;
    for(int k=0;k<3;++k){
        ivec4 V=k==0?A:(k==1?B:C);
        if(V.x>=X0&&V.x<=X1&&V.z>=Z0&&V.z<=Z1){l=min(l,V.y);h=max(h,V.y);any=true;}
    }
    for(int k=0;k<3;++k){
        ivec4 E0=k==0?A:(k==1?B:C);
        ivec4 E1=k==0?B:(k==1?C:A);
        for(int axis=0;axis<2;++axis){
            int a=axis!=0?E0.z:E0.x,b=axis!=0?E1.z:E1.x;
            if(a==b)continue;
            ivec4 P=a<b?E0:E1;
            ivec4 Q=a<b?E1:E0;
            int pu=axis!=0?P.z:P.x,qu=axis!=0?Q.z:Q.x,pv=axis!=0?P.x:P.z,qv=axis!=0?Q.x:Q.z;
            int den=qu-pu;
            int vlo=axis!=0?X0:Z0,vhi=axis!=0?X1:Z1;
            for(int side=0;side<2;++side){
                int line=axis!=0?(side!=0?Z1:Z0):(side!=0?X1:X0);
                if(line<pu||line>qu)continue;
                int num=line-pu;
                int vn=pv*den+(qv-pv)*num;
                if(vn<vlo*den||vn>vhi*den)continue;
                int yn=P.y*den+(Q.y-P.y)*num;
                l=min(l,navFloorDiv(yn,den));h=max(h,navCeilDiv(yn,den));any=true;
            }
        }
    }
    int ylo=min(A.y,min(B.y,C.y)),yhi=max(A.y,max(B.y,C.y));
    for(int c=0;c<4;++c){
        int px=(c&1)!=0?X1:X0,pz=(c&2)!=0?Z1:Z0;
        int w0=(C.x-B.x)*(pz-B.z)-(C.z-B.z)*(px-B.x);
        int w1=(A.x-C.x)*(pz-C.z)-(A.z-C.z)*(px-C.x);
        int w2=(B.x-A.x)*(pz-A.z)-(B.z-A.z)*(px-A.x);
        int area=w0+w1+w2;
        if(area==0)break;
        if(area<0){w0=-w0;w1=-w1;w2=-w2;area=-area;}
        if(w0<0||w1<0||w2<0)continue;
        I64 num=i64add(i64add(i64mul(w0,A.y),i64mul(w1,B.y)),i64mul(w2,C.y));
        int f=i64floor(num,area,ylo,yhi);
        int ce=i64cmp(i64mul(f,area),num)==0?f:f+1;
        l=min(l,f);h=max(h,ce);any=true;
    }
    lo=l;hi=h;
    return any;
}
// @functions
uint conOf(HB Lay l,uint s,int d){return (hf[l.con+s]>>(8u*uint(d)))&0xffu;}
uint nbOf(HB Lay l,uint s,int d){
    uint k=conOf(HA l,s,d);
    if(k==0xffu)return NONE;
    uint c=s/l.K;
    int x=int(c%l.W)+dxOf(d),z=int(c/l.W)+dzOf(d);
    return (uint(z)*l.W+uint(x))*l.K+k;
}
uint oyOf(HB Lay l,uint s){return hf[l.open+s]&0xffffu;}
bool linkedOf(HB Lay l,uint s,int d){
    uint n=nbOf(HA l,s,d);
    if(n==NONE)return false;
    uint a=hf[l.farea+s];
    if(a==0u||hf[l.farea+n]!=a||!sameTileOf(l,s,n))return false;
    return nbOf(HA l,n,(d+2)&3)==s;
}
bool boundaryOf(HB Lay l,uint s,int d){
    if(!linkedOf(HA l,s,d))return true;
    return hf[l.reg0+nbOf(HA l,s,d)]!=hf[l.reg0+s];
}
)S";

// Shared head of every kernel: layout and window coordinates. per = threads per column (1, K or 4K).
inline std::string head(const char* per) {
    return std::string(R"S(
    Lay l=mkLay(p.info.x,p.info.y,p.info.z,uint(p.agent.w));
    uint ww=p.win.z-p.win.x+1u,wd=p.win.w-p.win.y+1u;
    uint per=)S") + per + R"S(;
    if(i>=ww*wd*per)return;
    uint wc=i/per,sub=i%per;
    int x=int(p.win.x+wc%ww),z=int(p.win.y+wc/ww);
    uint c=uint(z)*l.W+uint(x);
)S";
}

inline constexpr char kRaster[] = R"S(
    int sb=p.agent.z,climb=p.agent.y,H=int(p.more.x);
    int X0=x*sb,Z0=z*sb,X1=X0+sb,Z1=Z0+sb;
    uint smn[33];uint smx[33];uint sar[33];uint tmn[33];uint tmx[33];uint tar[33];
    uint n=0u;bool over=false;
    for(uint t=0u;t<p.misc.x;++t){
        ivec4 tr=geo[p.more.z+t];
        int lo,hi;
        if(!triRange(geo[tr.x],geo[tr.y],geo[tr.z],X0,X1,Z0,Z1,lo,hi))continue;
        if(hi<0||lo>H)continue;
        uint nmin=uint(max(lo,0)),nmax=uint(min(hi,H)),nar=uint(tr.w);
        uint m=0u,j=0u;
        for(;j<n;++j){
            if(smx[j]<nmin){tmn[m]=smn[j];tmx[m]=smx[j];tar[m]=sar[j];++m;continue;}
            if(smn[j]>nmax)break;
            if(smn[j]<nmin)nmin=smn[j];
            if(smx[j]>nmax)nmax=smx[j];
            if(abs(int(nmax)-int(smx[j]))<=climb)nar=max(nar,sar[j]);
        }
        tmn[m]=nmin;tmx[m]=nmax;tar[m]=nar;++m;
        for(;j<n;++j){if(m>=33u)break;tmn[m]=smn[j];tmx[m]=smx[j];tar[m]=sar[j];++m;}
        if(m>l.K){over=true;m=l.K;}
        n=m;
        for(uint q=0u;q<m;++q){smn[q]=tmn[q];smx[q]=tmx[q];sar[q]=tar[q];}
    }
    if(over)ATOMIC_ADD(ctr,0u,1u);
    hf[c]=n;
    for(uint k=0u;k<l.K;++k){
        bool on=k<n;
        hf[l.solid+2u*(c*l.K+k)]=on?(smn[k]|(smx[k]<<16)):0u;
        hf[l.solid+2u*(c*l.K+k)+1u]=on?(sar[k]|(sar[k]<<8)):0u;
    }
)S";

inline constexpr char kFilter[] = R"S(
    int climb=p.agent.y,hgt=p.agent.x;
    uint n=hf[c];
    uint fa[32];
    for(uint k=0u;k<n;++k)fa[k]=hf[l.solid+2u*(c*l.K+k)+1u]&0xffu;
    if((p.misc.w&1u)!=0u){
        bool prevWalk=false;uint prevArea=0u;int prevMax=0;
        for(uint k=0u;k<n;++k){
            bool walk=fa[k]!=0u;
            int smax=int(hf[l.solid+2u*(c*l.K+k)]>>16);
            if(!walk&&prevWalk&&abs(smax-prevMax)<=climb)fa[k]=prevArea;
            prevWalk=walk;prevArea=fa[k];prevMax=smax;
        }
    }
    for(uint k=0u;k<n;++k){
        int bot=int(hf[l.solid+2u*(c*l.K+k)]>>16);
        int top=k+1u<n?int(hf[l.solid+2u*(c*l.K+k+1u)]&0xffffu):65535;
        if((p.misc.w&2u)!=0u&&fa[k]!=0u){
            int minh=65535,asmin=bot,asmax=bot;
            for(int d=0;d<4;++d){
                int nx=x+dxOf(d),nz=z+dzOf(d);
                if(nx<0||nz<0||nx>=int(l.W)||nz>=int(l.D)){minh=min(minh,-climb-bot);continue;}
                uint nc=uint(nz)*l.W+uint(nx),nn=hf[nc];
                int nbot=-climb,ntop=nn!=0u?int(hf[l.solid+2u*(nc*l.K)]&0xffffu):65535;
                if(min(top,ntop)-max(bot,nbot)>hgt)minh=min(minh,nbot-bot);
                for(uint j=0u;j<nn;++j){
                    nbot=int(hf[l.solid+2u*(nc*l.K+j)]>>16);
                    ntop=j+1u<nn?int(hf[l.solid+2u*(nc*l.K+j+1u)]&0xffffu):65535;
                    if(min(top,ntop)-max(bot,nbot)>hgt){
                        minh=min(minh,nbot-bot);
                        if(abs(nbot-bot)<=climb){asmin=min(asmin,nbot);asmax=max(asmax,nbot);}
                    }
                }
            }
            if(minh< -climb||asmax-asmin>climb)fa[k]=0u;
        }
        if((p.misc.w&4u)!=0u&&top-bot<hgt)fa[k]=0u;
    }
    for(uint k=0u;k<n;++k){
        uint at=l.solid+2u*(c*l.K+k)+1u;
        hf[at]=(hf[at]&0xffu)|(fa[k]<<8);
    }
)S";

inline constexpr char kOpen[] = R"S(
    uint n=hf[c];
    int sb=p.agent.z;
    int cx=x*sb+sb/2,cz=z*sb+sb/2;
    uint m=0u;
    for(uint k=0u;k<n;++k){
        uint a=hf[l.solid+2u*(c*l.K+k)+1u]>>8;
        if(a==0u)continue;
        uint y=hf[l.solid+2u*(c*l.K+k)]>>16;
        uint top=k+1u<n?(hf[l.solid+2u*(c*l.K+k+1u)]&0xffffu):65535u;
        uint ar=a;
        for(uint b=0u;b<p.misc.y;++b){
            ivec4 lo=geo[p.more.w+2u*b],hi=geo[p.more.w+2u*b+1u];
            if(cx>=lo.x&&cx<=hi.x&&cz>=lo.z&&cz<=hi.z&&int(y)>=lo.y&&int(y)<=hi.y)ar=uint(lo.w);
        }
        uint s=c*l.K+m;++m;
        hf[l.open+s]=y|(min(top-y,65535u)<<16);
        hf[l.oarea+s]=ar;
    }
    hf[l.ocnt+c]=m;
    for(uint k=m;k<l.K;++k){hf[l.open+c*l.K+k]=0u;hf[l.oarea+c*l.K+k]=0u;}
)S";

inline constexpr char kConnect[] = R"S(
    uint oc=hf[l.ocnt+c];
    for(uint k=0u;k<l.K;++k){
        uint pk=0xffffffffu;
        if(k<oc){
            uint s=c*l.K+k;
            int y=int(hf[l.open+s]&0xffffu),top=y+int(hf[l.open+s]>>16);
            for(int d=0;d<4;++d){
                int nx=x+dxOf(d),nz=z+dzOf(d);
                if(nx<0||nz<0||nx>=int(l.W)||nz>=int(l.D))continue;
                uint nc=uint(nz)*l.W+uint(nx),no=hf[l.ocnt+nc];
                for(uint j=0u;j<no;++j){
                    uint ns=nc*l.K+j;
                    int ny=int(hf[l.open+ns]&0xffffu),ntop=ny+int(hf[l.open+ns]>>16);
                    if(min(top,ntop)-max(y,ny)>=p.agent.x&&abs(ny-y)<=p.agent.y){
                        pk=(pk&~(0xffu<<(8u*uint(d))))|(j<<(8u*uint(d)));
                        break;
                    }
                }
            }
        }
        hf[l.con+c*l.K+k]=pk;
    }
)S";

inline constexpr char kErodeInit[] = R"S(
    uint s=c*l.K+sub,T=p.info.w,d0=0u;
    if(sub<hf[l.ocnt+c]&&hf[l.oarea+s]!=0u){
        uint cnt=0u;
        for(int d=0;d<4;++d){uint n=nbOf(HA l,s,d);if(n!=NONE&&hf[l.oarea+n]!=0u)++cnt;}
        d0=cnt==4u?T:0u;
    }
    hf[l.dist0+s]=d0;hf[l.dist0+l.S+s]=d0;
)S";

inline constexpr char kErodeStep[] = R"S(
    uint s=c*l.K+sub,T=p.info.w;
    uint src=l.dist0+p.misc.z*l.S,dst=l.dist0+(1u-p.misc.z)*l.S;
    uint best=hf[src+s];
    if(sub<hf[l.ocnt+c]){
        for(int d=0;d<4;++d){
            uint n=nbOf(HA l,s,d);
            if(n==NONE)continue;
            best=min(best,min(T,hf[src+n]+2u));
            uint n2=nbOf(HA l,n,(d+1)&3);
            if(n2!=NONE)best=min(best,min(T,hf[src+n2]+3u));
        }
    }
    hf[dst+s]=best;
)S";

inline constexpr char kErodeFinal[] = R"S(
    uint s=c*l.K+sub;
    hf[l.farea+s]=hf[l.dist0+s]<p.info.w?0u:hf[l.oarea+s];
)S";

inline constexpr char kRegionInit[] = R"S(
    uint s=c*l.K+sub;
    uint v=(sub<hf[l.ocnt+c]&&hf[l.farea+s]!=0u)?s+1u:0u;
    hf[l.reg0+s]=v;hf[l.reg0+l.S+s]=v;
)S";

inline constexpr char kRegionStep[] = R"S(
    uint s=c*l.K+sub;
    uint src=l.reg0+p.misc.z*l.S,dst=l.reg0+(1u-p.misc.z)*l.S;
    uint v=hf[src+s],old=v;
    if(v!=0u)for(int d=0;d<4;++d)if(linkedOf(HA l,s,d))v=min(v,hf[src+nbOf(HA l,s,d)]);
    hf[dst+s]=v;
    if(v!=old)ATOMIC_ADD(ctr,1u,1u);
)S";

inline constexpr char kEdgeInit[] = R"S(
    uint k=sub/4u;int d=int(sub%4u);
    uint s=c*l.K+k,e=s*4u+uint(d);
    uint nx=NONE,vtx=0u,vy=0u,nr=0u;
    if(k<hf[l.ocnt+c]&&hf[l.reg0+s]!=0u&&boundaryOf(HA l,s,d)){
        int dir=(d+1)&3;uint cur=s;
        for(int step=0;step<8;++step){
            if(boundaryOf(HA l,cur,dir)){nx=cur*4u+uint(dir);break;}
            cur=nbOf(HA l,cur,dir);dir=(dir+3)&3;
        }
        uint px=uint(x),pz=uint(z);
        if(d==0)pz+=1u;else if(d==1){px+=1u;pz+=1u;}else if(d==2)px+=1u;
        uint ch=oyOf(HA l,s);int dp=(d+1)&3;
        uint a=nbOf(HA l,s,d);
        if(a!=NONE){ch=max(ch,oyOf(HA l,a));uint b=nbOf(HA l,a,dp);if(b!=NONE)ch=max(ch,oyOf(HA l,b));}
        a=nbOf(HA l,s,dp);
        if(a!=NONE){ch=max(ch,oyOf(HA l,a));uint b=nbOf(HA l,a,d);if(b!=NONE)ch=max(ch,oyOf(HA l,b));}
        vtx=px|(pz<<16);vy=ch;
        uint n=nbOf(HA l,s,d);
        nr=(n!=NONE&&sameTileOf(l,s,n))?hf[l.reg0+n]:0u;
    }
    uint E=l.E,b=l.edges;
    hf[b+e]=nx;
    hf[b+E+e]=nx!=NONE?nx:e;      hf[b+2u*E+e]=nx!=NONE?e:NONE;
    hf[b+3u*E+e]=nx!=NONE?nx:e;   hf[b+4u*E+e]=nx!=NONE?e:NONE;
    hf[b+5u*E+e]=vtx;hf[b+6u*E+e]=vy;hf[b+7u*E+e]=nr;hf[b+8u*E+e]=0u;
)S";

inline constexpr char kEdgeJump[] = R"S(
    uint e=(c*l.K+sub/4u)*4u+sub%4u;
    uint E=l.E,b=l.edges;
    uint js=b+E+p.misc.z*2u*E,ls=js+E,jd=b+E+(1u-p.misc.z)*2u*E,ld=jd+E;
    uint j=hf[js+e];
    if(hf[b+e]==NONE){hf[jd+e]=j;hf[ld+e]=hf[ls+e];return;}
    hf[ld+e]=min(hf[ls+e],hf[ls+j]);
    hf[jd+e]=hf[js+j];
)S";

inline constexpr char kSimplify[] = R"S(
    uint e0=(c*l.K+sub/4u)*4u+sub%4u;
    uint E=l.E,b=l.edges,NX=b,KP=b+8u*E,VX=b+5u*E,NR=b+7u*E;
    if(hf[NX+e0]==NONE||hf[b+2u*E+e0]!=e0)return;
    bool anyKept=false;uint ll=e0,ur=e0,e=e0;uint guard=0u;
    do{
        uint n=hf[NX+e];
        if(hf[NR+e]!=hf[NR+n]){hf[KP+e]=1u;anyKept=true;}
        int ex=int(hf[VX+e]&0xffffu),ez=int(hf[VX+e]>>16);
        int lx=int(hf[VX+ll]&0xffffu),lz=int(hf[VX+ll]>>16),ux=int(hf[VX+ur]&0xffffu),uz=int(hf[VX+ur]>>16);
        if(ex<lx||(ex==lx&&ez<lz))ll=e;
        if(ex>ux||(ex==ux&&ez>uz))ur=e;
        e=n;++guard;
    }while(e!=e0&&guard<E);
    if(!anyKept){hf[KP+ll]=1u;hf[KP+ur]=1u;}
    uint start=e0;
    while(hf[KP+start]==0u)start=hf[NX+start];
    int err2=int(p.more.y*p.more.y);
    uint a=start;guard=0u;
    do{
        uint bb=hf[NX+a];
        while(hf[KP+bb]==0u)bb=hf[NX+bb];
        uint first=hf[NX+a];
        bool inserted=false;
        if(hf[NR+first]==0u&&first!=bb){
            int ax=int(hf[VX+a]&0xffffu),az=int(hf[VX+a]>>16),bx=int(hf[VX+bb]&0xffffu),bz=int(hf[VX+bb]>>16);
            int dx=bx-ax,dz=bz-az;
            int len2=dx*dx+dz*dz;
            I64 best=i64from(-1);uint bestE=NONE;
            for(uint q=first;q!=bb;q=hf[NX+q]){
                int qx=int(hf[VX+q]&0xffffu),qz=int(hf[VX+q]>>16);
                I64 m;
                if(len2>0){int cr=dx*(qz-az)-dz*(qx-ax);m=i64mul(4*cr,4*cr);}
                else{int ex2=qx-ax,ez2=qz-az;m=i64add(i64mul(4*ex2,4*ex2),i64mul(4*ez2,4*ez2));}
                if(i64cmp(m,best)>0){best=m;bestE=q;}
            }
            I64 thr=len2>0?i64mul(err2,len2):i64from(err2);
            if(bestE!=NONE&&i64cmp(best,thr)>0){hf[KP+bestE]=1u;inserted=true;}
        }
        if(!inserted)a=bb;
        ++guard;
    }while(a!=start&&guard<E);
)S";

inline constexpr char kReset[] = R"S(
    if(i<4u)ctr[i]=0u;
)S";

enum Kernel : uint32_t { Raster, Filter, Open, Connect, ErodeInit, ErodeStep, ErodeFinal, RegionInit, RegionStep, EdgeInit, EdgeJump, Simplify, Reset };

inline std::vector<GpuKernelSet::Source> sources() {
    const std::string params = "uvec4 info; ivec4 agent; uvec4 win; uvec4 misc; uvec4 more;";
    auto one = [&](const std::string& body, bool atomicCtr, bool metal) {
        const std::string decl = std::string(metal ? kMetalArgs : kGlslArgs) + kDecl;
        return gpuKernelSource(metal, {{"ivec4", "geo"}, {"uint", "hf", false}, {"uint", "ctr", false, atomicCtr}}, params, decl, body);
    };
    auto both = [&](const std::string& body, bool atomicCtr = false) { return GpuKernelSet::Source{one(body, atomicCtr, true), one(body, atomicCtr, false), 3}; };
    const std::string col = head("1u"), slot = head("l.K"), edge = head("4u*l.K");
    return {both(col + kRaster, true), both(col + kFilter), both(col + kOpen), both(col + kConnect), both(slot + kErodeInit),
            both(slot + kErodeStep), both(slot + kErodeFinal), both(slot + kRegionInit), both(slot + kRegionStep, true),
            both(edge + kEdgeInit), both(edge + kEdgeJump), both(edge + kSimplify), both(kReset)};
}
} // namespace gpu_navgen_detail

class GpuNavGeneration {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return gpuKernelSupported(d, 3); }
    bool initialize(gfx::Device& d) { return supported(d) && set_.initialize(d, gpu_navgen_detail::sources(), "NAV GPU navmesh generation"); }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }

    // geo buffer contents for a snapped input.
    static std::vector<std::array<int32_t, 4>> geoWords(const GenInput& in) {
        std::vector<std::array<int32_t, 4>> g;
        for (const auto& v : in.verts) g.push_back({v.x, v.y, v.z, 0});
        for (const auto& t : in.tris) g.push_back({int32_t(t[0]), int32_t(t[1]), int32_t(t[2]), int32_t(t[3])});
        for (const auto& b : in.boxes) { g.push_back({b[0], b[1], b[2], b[6]}); g.push_back({b[3], b[4], b[5], 0}); }
        if (g.empty()) g.push_back({0, 0, 0, 0});
        return g;
    }
    static GpuNavGenParams params(const GenConfig& c, const GenInput& in, const GenWindow& w) {
        GpuNavGenParams p;
        p.info = {uint32_t(c.width), uint32_t(c.depth), c.maxSpans, uint32_t(2 * c.agentRadius)};
        p.agent = {c.agentHeight, c.agentClimb, c.sub, c.tile};
        p.win = {uint32_t(w.x0), uint32_t(w.z0), uint32_t(w.x1), uint32_t(w.z1)};
        p.misc = {uint32_t(in.tris.size()), uint32_t(in.boxes.size()), 0,
                  (c.filterLowHanging ? 1u : 0u) | (c.filterLedges ? 2u : 0u) | (c.filterLowHeight ? 4u : 0u)};
        p.more = {uint32_t(c.height), uint32_t(c.contourError), uint32_t(in.verts.size()), uint32_t(in.verts.size() + in.tris.size())};
        return p;
    }
    static uint32_t threads(const GenWindow& w, uint32_t per) { return w.empty() ? 0u : uint32_t((w.x1 - w.x0 + 1) * (w.z1 - w.z0 + 1)) * per; }
    bool encode(gfx::Device& d, gpu_navgen_detail::Kernel k, const GpuNavGenBuffers& b, const GpuNavGenParams& p, uint32_t threads) {
        if (!threads) return true;
        return gpuBuffersDistinct({b.geo, b.hf, b.ctr}) && set_.encode(d, k, {b.geo, b.hf, b.ctr}, &p, sizeof p, threads);
    }
    // Raster .. erosion of GenWindows (counter 0 > 0 afterwards: span overflow).
    bool encodeField(gfx::Device& d, const GpuNavGenBuffers& b, const GenConfig& c, const GenInput& in, const GenWindows& ws) {
        using namespace gpu_navgen_detail;
        const uint32_t K = c.maxSpans;
        auto P = [&](const GenWindow& w, uint32_t parity = 0) { auto p = params(c, in, w); p.misc[2] = parity; return p; };
        bool ok = encode(d, Reset, b, P(ws.erode), 4) &&
                  encode(d, Raster, b, P(ws.raster), threads(ws.raster, 1)) && encode(d, Filter, b, P(ws.filter), threads(ws.filter, 1)) &&
                  encode(d, Open, b, P(ws.open), threads(ws.open, 1)) && encode(d, Connect, b, P(ws.connect), threads(ws.connect, 1)) &&
                  encode(d, ErodeInit, b, P(ws.erode), threads(ws.erode, K));
        if (c.agentRadius > 0)
            for (uint32_t s = 0; ok && s < uint32_t(2 * c.agentRadius + 2); ++s) ok = encode(d, ErodeStep, b, P(ws.erode, s & 1u), threads(ws.erode, K));
        return ok && encode(d, ErodeFinal, b, P(ws.erode), threads(ws.erode, K));
    }
    bool encodeRegionInit(gfx::Device& d, const GpuNavGenBuffers& b, const GenConfig& c, const GenInput& in, const GenWindow& tiles) {
        return encode(d, gpu_navgen_detail::RegionInit, b, params(c, in, tiles), threads(tiles, c.maxSpans));
    }
    // `pairs` pairs of region passes after resetting counter 1 (0 changes over a batch: converged).
    bool encodeRegionPairs(gfx::Device& d, const GpuNavGenBuffers& b, const GenConfig& c, const GenInput& in, const GenWindow& tiles, uint32_t pairs) {
        using namespace gpu_navgen_detail;
        auto p = params(c, in, tiles);
        if (!encode(d, Reset, b, p, 4)) return false;
        for (uint32_t i = 0; i < 2 * pairs; ++i) { p.misc[2] = i & 1u; if (!encode(d, RegionStep, b, p, threads(tiles, c.maxSpans))) return false; }
        return true;
    }
    bool encodeContours(gfx::Device& d, const GpuNavGenBuffers& b, const GenConfig& c, const GenInput& in, const GenWindow& tiles) {
        using namespace gpu_navgen_detail;
        auto p = params(c, in, tiles);
        const uint32_t n = threads(tiles, 4 * c.maxSpans);
        if (!encode(d, EdgeInit, b, p, n)) return false;
        // loops stay inside a tile: 2^rounds >= edges of a tile
        uint32_t rounds = 1;
        while ((uint64_t(1) << rounds) < uint64_t(c.tile) * uint64_t(c.tile) * 4u * c.maxSpans) ++rounds;
        rounds += rounds & 1u;
        for (uint32_t r = 0; r < rounds; ++r) { p.misc[2] = r & 1u; if (!encode(d, EdgeJump, b, p, n)) return false; }
        p.misc[2] = 0;
        return encode(d, Simplify, b, p, n);
    }
};

// Whole pipeline for GenWindows. submit(encode) runs `encode` (bool()) in a frame and waits for the GPU;
// readCounters(out) reads the four counters. Returns false on encode failure or span overflow.
template <class Submit, class ReadCounters>
inline bool gpuNavGenerate(gfx::Device& d, GpuNavGeneration& g, const GpuNavGenBuffers& b, const GenConfig& c, const GenInput& in,
                           const GenWindows& ws, Submit&& submit, ReadCounters&& readCounters, uint32_t* regionBatches = nullptr) {
    std::array<uint32_t, 4> ctr{};
    if (!submit([&] { return g.encodeField(d, b, c, in, ws) && g.encodeRegionInit(d, b, c, in, ws.tiles); })) return false;
    readCounters(ctr);
    if (ctr[0]) return false;
    uint32_t batches = 0;
    for (;;) {
        ++batches;
        if (!submit([&] { return g.encodeRegionPairs(d, b, c, in, ws.tiles, 8); })) return false;
        readCounters(ctr);
        if (!ctr[1] || batches > 1u + uint32_t(c.tile) * uint32_t(c.tile) * c.maxSpans) break;
    }
    if (regionBatches) *regionBatches = batches;
    return submit([&] { return g.encodeContours(d, b, c, in, ws.tiles); });
}

} // namespace aiverse::nav
