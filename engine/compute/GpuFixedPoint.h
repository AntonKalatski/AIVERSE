#pragma once

namespace aiverse::spatial {

// Deterministic Q47.16 fixed point (engine/core/Fixed.h) for SPATIUM GPU twins,
// in the GLSL/MSL common subset of GpuComputeKernel.h. A Fixed raw value is a
// uvec2 (low, high 32 bits, two's complement) in both dialects and only
// 32-bit integer operations are used, so GLSL and Metal produce the same bits
// as the CPU:
//   xMul  = detail::mulShift(a, b, 16): exact 128-bit product, + 2^15, >> 16
//   xDiv  = Fixed::operator/: (a / b) << 16 + ((a % b) << 16) / b, truncating,
//           wrapping like int64, saturating on division by zero
//   xSqrt = fxSqrt (isqrt64 of raw << 16, or of raw then << 8 for raw >= 2^47)
// A 2D vector (Vec2) is a uvec4: xy = x, zw = y. Vector helpers follow Vec2's
// operator order (dot = x * o.x + y * o.y, each product rounded).
inline constexpr char kGpuFixedFunctions[]=R"S(
uvec2 xFromRaw(uint lo,uint hi){return uvec2(lo,hi);}
uvec2 xAdd(uvec2 a,uvec2 b){uint lo=a.x+b.x;return uvec2(lo,a.y+b.y+(lo<a.x?1u:0u));}
uvec2 xSub(uvec2 a,uvec2 b){return uvec2(a.x-b.x,a.y-b.y-(a.x<b.x?1u:0u));}
uvec2 xNeg(uvec2 a){return xSub(uvec2(0u,0u),a);}
bool xNegative(uvec2 a){return (a.y&0x80000000u)!=0u;}
bool xIsZero(uvec2 a){return (a.x|a.y)==0u;}
bool xPositive(uvec2 a){return !xNegative(a)&&!xIsZero(a);}
bool xLt(uvec2 a,uvec2 b){return a.y!=b.y?int(a.y)<int(b.y):a.x<b.x;}
bool xLe(uvec2 a,uvec2 b){return !xLt(b,a);}
bool uLt(uvec2 a,uvec2 b){return a.y!=b.y?a.y<b.y:a.x<b.x;}
uvec2 xAbs(uvec2 a){return xNegative(a)?xNeg(a):a;}
uvec2 xMin(uvec2 a,uvec2 b){return xLt(a,b)?a:b;}
uvec2 xMax(uvec2 a,uvec2 b){return xLt(a,b)?b:a;}
uvec2 xClamp(uvec2 v,uvec2 lo,uvec2 hi){return xMin(xMax(v,lo),hi);}
uvec2 xShl16(uvec2 a){return uvec2(a.x<<16,(a.y<<16)|(a.x>>16));}
uvec2 xShl8(uvec2 a){return uvec2(a.x<<8,(a.y<<8)|(a.x>>24));}
uvec2 uShr1(uvec2 a){return uvec2((a.x>>1)|(a.y<<31),a.y>>1);}
uvec2 uShr2(uvec2 a){return uvec2((a.x>>2)|(a.y<<30),a.y>>2);}
uvec2 mul32(uint a,uint b){
    uint a0=a&0xffffu,a1=a>>16,b0=b&0xffffu,b1=b>>16;
    uint p00=a0*b0,p01=a0*b1,p10=a1*b0,p11=a1*b1;
    uint mid=(p00>>16)+(p01&0xffffu)+(p10&0xffffu);
    return uvec2((p00&0xffffu)|(mid<<16),p11+(p01>>16)+(p10>>16)+(mid>>16));
}
uvec2 xMul(uvec2 a,uvec2 b){
    bool neg=xNegative(a)!=xNegative(b);
    uvec2 ua=xAbs(a),ub=xAbs(b);
    uvec2 p00=mul32(ua.x,ub.x),p01=mul32(ua.x,ub.y),p10=mul32(ua.y,ub.x),p11=mul32(ua.y,ub.y);
    uint r0=p00.x,r1=p00.y,c2=0u,c3=0u;
    r1=r1+p01.x;if(r1<p01.x)c2=c2+1u;
    r1=r1+p10.x;if(r1<p10.x)c2=c2+1u;
    uint r2=p01.y;
    r2=r2+p10.y;if(r2<p10.y)c3=c3+1u;
    r2=r2+p11.x;if(r2<p11.x)c3=c3+1u;
    r2=r2+c2;if(r2<c2)c3=c3+1u;
    uint r3=p11.y+c3;
    if(neg){
        r0=~r0;r1=~r1;r2=~r2;r3=~r3;
        r0=r0+1u;
        if(r0==0u){r1=r1+1u;if(r1==0u){r2=r2+1u;if(r2==0u)r3=r3+1u;}}
    }
    uint t=r0+0x8000u;
    if(t<r0){r1=r1+1u;if(r1==0u){r2=r2+1u;if(r2==0u)r3=r3+1u;}}
    r0=t;
    return uvec2((r0>>16)|(r1<<16),(r1>>16)|(r2<<16));
}
void uDivMod(uvec2 n,uvec2 d,INOUT(uvec2) q,INOUT(uvec2) r){
    q=uvec2(0u,0u);r=uvec2(0u,0u);
    for(int b=63;b>=0;--b){
        uint bit=b>=32?((n.y>>uint(b-32))&1u):((n.x>>uint(b))&1u);
        r=uvec2((r.x<<1)|bit,(r.y<<1)|(r.x>>31));
        if(!uLt(r,d)){
            r=xSub(r,d);
            if(b>=32)q.y=q.y|(1u<<uint(b-32));else q.x=q.x|(1u<<uint(b));
        }
    }
}
void xDivMod(uvec2 a,uvec2 b,INOUT(uvec2) q,INOUT(uvec2) r){
    bool na=xNegative(a),nb=xNegative(b);
    uvec2 uq=uvec2(0u,0u),ur=uvec2(0u,0u);
    uDivMod(xAbs(a),xAbs(b),uq,ur);
    q=na!=nb?xNeg(uq):uq;
    r=na?xNeg(ur):ur;
}
uvec2 xDiv(uvec2 a,uvec2 b){
    if(xIsZero(b))return xNegative(a)?uvec2(0u,0x80000000u):uvec2(0xffffffffu,0x7fffffffu);
    uvec2 q=uvec2(0u,0u),r=uvec2(0u,0u),q2=uvec2(0u,0u),r2=uvec2(0u,0u);
    xDivMod(a,b,q,r);
    xDivMod(xShl16(r),b,q2,r2);
    return xAdd(xShl16(q),q2);
}
uvec2 uIsqrt(uvec2 v){
    uvec2 res=uvec2(0u,0u),bit=uvec2(0u,0x40000000u);
    while(uLt(v,bit))bit=uShr2(bit);
    while(!xIsZero(bit)){
        uvec2 rb=xAdd(res,bit);
        if(!uLt(v,rb)){v=xSub(v,rb);res=xAdd(uShr1(res),bit);}
        else res=uShr1(res);
        bit=uShr2(bit);
    }
    return res;
}
uvec2 xSqrt(uvec2 a){
    if(!xPositive(a))return uvec2(0u,0u);
    if(uLt(a,uvec2(0u,0x8000u)))return uIsqrt(xShl16(a));
    return xShl8(uIsqrt(a));
}
uvec4 v2(uvec2 x,uvec2 y){return uvec4(x.x,x.y,y.x,y.y);}
uvec2 vX(uvec4 v){return uvec2(v.x,v.y);}
uvec2 vY(uvec4 v){return uvec2(v.z,v.w);}
uvec4 vAdd(uvec4 a,uvec4 b){return v2(xAdd(vX(a),vX(b)),xAdd(vY(a),vY(b)));}
uvec4 vSub(uvec4 a,uvec4 b){return v2(xSub(vX(a),vX(b)),xSub(vY(a),vY(b)));}
uvec4 vScale(uvec4 a,uvec2 s){return v2(xMul(vX(a),s),xMul(vY(a),s));}
uvec4 vDivS(uvec4 a,uvec2 s){return v2(xDiv(vX(a),s),xDiv(vY(a),s));}
uvec2 vDot(uvec4 a,uvec4 b){return xAdd(xMul(vX(a),vX(b)),xMul(vY(a),vY(b)));}
uvec2 vLenSq(uvec4 a){return vDot(a,a);}
uvec2 vLen(uvec4 a){return xSqrt(vLenSq(a));}
)S";

} // namespace aiverse::spatial
