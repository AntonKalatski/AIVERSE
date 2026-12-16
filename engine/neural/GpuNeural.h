// SYNAPSE (engine/neural): GPU twin of the float neural-network kernels (NeuralOps.h), one kernel body per kernel
// kind for Vulkan / OpenGL ES 3.1 / Metal through the shared RHI compute path (engine/spatial/GpuComputeKernel.h).
//
// Every kernel computes one output element per thread with the same formula and the same sequential order of
// inner reductions as the CPU reference; operands come from two storage buffers, W (constants, read-only) and A
// (activations, read-write), addressed by StepParams::slot exactly like the CPU StepMemory. Kernels with more output
// elements than one dispatch allows run as several dispatches with a base index.
//
// Integer kernels (Quantize, QMatMul, QConv; NeuralQuant.h): integer accumulation and requantization (GLSL builds the
// 64-bit product with imulExtended / uaddCarry, Metal uses long) and one rounded float multiply: BitExact.
// Float kernels check: Tolerance (float32; GPU exp / tanh / pow and fused multiply-add differ from the C library). Fixture
// tests/render/compute_gpu_neural_fixture.h: every kernel kind and the fixture models are compared element by element,
// |gpu - cpu| <= 1e-4 + 1e-3 |cpu| (stated in docs/neural.md); the integer path (stage N3) is bit-exact.
// Catalog: neural.gemm, neural.conv, neural.pointwise, neural.reduce, neural.layout, neural.recurrent (Tolerance),
// neural.int_gemm, neural.quantize (BitExact).
#pragma once
#include "NeuralOps.h"
#include "NeuralSession.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace aiverse::neural {

namespace gpu_neural_detail {

inline constexpr char kParams[] = "uvec4 head; uvec4 slot[2]; ivec4 iv[16]; vec4 fv[2];";

// Shared helpers (no buffer access, valid GLSL 450 / GLSL ES 3.1 / MSL).
inline constexpr char kDecl[] = R"S(
#define PI(k) p.iv[(k)>>2][(k)&3]
#define PF(k) p.fv[(k)>>2][(k)&3]
#define SLOT(k) p.slot[(k)>>2][(k)&3]
#define LD(s,k) ((((s)&0x80000000u)!=0u)?W[((s)&0x7fffffffu)+(k)]:A[(s)+(k)])
#define ST(s,k,v) A[(s)+(k)]=(v)
#define BIG 3.4028234663852886e38
float erfA(float x){
    float s=x<0.0?-1.0:1.0;float a=abs(x);
    float t=1.0/(1.0+0.3275911*a);
    float y=1.0-(((((1.061405429*t-1.453152027)*t)+1.421413741)*t-0.284496736)*t+0.254829592)*t*exp(-a*a);
    return s*y;
}
float sigm(float x){return 1.0/(1.0+exp(-x));}
uint nhash(uint x){x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;x^=x>>16;return x;}
float softp(float x){return x>20.0?x:log(1.0+exp(x));}
float fmodT(float a,float b){return a-b*trunc(a/b);}
float powT(float a,float b){
    if(a>=0.0)return pow(a,b);
    if(floor(b)!=b)return uintBitsToFloat(0x7fc00000u);
    float m=pow(-a,b);
    return fmodT(abs(b),2.0)==1.0?-m:m;
}
float roundE(float x){
    float r=floor(x+0.5);
    if(r-x==0.5&&fmodT(r,2.0)!=0.0)return r-1.0;
    return r;
}
float pw(int op,float a,float b,float c,float al,float be){
    switch(op){
    case 0:return a;
    case 1:return a+b;
    case 2:return a-b;
    case 3:return a*b;
    case 4:return a/b;
    case 5:return b==0.0?0.0:trunc(a/b);
    case 6:return powT(a,b);
    case 7:return a>b?a:b;
    case 8:return a<b?a:b;
    case 9:return a<0.0?a*b:a;
    case 10:return a==b?1.0:0.0;
    case 11:return a<b?1.0:0.0;
    case 12:return a>b?1.0:0.0;
    case 13:return a<=b?1.0:0.0;
    case 14:return a>=b?1.0:0.0;
    case 15:return (a!=0.0&&b!=0.0)?1.0:0.0;
    case 16:return (a!=0.0||b!=0.0)?1.0:0.0;
    case 17:{
        if(b==0.0)return 0.0;
        float m=fmodT(a,b);
        if(al!=0.0)return m;
        return (m!=0.0&&((m<0.0)!=(b<0.0)))?m+b:m;
    }
    case 18:return a!=0.0?b:c;
    case 19:return a*b+c;
    case 20:return a>0.0?a:0.0;
    case 21:return a<0.0?a*al:a;
    case 22:return sigm(a);
    case 23:return tanh(a);
    case 24:return 0.5*a*(1.0+erfA(a*0.70710678118654752));
    case 25:return 0.5*a*(1.0+tanh(0.79788456080286536*(a+0.044715*a*a*a)));
    case 26:return a<0.0?al*(exp(a)-1.0):a;
    case 27:return a<=0.0?be*(al*exp(a)-al):be*a;
    case 28:return max(0.0,min(1.0,al*a+be));
    case 29:return a*max(0.0,min(1.0,a/6.0+0.5));
    case 30:return max(al,min(be,a));
    case 31:return sqrt(a);
    case 32:return exp(a);
    case 33:return log(a);
    case 34:return -a;
    case 35:return abs(a);
    case 36:return 1.0/a;
    case 37:return erfA(a);
    case 38:return softp(a);
    case 39:return a==0.0?1.0:0.0;
    case 40:return floor(a);
    case 41:return ceil(a);
    case 42:return roundE(a);
    case 43:return trunc(a);
    case 44:return sin(a);
    case 45:return cos(a);
    case 46:return a>0.0?1.0:(a<0.0?-1.0:0.0);
    case 47:return a*tanh(softp(a));
    case 48:return a/(1.0+abs(a));
    case 49:return atan(a);
    default:return a;
    }
}
int posmod(int a,int b){if(a<0)a+=b*((-a)/b+1);return a%b;}
float resizeCoord(int mode,int o,float scale,int inLen,int outLen){
    if(mode==1)return float(o)/scale;
    if(mode==2)return outLen>1?float(o)*float(inLen-1)/float(outLen-1):0.0;
    if(mode==3)return outLen>1?(float(o)+0.5)/scale-0.5:0.0;
    if(mode==4)return (float(o)+0.5)/scale;
    return (float(o)+0.5)/scale-0.5;
}
int resizeNearest(int mode,float x,int len){
    int k;
    if(mode==1)k=int(floor(x+0.5));
    else if(mode==2)k=int(floor(x));
    else if(mode==3)k=int(ceil(x));
    else k=int(ceil(x-0.5));
    return max(0,min(len-1,k));
}
float clipG(float v,float c){return c>0.0?max(-c,min(c,v)):v;}
int clampQ(int v,bool u){return u?max(0,min(255,v)):max(-128,min(127,v));}
#define LDI(s,k) int(LD(s,k))
#define LDB(s,k) floatBitsToInt(LD(s,k))
#ifdef __METAL_VERSION__
#define RINT(x) rint(x)
int requant(int acc,int m,int n){long pr=long(acc)*long(m)+(long(1)<<(n-1));return int(pr>>n);}
#else
#define RINT(x) roundEven(x)
int requant(int acc,int m,int n){
    int hi;int lo;imulExtended(acc,m,hi,lo);
    uint addLo=n-1<32?(1u<<uint(n-1)):0u;uint addHi=n-1>=32?(1u<<uint(n-33)):0u;
    uint c;uint l=uaddCarry(uint(lo),addLo,c);int h=hi+int(addHi)+int(c);
    if(n>=32)return h>>(n-32);
    return int((uint(h)<<uint(32-n))|(l>>uint(n)));
}
#endif
)S";

inline constexpr char kHead[] = "    uint e=i+p.head.z;\n    if(e>=p.head.x)return;\n";

inline constexpr char kPointwise[] = R"S(
    int rank=PI(1);uint rem=e;uint oa=0u;uint ob=0u;uint oc=0u;
    for(int d=rank-1;d>=0;--d){
        uint n=uint(PI(8+d));uint k=rem%n;rem/=n;
        oa+=k*uint(PI(16+d));ob+=k*uint(PI(24+d));oc+=k*uint(PI(32+d));
    }
    int ins=PI(2);
    float a=LD(SLOT(0),oa);
    float b=0.0;if(ins>1)b=LD(SLOT(1),ob);
    float c=0.0;if(ins>2)c=LD(SLOT(2),oc);
    ST(SLOT(7),e,pw(PI(0),a,b,c,PF(0),PF(1)));
)S";

inline constexpr char kMatMul[] = R"S(
    uint M=uint(PI(0));uint N=uint(PI(1));uint K=uint(PI(2));
    uint n=e%N;uint mm=(e/N)%M;
    uint rem=e/(N*M);uint ba=0u;uint bb=0u;
    for(int d=PI(3)-1;d>=0;--d){uint s=uint(PI(8+d));uint k=rem%s;rem/=s;ba+=k*uint(PI(16+d));bb+=k*uint(PI(24+d));}
    bool ta=PI(4)!=0;bool tb=PI(5)!=0;
    uint sa=SLOT(0);uint sb=SLOT(1);
    float acc=0.0;
    for(uint k=0u;k<K;++k){
        float av=LD(sa,ba+(ta?k*M+mm:mm*K+k));
        float bv=LD(sb,bb+(tb?n*K+k:k*N+n));
        acc+=av*bv;
    }
    acc*=PF(0);
    if(PI(6)!=0)acc+=PF(1)*LD(SLOT(2),mm*uint(PI(30))+n*uint(PI(31)));
    ST(SLOT(7),e,pw(PI(7),acc,0.0,0.0,PF(2),PF(3)));
)S";

inline constexpr char kConv[] = R"S(
    int C=PI(1);int H=PI(2);int Wd=PI(3);int M=PI(4);int OH=PI(5);int OW=PI(6);int kH=PI(7);int kW=PI(8);
    int ow=int(e%uint(OW));int oh=int((e/uint(OW))%uint(OH));
    int mo=int((e/uint(OW*OH))%uint(M));int n=int(e/uint(OW*OH*M));
    int G=PI(15);int Cg=C/G;int Mg=M/G;int g=mo/Mg;
    uint sx=SLOT(0);uint sw=SLOT(1);
    float acc=0.0;
    for(int c=0;c<Cg;++c){
        int ci=g*Cg+c;
        for(int kh=0;kh<kH;++kh){
            int ih=oh*PI(9)-PI(11)+kh*PI(13);
            if(ih<0||ih>=H)continue;
            for(int kw=0;kw<kW;++kw){
                int iw=ow*PI(10)-PI(12)+kw*PI(14);
                if(iw<0||iw>=Wd)continue;
                acc+=LD(sx,uint(((n*C+ci)*H+ih)*Wd+iw))*LD(sw,uint(((mo*Cg+c)*kH+kh)*kW+kw));
            }
        }
    }
    if(PI(16)!=0)acc+=LD(SLOT(2),uint(mo));
    ST(SLOT(7),e,pw(PI(17),acc,0.0,0.0,PF(2),PF(3)));
)S";

inline constexpr char kConvTranspose[] = R"S(
    int C=PI(1);int H=PI(2);int Wd=PI(3);int M=PI(4);int OH=PI(5);int OW=PI(6);int kH=PI(7);int kW=PI(8);
    int sH=PI(9);int sW=PI(10);
    int ow=int(e%uint(OW));int oh=int((e/uint(OW))%uint(OH));
    int mo=int((e/uint(OW*OH))%uint(M));int n=int(e/uint(OW*OH*M));
    int G=PI(15);int Cg=C/G;int Mg=M/G;int g=mo/Mg;int mg=mo-g*Mg;
    uint sx=SLOT(0);uint sw=SLOT(1);
    float acc=0.0;
    for(int c=0;c<Cg;++c){
        int ci=g*Cg+c;
        for(int kh=0;kh<kH;++kh){
            int th=oh+PI(11)-kh*PI(13);
            if(th<0||th%sH!=0)continue;
            int ih=th/sH;
            if(ih>=H)continue;
            for(int kw=0;kw<kW;++kw){
                int tw=ow+PI(12)-kw*PI(14);
                if(tw<0||tw%sW!=0)continue;
                int iw=tw/sW;
                if(iw>=Wd)continue;
                acc+=LD(sx,uint(((n*C+ci)*H+ih)*Wd+iw))*LD(sw,uint(((ci*Mg+mg)*kH+kh)*kW+kw));
            }
        }
    }
    if(PI(16)!=0)acc+=LD(SLOT(2),uint(mo));
    ST(SLOT(7),e,pw(PI(17),acc,0.0,0.0,PF(2),PF(3)));
)S";

inline constexpr char kPool[] = R"S(
    int H=PI(2);int Wd=PI(3);int OH=PI(5);int OW=PI(6);
    int ow=int(e%uint(OW));int oh=int((e/uint(OW))%uint(OH));int nc=int(e/uint(OW*OH));
    int mode=PI(15);
    float acc=mode==0?-BIG:0.0;
    int count=0;int padded=0;
    uint sx=SLOT(0);
    for(int kh=0;kh<PI(7);++kh){
        int ih=oh*PI(9)-PI(11)+kh*PI(13);
        bool inH=ih>=0&&ih<H;
        bool inPadH=ih>=-PI(11)&&ih<H+PI(16);
        for(int kw=0;kw<PI(8);++kw){
            int iw=ow*PI(10)-PI(12)+kw*PI(14);
            bool inW=iw>=0&&iw<Wd;
            if(inPadH&&iw>=-PI(12)&&iw<Wd+PI(17))++padded;
            if(!inH||!inW)continue;
            float v=LD(sx,uint((nc*H+ih)*Wd+iw));
            if(mode==0)acc=v>acc?v:acc;
            else if(mode==3)acc+=powT(abs(v),PF(0));
            else acc+=v;
            ++count;
        }
    }
    if(mode==1)acc=count>0?acc/float(count):0.0;
    else if(mode==2)acc=padded>0?acc/float(padded):0.0;
    else if(mode==3)acc=powT(acc,1.0/PF(0));
    ST(SLOT(7),e,acc);
)S";

inline constexpr char kRowStats[] = R"S(
    uint len=uint(PI(1));uint inner=uint(PI(2));
    uint base=(e/inner)*len*inner+e%inner;
    uint sx=SLOT(0);
    if(PI(0)==0){
        float mx=-BIG;
        for(uint j=0u;j<len;++j){float v=LD(sx,base+j*inner);mx=v>mx?v:mx;}
        float s=0.0;
        for(uint j=0u;j<len;++j)s+=exp(LD(sx,base+j*inner)-mx);
        ST(SLOT(7),e*2u,mx);
        ST(SLOT(7),e*2u+1u,s);
    }else{
        float s=0.0;
        for(uint j=0u;j<len;++j)s+=LD(sx,base+j*inner);
        float mean=s/float(len);
        float v=0.0;
        for(uint j=0u;j<len;++j){float d=LD(sx,base+j*inner)-mean;v+=d*d;}
        ST(SLOT(7),e*2u,mean);
        ST(SLOT(7),e*2u+1u,1.0/sqrt(v/float(len)+PF(0)));
    }
)S";

inline constexpr char kRowApply[] = R"S(
    uint len=uint(PI(1));uint inner=uint(PI(2));
    uint row=(e/(len*inner))*inner+e%inner;uint j=(e/inner)%len;
    float x=LD(SLOT(0),e);float s0=LD(SLOT(1),row*2u);float s1=LD(SLOT(1),row*2u+1u);
    float y;
    int mode=PI(0);
    if(mode==0)y=exp(x-s0)/s1;
    else if(mode==1)y=x-s0-log(s1);
    else{
        uint k=mode==2?j:row%uint(PI(4));
        y=(x-s0)*s1*LD(SLOT(2),k);
        if(PI(3)!=0)y+=LD(SLOT(3),k);
    }
    ST(SLOT(7),e,y);
)S";

inline constexpr char kReduce[] = R"S(
    int rank=PI(1);int mode=PI(0);
    uint stride[8];
    uint s=1u;
    for(int d=rank-1;d>=0;--d){stride[d]=s;s*=uint(PI(8+d));}
    uint rem=e;uint base=0u;
    for(int d=rank-1;d>=0;--d){
        if(PI(16+d)!=0)continue;
        uint n=uint(PI(8+d));base+=(rem%n)*stride[d];rem/=n;
    }
    uint total=uint(PI(2));
    float acc=(mode==2||mode==9)?-BIG:((mode==3||mode==10)?BIG:(mode==4?1.0:0.0));
    float mx=-BIG;
    uint sx=SLOT(0);
    if(mode==8){
        for(uint r=0u;r<total;++r){
            uint rr=r;uint off=base;
            for(int d=rank-1;d>=0;--d){if(PI(16+d)==0)continue;uint n=uint(PI(8+d));off+=(rr%n)*stride[d];rr/=n;}
            float v=LD(sx,off);mx=v>mx?v:mx;
        }
    }
    uint best=0u;
    for(uint r=0u;r<total;++r){
        uint rr=r;uint off=base;
        for(int d=rank-1;d>=0;--d){if(PI(16+d)==0)continue;uint n=uint(PI(8+d));off+=(rr%n)*stride[d];rr/=n;}
        float v=LD(sx,off);
        if(mode==0||mode==1)acc+=v;
        else if(mode==2)acc=v>acc?v:acc;
        else if(mode==3)acc=v<acc?v:acc;
        else if(mode==4)acc*=v;
        else if(mode==5||mode==7)acc+=v*v;
        else if(mode==6)acc+=abs(v);
        else if(mode==8)acc+=exp(v-mx);
        else if(mode==9){if(v>acc||(PI(3)!=0&&v==acc)){acc=v;best=r;}}
        else if(mode==10){if(v<acc||(PI(3)!=0&&v==acc)){acc=v;best=r;}}
    }
    if(mode==1)acc/=float(total);
    else if(mode==7)acc=sqrt(acc);
    else if(mode==8)acc=mx+log(acc);
    else if(mode>=9)acc=float(best);
    ST(SLOT(7),e,acc);
)S";

inline constexpr char kCopy[] = R"S(
    uint rem=e;uint so=uint(PI(1));uint dof=uint(PI(2));
    for(int d=PI(0)-1;d>=0;--d){
        uint n=uint(PI(8+d));uint k=rem%n;rem/=n;
        so+=uint(int(k)*PI(16+d));dof+=k*uint(PI(24+d));
    }
    ST(SLOT(7),dof,LD(SLOT(0),so));
)S";

inline constexpr char kGather[] = R"S(
    uint L=uint(PI(0));uint inner=uint(PI(1));uint nI=uint(PI(2));
    uint inn=e%inner;uint j=(e/inner)%nI;uint o=e/(inner*nI);
    int k=int(LD(SLOT(1),j));
    if(k<0)k+=int(L);
    k=max(0,min(int(L)-1,k));
    ST(SLOT(7),e,LD(SLOT(0),(o*L+uint(k))*inner+inn));
)S";

inline constexpr char kPad[] = R"S(
    int rank=PI(0);int mode=PI(1);
    uint rem=e;uint off=0u;uint stride=1u;
    bool outside=false;
    for(int d=rank-1;d>=0;--d){
        uint n=uint(PI(8+d));int inl=PI(16+d);
        int k=int(rem%n)-PI(24+d);rem/=n;
        if(k<0||k>=inl){
            if(mode==0)outside=true;
            else if(mode==1){int per=inl>1?2*(inl-1):1;k=posmod(k,per);if(k>=inl)k=per-k;}
            else if(mode==2)k=k<0?0:inl-1;
            else k=posmod(k,inl);
        }
        if(!outside)off+=uint(k)*stride;
        stride*=uint(inl);
    }
    ST(SLOT(7),e,outside?PF(0):LD(SLOT(0),off));
)S";

inline constexpr char kResize[] = R"S(
    int H=PI(4);int Wd=PI(5);int OH=PI(6);int OW=PI(7);
    int ow=int(e%uint(OW));int oh=int((e/uint(OW))%uint(OH));
    uint base=(e/uint(OW*OH))*uint(H*Wd);
    float y=resizeCoord(PI(1),oh,PF(0),H,OH);float x=resizeCoord(PI(1),ow,PF(1),Wd,OW);
    uint sx=SLOT(0);
    float v;
    if(PI(0)==0){
        v=LD(sx,base+uint(resizeNearest(PI(2),y,H)*Wd+resizeNearest(PI(2),x,Wd)));
    }else{
        float yc=max(0.0,min(float(H-1),y));float xc=max(0.0,min(float(Wd-1),x));
        int y0=int(floor(yc));int x0=int(floor(xc));
        int y1=min(y0+1,H-1);int x1=min(x0+1,Wd-1);
        float fy=yc-float(y0);float fx=xc-float(x0);
        float a=LD(sx,base+uint(y0*Wd+x0));float b=LD(sx,base+uint(y0*Wd+x1));
        float c=LD(sx,base+uint(y1*Wd+x0));float d=LD(sx,base+uint(y1*Wd+x1));
        v=(a*(1.0-fx)+b*fx)*(1.0-fy)+(c*(1.0-fx)+d*fx)*fy;
    }
    ST(SLOT(7),e,v);
)S";

inline constexpr char kLstm[] = R"S(
    uint t=uint(PI(0));uint B=uint(PI(1));uint I=uint(PI(2));uint H=uint(PI(3));
    uint dir=uint(PI(4));uint D=uint(PI(5));
    uint b=e/H;uint h=e%H;
    float g[4];
    for(uint k=0u;k<4u;++k){
        uint row=dir*4u*H+k*H+h;
        float acc=0.0;
        for(uint q=0u;q<I;++q)acc+=LD(SLOT(0),(t*B+b)*I+q)*LD(SLOT(1),row*I+q);
        for(uint j=0u;j<H;++j)acc+=LD(SLOT(4),b*H+j)*LD(SLOT(2),row*H+j);
        if(PI(6)!=0)acc+=LD(SLOT(3),dir*8u*H+k*H+h)+LD(SLOT(3),dir*8u*H+4u*H+k*H+h);
        g[k]=clipG(acc,PF(0));
    }
    float ig=sigm(g[0]);float og=sigm(g[1]);
    float fg=PI(7)!=0?1.0-ig:sigm(g[2]);
    float cg=tanh(g[3]);
    float c=fg*LD(SLOT(5),b*H+h)+ig*cg;
    float hn=og*tanh(c);
    ST(SLOT(6),b*H+h,hn);
    ST(SLOT(6),B*H+b*H+h,c);
    ST(SLOT(7),((t*D+dir)*B+b)*H+h,hn);
)S";

inline constexpr char kGru[] = R"S(
    uint t=uint(PI(0));uint B=uint(PI(1));uint I=uint(PI(2));uint H=uint(PI(3));
    uint dir=uint(PI(4));uint D=uint(PI(5));
    uint b=e/H;uint h=e%H;
    bool bias=PI(6)!=0;bool lbr=PI(7)!=0;
    float gz=0.0;float gr=0.0;float gx=0.0;
    for(uint k=0u;k<3u;++k){
        uint row=dir*3u*H+k*H+h;
        float acc=0.0;
        for(uint q=0u;q<I;++q)acc+=LD(SLOT(0),(t*B+b)*I+q)*LD(SLOT(1),row*I+q);
        if(bias)acc+=LD(SLOT(3),dir*6u*H+k*H+h);
        if(k<2u){
            for(uint j=0u;j<H;++j)acc+=LD(SLOT(4),b*H+j)*LD(SLOT(2),row*H+j);
            if(bias)acc+=LD(SLOT(3),dir*6u*H+3u*H+k*H+h);
        }
        if(k==0u)gz=acc;else if(k==1u)gr=acc;else gx=acc;
    }
    if(PI(8)==0){
        float r=sigm(clipG(gr,PF(0)));
        ST(SLOT(5),b*H+h,r*LD(SLOT(4),b*H+h));
        return;
    }
    float z=sigm(clipG(gz,PF(0)));
    uint row2=dir*3u*H+2u*H+h;
    float rec=0.0;
    if(lbr){
        float r=sigm(clipG(gr,PF(0)));
        for(uint j=0u;j<H;++j)rec+=LD(SLOT(4),b*H+j)*LD(SLOT(2),row2*H+j);
        if(bias)rec+=LD(SLOT(3),dir*6u*H+3u*H+2u*H+h);
        rec*=r;
    }else{
        for(uint j=0u;j<H;++j)rec+=LD(SLOT(5),b*H+j)*LD(SLOT(2),row2*H+j);
        if(bias)rec+=LD(SLOT(3),dir*6u*H+3u*H+2u*H+h);
    }
    float hh=tanh(clipG(gx+rec,PF(0)));
    float hn=(1.0-z)*hh+z*LD(SLOT(4),b*H+h);
    ST(SLOT(6),b*H+h,hn);
    ST(SLOT(7),((t*D+dir)*B+b)*H+h,hn);
)S";

inline constexpr char kQuantize[] = R"S(
    uint c=PI(1)>1?(e/uint(PI(2)))%uint(PI(1)):0u;
    float sc=LD(SLOT(1),c);int zp=LDI(SLOT(2),c);
    if(PI(0)==0){
        float t=LD(SLOT(0),e)*sc;
        ST(SLOT(7),e,float(clampQ(int(RINT(t))+zp,PI(3)!=0)));
    }else{
        ST(SLOT(7),e,float(LDI(SLOT(0),e)-zp)*sc);
    }
)S";

inline constexpr char kQMatMul[] = R"S(
    uint M=uint(PI(0));uint N=uint(PI(1));uint K=uint(PI(2));
    uint n=e%N;uint mm=(e/N)%M;
    uint rem=e/(N*M);uint ba=0u;uint bb=0u;
    for(int d=PI(3)-1;d>=0;--d){uint s=uint(PI(8+d));uint k=rem%s;rem/=s;ba+=k*uint(PI(16+d));bb+=k*uint(PI(24+d));}
    uint col=PI(7)!=0?n:0u;
    int za=PI(4);int zb=LDI(SLOT(2),col);
    uint sa=SLOT(0);uint sb=SLOT(1);
    int acc=0;
    for(uint k=0u;k<K;++k)acc+=(LDI(sa,ba+mm*K+k)-za)*(LDI(sb,bb+k*N+n)-zb);
    int y=requant(acc,LDB(SLOT(3),col),LDB(SLOT(4),col))+PI(5);
    ST(SLOT(7),e,float(clampQ(y,PI(6)!=0)));
)S";

inline constexpr char kQConv[] = R"S(
    int C=PI(1);int H=PI(2);int Wd=PI(3);int M=PI(4);int OH=PI(5);int OW=PI(6);int kH=PI(7);int kW=PI(8);
    int ow=int(e%uint(OW));int oh=int((e/uint(OW))%uint(OH));
    int mo=int((e/uint(OW*OH))%uint(M));int n=int(e/uint(OW*OH*M));
    int G=PI(15);int Cg=C/G;int Mg=M/G;int g=mo/Mg;
    uint ch=PI(20)!=0?uint(mo):0u;
    int zx=PI(17);int zw=LDI(SLOT(5),ch);
    uint sx=SLOT(0);uint sw=SLOT(1);
    int acc=PI(16)!=0?LDB(SLOT(2),uint(mo)):0;
    for(int c=0;c<Cg;++c){
        int ci=g*Cg+c;
        for(int kh=0;kh<kH;++kh){
            int ih=oh*PI(9)-PI(11)+kh*PI(13);
            if(ih<0||ih>=H)continue;
            for(int kw=0;kw<kW;++kw){
                int iw=ow*PI(10)-PI(12)+kw*PI(14);
                if(iw<0||iw>=Wd)continue;
                acc+=(LDI(sx,uint(((n*C+ci)*H+ih)*Wd+iw))-zx)*(LDI(sw,uint(((mo*Cg+c)*kH+kh)*kW+kw))-zw);
            }
        }
    }
    int y=requant(acc,LDB(SLOT(3),ch),LDB(SLOT(4),ch))+PI(18);
    ST(SLOT(7),e,float(clampQ(y,PI(19)!=0)));
)S";

inline constexpr char kGatherElements[] = R"S(
    int rank=PI(0);int axis=PI(1);int L=PI(2);
    uint rem=e;uint off=0u;
    for(int d=rank-1;d>=0;--d){
        uint n=uint(PI(8+d));uint k=rem%n;rem/=n;
        if(d!=axis)off+=k*uint(PI(16+d));
    }
    int k=int(LD(SLOT(1),e));
    if(k<0)k+=L;
    k=max(0,min(L-1,k));
    ST(SLOT(7),e,LD(SLOT(0),off+uint(k)*uint(PI(16+axis))));
)S";

inline constexpr char kGatherND[] = R"S(
    int depth=PI(0);uint inner=uint(PI(1));uint rows=uint(PI(2));
    uint inn=e%inner;uint row=e/inner;uint b=row/rows;
    uint off=b*uint(PI(3))+inn;
    for(int t=0;t<depth;++t){
        int n=PI(8+t);
        int k=int(LD(SLOT(1),row*uint(depth)+uint(t)));
        if(k<0)k+=n;
        k=max(0,min(n-1,k));
        off+=uint(k)*uint(PI(16+t));
    }
    ST(SLOT(7),e,LD(SLOT(0),off));
)S";

inline constexpr char kScatterND[] = R"S(
    int depth=PI(0);int mode=PI(3);uint inner=uint(PI(1));uint rows=uint(PI(2));
    uint inn=e%inner;uint block=e/inner;
    float v=LD(SLOT(0),e);
    for(uint r=0u;r<rows;++r){
        uint target=0u;
        for(int t=0;t<depth;++t){
            int n=PI(8+t);
            int k=int(LD(SLOT(1),r*uint(depth)+uint(t)));
            if(k<0)k+=n;
            k=max(0,min(n-1,k));
            target+=uint(k)*uint(PI(16+t));
        }
        if(target!=block)continue;
        float u=LD(SLOT(2),r*inner+inn);
        if(mode==0)v=u;
        else if(mode==1)v=v+u;
        else if(mode==2)v=v*u;
        else if(mode==3)v=u>v?u:v;
        else v=u<v?u:v;
    }
    ST(SLOT(7),e,v);
)S";

inline constexpr char kCumSum[] = R"S(
    int L=PI(0);uint inner=uint(PI(1));
    uint inn=e%inner;uint a=(e/inner)%uint(L);uint o=e/(inner*uint(L));
    uint base=o*uint(L)*inner+inn;
    float acc=0.0;
    if(PI(3)==0){
        int last=PI(2)!=0?int(a)-1:int(a);
        for(int j=0;j<=last;++j)acc+=LD(SLOT(0),base+uint(j)*inner);
    }else{
        int first=PI(2)!=0?int(a)+1:int(a);
        for(int j=L-1;j>=first;--j)acc+=LD(SLOT(0),base+uint(j)*inner);
    }
    ST(SLOT(7),e,acc);
)S";

inline constexpr char kNonZero[] = R"S(
    int rank=PI(0);uint N=uint(PI(1));uint K=uint(max(1,PI(2)));
    uint d=e/K;uint j=e%K;
    uint seen=0u;uint at=N>0u?N-1u:0u;
    for(uint q=0u;q<N;++q){
        if(LD(SLOT(0),q)!=0.0){
            if(seen==j){at=q;break;}
            seen++;
        }
    }
    uint c=0u;
    for(int t=rank-1;t>=0;--t){
        uint n=uint(PI(8+t));
        if(t==int(d))c=at%n;
        at/=n;
    }
    ST(SLOT(7),e,float(c));
)S";

inline constexpr char kRandom[] = R"S(
    uint seed=uint(PI(1));
    uint h1=nhash(seed^nhash(e*2u+1u));uint h2=nhash(seed^nhash(e*2u+2u));
    float u1=float((h1>>8)+1u)*(1.0/16777216.0);float u2=float(h2>>8)*(1.0/16777216.0);
    float v;
    if(PI(0)==0)v=PF(0)+PF(1)*sqrt(-2.0*log(u1))*cos(6.283185307179586*u2);
    else v=PF(0)+(PF(1)-PF(0))*u2;
    ST(SLOT(7),e,v);
)S";

// Body per Kernel value (index = Kernel).
inline const char* body(Kernel k) {
    switch (k) {
    case Kernel::Pointwise: return kPointwise;
    case Kernel::MatMul: return kMatMul;
    case Kernel::Conv: return kConv;
    case Kernel::ConvTranspose: return kConvTranspose;
    case Kernel::Pool: return kPool;
    case Kernel::RowStats: return kRowStats;
    case Kernel::RowApply: return kRowApply;
    case Kernel::Reduce: return kReduce;
    case Kernel::Copy: return kCopy;
    case Kernel::Gather: return kGather;
    case Kernel::Pad: return kPad;
    case Kernel::Resize: return kResize;
    case Kernel::LstmStep: return kLstm;
    case Kernel::GruStep: return kGru;
    case Kernel::Quantize: return kQuantize;
    case Kernel::QMatMul: return kQMatMul;
    case Kernel::QConv: return kQConv;
    case Kernel::GatherElements: return kGatherElements;
    case Kernel::GatherND: return kGatherND;
    case Kernel::ScatterND: return kScatterND;
    case Kernel::CumSum: return kCumSum;
    case Kernel::NonZero: return kNonZero;
    case Kernel::Random: return kRandom;
    default: return nullptr;
    }
}

inline std::string source(Kernel k, bool metal) {
    return spatial::gpuKernelSource(metal, {{"float", "W"}, {"float", "A", false}}, kParams, kDecl, std::string(kHead) + body(k));
}

}  // namespace gpu_neural_detail

// Compiled kernels of every kind; encodes plan steps against caller-owned W / A storage buffers.
class GpuNeuralKernels {
    spatial::GpuKernelSet set_;
public:
    static constexpr uint32_t kKinds = uint32_t(Kernel::Count) - 1;   // Kernel::None is not compiled
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 2); }
    uint32_t splitThreads = spatial::kMaxGpuQueryEntries;   // threads per dispatch (tests lower it to cover splitting)
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        std::vector<spatial::GpuKernelSet::Source> src;
        for (uint32_t k = 1; k <= kKinds; ++k)
            src.push_back({gpu_neural_detail::source(Kernel(k), true), gpu_neural_detail::source(Kernel(k), false), 2});
        return set_.initialize(d, src, "SYNAPSE neural kernels");
    }
    bool ready(const gfx::Device& d) const { return set_.ready(d); }
    // One step inside the caller's open frame. Large steps are split into several dispatches.
    bool encode(gfx::Device& d, const StepParams& step, gfx::BufferHandle weights, gfx::BufferHandle arena) {
        if (!set_.ready(d) || !d.frameSerial() || step.kernel == 0 || step.kernel > kKinds || weights == arena) return false;
        StepParams p = step;
        const uint32_t split = std::clamp<uint32_t>(splitThreads, 1, spatial::kMaxGpuQueryEntries);
        for (uint32_t base = 0; base < step.count; base += split) {
            p.pad0 = base;   // head.z
            const uint32_t threads = std::min<uint32_t>(split, step.count - base);
            if (!set_.encode(d, step.kernel - 1, {weights, arena}, &p, sizeof p, threads)) return false;
        }
        return true;
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

// A planned model on the GPU: W uploaded once, A allocated once; inputs are written with updateBuffer, every step is
// encoded in order (the RHI orders compute dispatches with barriers) and outputs are read back from the arena prefix
// (the planner places graph outputs first).
class GpuNeuralRunner {
    GpuNeuralKernels kernels_;
    gfx::BufferHandle weights_{}, arena_{};
    gfx::Device* device_ = nullptr;
    uint32_t outputEnd_ = 0;
public:
    GpuNeuralRunner() = default;
    GpuNeuralRunner(const GpuNeuralRunner&) = delete;
    GpuNeuralRunner& operator=(const GpuNeuralRunner&) = delete;
    ~GpuNeuralRunner() { if (device_) shutdown(*device_); }

    bool initialize(gfx::Device& d, const NeuralPlan& plan) {
        if (device_ && device_ != &d) return false;
        if (!kernels_.initialize(d)) return false;
        device_ = &d;
        gfx::BufferDesc wd{};
        wd.type = gfx::BufferType::Storage;
        std::vector<float> w = plan.weights;
        w.resize(std::max<size_t>(w.size(), 4));
        wd.size = w.size() * sizeof(float);
        wd.data = w.data();
        weights_ = d.createBuffer(wd);
        gfx::BufferDesc ad{};
        ad.type = gfx::BufferType::Storage;
        std::vector<float> zero(std::max<uint32_t>(plan.arenaSize, 4), 0.f);
        ad.size = zero.size() * sizeof(float);
        ad.data = zero.data();
        arena_ = d.createBuffer(ad);
        outputEnd_ = 0;
        for (const PlanIo& o : plan.outputs)
            if (!(o.slot & kSlotConst)) outputEnd_ = std::max(outputEnd_, o.slot + o.count());
        for (const PlanGuard& g : plan.guards) outputEnd_ = std::max(outputEnd_, g.slot + uint32_t(g.values.size()));
        if (!weights_.valid() || !arena_.valid()) { shutdown(d); return false; }
        return true;
    }
    gfx::BufferHandle arena() const { return arena_; }
    GpuNeuralKernels& kernels() { return kernels_; }
    gfx::BufferHandle weights() const { return weights_; }
    uint32_t outputEnd() const { return outputEnd_; }

    // Writes an input region (floats at arena offset `slot`).
    void writeInput(gfx::Device& d, uint32_t slot, const float* data, uint32_t count) {
        d.updateBuffer(arena_, data, size_t(count) * sizeof(float), size_t(slot) * sizeof(float));
    }
    // Encodes every step inside the caller's open frame. False = do not use the results.
    bool encode(gfx::Device& d, const NeuralPlan& plan) { return encode(d, plan, 0, uint32_t(plan.steps.size())); }
    // Steps [first, end) only (the session encodes one kernel family at a time while profiling).
    bool encode(gfx::Device& d, const NeuralPlan& plan, uint32_t first, uint32_t end) {
        if (device_ != &d || end > plan.steps.size()) return false;
        for (uint32_t i = first; i < end; ++i)
            if (!kernels_.encode(d, plan.steps[i], weights_, arena_)) return false;
        return true;
    }
    // After GPU completion: the arena prefix that holds every output.
    bool readOutputs(gfx::Device& d, std::vector<float>& prefix) {
        prefix.resize(std::max<uint32_t>(outputEnd_, 1));
        return d.readBuffer(arena_, prefix.data(), prefix.size() * sizeof(float));
    }
    bool readArena(gfx::Device& d, std::vector<float>& all, uint32_t count) {
        all.resize(count);
        return d.readBuffer(arena_, all.data(), size_t(count) * sizeof(float));
    }
    void shutdown(gfx::Device& d) {
        if (device_ != &d) return;
        kernels_.shutdown(d);
        if (weights_.valid()) d.destroyBuffer(weights_);
        if (arena_.valid()) d.destroyBuffer(arena_);
        weights_ = {};
        arena_ = {};
        device_ = nullptr;
    }
};

}  // namespace aiverse::neural
