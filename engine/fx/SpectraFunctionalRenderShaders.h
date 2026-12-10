// Metal/GLSL shared analytic field sampler. Pure mode slots 0/1, hybrid 2/3 contain
// packed float4 records, not gas cells. Header: count, masks, global bits, time;
// second vector: detail, tight world extent.xyz. Part stride 8 float4, mask stride 3 float4.
#pragma once
namespace aiverse::spectra::volume::render_shaders {
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kFunctionalSampler = "";
#else
inline constexpr const char* kFunctionalSampler=R"VOL(
float smooth01(float x){x=clamp(x,0.0f,1.0f);return x*x*(3.0f-2.0f*x);}
float detailFade(float detail,float octave){return clamp(detail-octave,0.0f,1.0f);}
uint sheetHash(int3 p){
    uint n=uint(p.x)*73856093u ^ uint(p.y)*19349663u ^ uint(p.z)*83492791u;
    n^=n>>16u;n*=0x7feb352du;n^=n>>15u;n*=0x846ca68bu;n^=n>>16u;
    return n&0xffffffu;
}
float sheetNoise(float3 p){
    int3 b=int3(floor(p));float3 f=p-float3(b);f=f*f*(3.0f-2.0f*f);
    float a=mix(mix(float(sheetHash(b)),float(sheetHash(b+int3(1,0,0))),f.x),
                mix(float(sheetHash(b+int3(0,1,0))),float(sheetHash(b+int3(1,1,0))),f.x),f.y);
    float c=mix(mix(float(sheetHash(b+int3(0,0,1))),float(sheetHash(b+int3(1,0,1))),f.x),
                mix(float(sheetHash(b+int3(0,1,1))),float(sheetHash(b+int3(1,1,1))),f.x),f.y);
    return mix(a,c,f.z)*(1.0f/16777215.0f);
}
float sheetBand(float3 n,float time,float seed,float taper,float4 s,float rise,float twist,float detail,float vortex){
    float h=0.5f*(n.y+1.0f),w=1.0f-taper*h;
    float t=time*rise,adv=h*3.4f-t*0.75f;
    float angle=s.x+twist*h*h*(0.8f+0.2f*sin(time*0.9f+seed));
    if(vortex>0.0f&&detail>0.0f){
        float radial=n.x*n.x+n.z*n.z;
        float roll=2.0f*sheetNoise(float3(radial*1.7f+seed,adv*1.6f,t*0.23f))-1.0f;
        angle+=detailFade(detail,0.0f)*vortex*1.65f*smooth01(h*2.5f)*roll;
    }
    float cs=cos(angle),sn=sin(angle);
    float u=cs*n.x+sn*n.z,v=-sn*n.x+cs*n.z;
    float q=(u-0.24f*h*(2.0f*sheetNoise(float3(seed,adv,0))-1.0f))/w;
    if(abs(q)>=1.0f)return 0.0f;
    float fold=s.z*(0.35f+0.65f*h)*(2.0f*sheetNoise(float3(q*1.6f+seed,adv,0.31f*t))-1.0f);
    if(detail>0.0f)fold+=detailFade(detail,0.0f)*s.z*0.55f*h*(2.0f*sheetNoise(float3(q*3.7f+seed,adv*2.7f,0.45f*t))-1.0f);
    if(detail>1.0f)fold+=detailFade(detail,1.0f)*s.z*0.22f*h*(2.0f*sheetNoise(float3(q*8.1f+seed,adv*5.2f,0.57f*t))-1.0f);
    if(detail>2.0f)fold+=detailFade(detail,2.0f)*s.z*0.09f*h*(2.0f*sheetNoise(float3(q*17.0f+seed,adv*11.0f,0.7f*t))-1.0f);
    float tear=detailFade(detail,0.0f)*s.w*smooth01((h-0.16f)*1.5f),coverage=1.0f,thin=1.0f;
    if(tear>0.0f){
        float pattern=sheetNoise(float3(q*3.4f+seed,adv*3.2f,1.3f+t*0.3f));
        float fine=detail>1.0f?mix(0.5f,sheetNoise(float3(q*8.2f+seed,adv*6.4f,2.1f+t*0.5f)),detailFade(detail,1.0f)):0.5f;
        float cut=smooth01((0.75f*pattern+0.25f*fine-0.43f)*5.0f);
        coverage=max(0.0f,1.0f-tear*1.65f*cut);thin=1.0f-0.65f*tear*cut;
    }
    if(vortex>0.0f&&detail>0.0f){
        float grain=sheetNoise(float3(q*4.3f+seed,adv*4.1f,t*0.37f));
        thin*=1.0f-detailFade(detail,0.0f)*vortex*0.58f*smooth01((grain-0.15f)*1.5f);
    }
    float band=abs(v-fold)/(s.y*(1.0f-0.5f*h)*thin);
    if(band>=1.0f)return 0.0f;
    return smooth01(1.0f-band)*smooth01((1.0f-abs(q))*4.0f)*smooth01(h*12.0f)*smooth01((1.0f-h)*5.0f)*coverage;
}
float branchSupport(float3 n,float time,float seed,float taper,float4 s,float rise,float twist,float detail,float vortex){
    if(abs(n.y)>=1.0f)return 0.0f;
    float h=0.5f*(n.y+1.0f),adv=h*3.4f-time*rise*0.75f;
    float split=smooth01((h-0.28f)*2.1f);
    float stretch=0.83f+0.17f*sheetNoise(float3(seed+41.0f,time*rise*0.4f,5));
    float yy=2.0f*h/stretch-1.0f;
    if(abs(yy)>=1.0f)return 0.0f;
    float off=0.48f*split*(0.65f+0.35f*sheetNoise(float3(seed+13.0f,adv,7)));
    float sn=sin(s.x),cs=cos(s.x);
    float primary=sheetBand(float3(n.x+sn*off,yy,n.z-cs*off),time,seed,taper,s,rise,twist,detail,vortex);
    if(split<=0.0f||detail==0.0f)return primary;
    float secondary=sheetBand(float3(n.x-sn*off,yy,n.z+cs*off),time,seed,taper,s,rise,twist,detail,vortex);
    float tear=smooth01((h-0.48f)*3.0f);
    float neck=smooth01(1.0f-abs(h-0.64f)*11.0f);
    float pulse=smooth01((sheetNoise(float3(seed+71.0f,adv*1.5f,3))-0.45f)*3.0f);
    float gate=1.0f-s.w*pulse*max(neck,0.55f*tear);
    return max(primary,secondary*split*gate*detailFade(detail,0.0f));
}
float billowSupport(float3 p,float time,float seed,float warp,float detail){
    float base=max(0.0f,1.0f-dot(p,p));
    if(base<=0.0f||warp<=0.0f||detail==0.0f)return base;
    float t=time*0.85f;
    float3 q=p*2.7f+float3(seed,-t,0);
    float3 d=p+warp*0.25f*(2.0f*float3(sheetNoise(q),sheetNoise(q+float3(17,5,13)),sheetNoise(q+float3(7,19,3)))-float3(1));
    float n=sheetNoise(d*3.5f+float3(seed,-t,0));
    if(detail>1.0f)n=mix(n,sheetNoise(d*7.9f+float3(seed,-t*2.0f,0)),0.3f*detailFade(detail,1.0f));
    if(detail>2.0f)n=mix(n,sheetNoise(d*17.1f+float3(seed,-t*4.0f,0)),0.15f*detailFade(detail,2.0f));
    float carved=smooth01((base-warp*0.8f*(1.0f-n))*3.0f);
    return mix(base,base*((1.0f-warp)+warp*carved),detailFade(detail,0.0f));
}
float plumeSupport(float3 p,float time,float seed,float taper,float bend,float warp,float rise,float detail,float roll,float edge){
    if(abs(p.y)>=1.0f)return 0.0f;
    float h=0.5f*(p.y+1.0f),adv=h*4.5f-time*rise;
    float width=1.0f-taper*(1.0f-h)*(1.0f-h);
    float dx=p.x-bend*h*h*(2.0f*sheetNoise(float3(seed,adv*0.52f,1))-1.0f);
    float dz=p.z-bend*h*h*(2.0f*sheetNoise(float3(seed+19.0f,adv*0.52f,4))-1.0f);
    if(edge>0.0f&&detail>0.0f){
        float radial=sqrt(dx*dx+dz*dz);
        float ax=dx/max(radial,1e-5f),az=dz/max(radial,1e-5f);
        float angle=roll*(0.4f+0.6f*h)*sin(adv*0.65f+seed);
        float cs=cos(angle),sn=sin(angle);
        float u=cs*ax+sn*az,v=-sn*ax+cs*az;
        float lobe=2.0f*sheetNoise(float3(u*1.7f+seed,adv*1.45f,v*1.7f))-1.0f;
        if(detail>1.0f)lobe=mix(lobe,2.0f*sheetNoise(float3(u*4.3f+seed,adv*3.1f,v*4.3f))-1.0f,0.28f*detailFade(detail,1.0f));
        if(detail>2.0f)lobe=mix(lobe,2.0f*sheetNoise(float3(u*9.1f+seed,adv*6.3f,v*9.1f))-1.0f,0.14f*detailFade(detail,2.0f));
        width*=1.0f+detailFade(detail,0.0f)*edge*0.65f*smooth01(h*4.0f)*smooth01(radial/(width*0.35f))*lobe;
    }
    float rr=(dx*dx+dz*dz)/(width*width);
    if(rr>=1.0f)return 0.0f;
    float base=(1.0f-rr)*smooth01(h*12.0f)*smooth01((1.0f-h)*3.2f);
    if(warp<=0.0f||detail==0.0f)return base;
    float nx=dx/width,nz=dz/width,flow=adv,lobes=1.0f;
    if(roll!=0.0f){
        float angle=roll*(0.25f+0.75f*h)*(1.0f-0.65f*rr)*
            (2.0f*sheetNoise(float3(seed+37.0f,adv*0.72f,7))-1.0f);
        float cs=cos(angle),sn=sin(angle);
        float rx=cs*nx+sn*nz,rz=-sn*nx+cs*nz;
        nx=rx;nz=rz;
        flow+=0.65f*roll*rr*(2.0f*sheetNoise(float3(seed+9.0f,adv*0.8f,3))-1.0f);
        float coarse=sheetNoise(float3(nx*1.35f+seed,flow*0.8f,nz*1.35f));
        float strength=min(1.0f,abs(roll));
        lobes=1.0f-strength*0.75f*(1.0f-smooth01((coarse-0.18f)*1.8f));
    }
    float n=sheetNoise(float3(nx*2.8f+seed,flow,nz*2.8f));
    if(detail>1.0f)n=mix(n,sheetNoise(float3(nx*6.2f+seed,flow*2.1f,nz*6.2f)),0.35f*detailFade(detail,1.0f));
    if(detail>2.0f)n=mix(n,sheetNoise(float3(nx*13.4f+seed,flow*4.6f,nz*13.4f)),0.2f*detailFade(detail,2.0f));
    float carve=smooth01((base-warp*0.72f*(1.0f-n))*3.2f);
    return mix(base,base*((1.0f-warp*0.88f)+warp*0.88f*carve)*(0.72f+0.28f*n)*lobes,detailFade(detail,0.0f));
}
float isoFrontSupport(float3 p,float time,float seed,float taper,float bend,float warp,float4 s,float rise,float detail,float network){
    if(abs(p.y)>=1.0f)return 0.0f;
    float h=0.5f*(p.y+1.0f),adv=h*4.6f-time*rise;
    float width=1.0f-0.85f*taper*h;
    float dx=(p.x-bend*h*h*(2.0f*sheetNoise(float3(seed+7.0f,adv*0.45f,3))-1.0f))/width;
    float dz=(p.z-bend*h*h*(2.0f*sheetNoise(float3(seed+23.0f,adv*0.45f,9))-1.0f))/width;
    float rr=dx*dx+dz*dz;
    if(rr>=1.0f)return 0.0f;
    float n=sheetNoise(float3(dx*2.2f+seed,adv,dz*2.2f));
    if(detail>0.0f)n=mix(n,sheetNoise(float3(dx*4.7f+seed,adv*2.2f,dz*4.7f)),0.32f*detailFade(detail,0.0f));
    if(detail>1.0f)n=mix(n,sheetNoise(float3(dx*9.3f+seed,adv*4.3f,dz*9.3f)),0.18f*detailFade(detail,1.0f));
    if(detail>2.0f)n=mix(n,sheetNoise(float3(dx*19.1f+seed,adv*8.7f,dz*19.1f)),0.10f*detailFade(detail,2.0f));
    float field=1.0f-rr+warp*2.15f*(n-0.5f);
    if(network>0.0f&&detail>0.0f){
        float k=sheetNoise(float3(dx*3.1f+seed+27.0f,adv*1.35f+11.0f,dz*3.1f-7.0f));
        float ridge=1.0f-2.0f*abs(k-0.5f);
        float blend=detailFade(detail,0.0f)*network*smooth01(h*4.0f);
        field=mix(field,0.27f*(1.0f-rr)+1.2f*(n-0.5f)+0.72f*(ridge-0.5f),blend);
    }
    float level=0.48f+0.12f*s.z*sin(adv*0.8f+seed);
    float thickness=s.y*(1.0f-0.45f*h);
    float band=smooth01(1.0f-abs(field-level)/thickness);
    float cut=detailFade(detail,0.0f)*s.w*smooth01((h-0.25f)*1.6f);
    float coverage=1.0f-cut*smooth01((0.60f-n)*4.0f);
    if(network>0.0f&&detail>0.0f){
        float cavity=sheetNoise(float3(dx*4.2f+seed+51.0f,adv*2.6f,dz*4.2f+19.0f));
        coverage*=1.0f-detailFade(detail,0.0f)*network*smooth01(h*3.0f)*smooth01((0.34f-cavity)*5.0f);
    }
    return band*smooth01((1.0f-rr)*5.0f)*smooth01(h*12.0f)*smooth01((1.0f-h)*5.0f)*coverage;
}
float3 thermalTint(float k){
    if(k<=1000.0f)return mix(float3(0.12f,0.001f,0),float3(1,0.035f,0.002f),clamp((k-650.0f)/350.0f,0.0f,1.0f));
    if(k<=1600.0f)return mix(float3(1,0.035f,0.002f),float3(1,0.29f,0.025f),(k-1000.0f)/600.0f);
    if(k<=2400.0f)return mix(float3(1,0.29f,0.025f),float3(1,0.75f,0.36f),(k-1600.0f)/800.0f);
    return mix(float3(1,0.75f,0.36f),float3(1),clamp((k-2400.0f)/1600.0f,0.0f,1.0f));
}
)VOL"
    // Split for the MSVC single-literal limit; adjacent pieces concatenate to the same bytes.
    R"VOL(float maskWeight(float3 p,uint bits,uint count,uint maskOffset FIELD_ARG){
    float weight=1.0f;
    for(uint i=0u;i<count&&bits!=0u;++i,bits>>=1u){
        if((bits&1u)==0u)continue;
        float4 c=MASK_DATA[maskOffset+i*3u],r=MASK_DATA[maskOffset+i*3u+1u],a=MASK_DATA[maskOffset+i*3u+2u];
        float3 n=(p-c.xyz)/r.xyz;
        float distance=c.w>0.5f?max(max(abs(n.x),abs(n.y)),abs(n.z)):length(n);
        float coverage=r.w>0.0f?smooth01((1.0f-distance)/r.w):(distance<1.0f?1.0f:0.0f);
        if(a.y>0.5f)coverage=1.0f-coverage;
        weight*=1.0f-a.x*(1.0f-coverage);
        if(weight<=0.0f)break;
    }
    return weight;
}
float transportNoise(float3 p){
    return sheetNoise(clamp(p,float3(-1e8f),float3(1e8f)));
}
float3 transportPoint(float3 p,float time,float4 flow,float detail){
    if(flow.x<=0.0f||detail==0.0f)return p;
    float y=p.y*flow.y-time*flow.z,x=p.x*flow.y,z=p.z*flow.y;
    float fade=smooth01(max(0.0f,p.y)*flow.y);
    float dx=2.0f*transportNoise(float3(x*0.35f+11.0f,y,z*0.35f+3.0f))-1.0f;
    float dz=2.0f*transportNoise(float3(x*0.35f+31.0f,y+7.0f,z*0.35f+17.0f))-1.0f;
    return p-float3(detailFade(detail,0.0f)*flow.x*fade*dx,0.0f,detailFade(detail,0.0f)*flow.x*fade*dz);
}
float burnFraction(float3 p,float time,float4 flow,float4 reaction,float detail){
    if(flow.w<=0.0f)return 1.0f;
    float shift=0.0f;
    if(detail>0.0f)shift=(transportNoise(float3(p.x*flow.y+9.0f,p.y*flow.y-time*flow.z,p.z*flow.y+27.0f))-0.5f)*reaction.y*detailFade(detail,0.0f);
    return 1.0f-smooth01((p.y-reaction.x+shift)/reaction.y+0.5f);
}
// Spatial lookup uses the exact post-transport point used by the part test.
uint2 spatialCandidates(float3 p,uint count,uint partOffset FIELD_ARG){
    uint base=partOffset+PART_BASE+count*8u;
    float3 lo=PART_DATA[base].xyz,span=PART_DATA[base+1u].xyz;
    float3 q=(p-lo)/span;
    // Scalar comparisons also reject NaN; never turn uncertain input into empty.
    if(!(q.x>=0.0f&&q.x<=1.0f&&q.y>=0.0f&&q.y<=1.0f&&q.z>=0.0f&&q.z<=1.0f))return uint2(0xffffffffu);
    uint x=uint(clamp(floor(q.x*4.0f),0.0f,3.0f));
    uint y=uint(clamp(floor(q.y*4.0f),0.0f,3.0f));
    uint z=uint(clamp(floor(q.z*4.0f),0.0f,3.0f));
    uint4 bits=uint4(PART_DATA[base+2u+x+4u*y+16u*z]);
    return uint2(bits.x|(bits.y<<16u),bits.z|(bits.w<<16u));
}
// Portable lowest-set-bit index, only called on nonzero words.
uint firstSpatialBit(uint word){
    uint n=0u;
    if((word&65535u)==0u){n+=16u;word>>=16u;}
    if((word&255u)==0u){n+=8u;word>>=8u;}
    if((word&15u)==0u){n+=4u;word>>=4u;}
    if((word&3u)==0u){n+=2u;word>>=2u;}
    if((word&1u)==0u)++n;
    return n;
}
// x = density, yzw = authored scene-linear emissive source.
MediumField functionalTierAt(float3 p,float3 maskPos,float detail,uint partOffset,uint maskOffset FIELD_ARG){
    float4 header=PART_DATA[partOffset];uint count=uint(header.x),mc=uint(header.y);
    float time=header.w,global=maskWeight(maskPos,uint(header.z)&65535u,mc,maskOffset FIELD_PASS);
    MediumField result;result.optical=float4(0.0f);result.scatter=0.0f;
    if(global<=0.0f||count==0u)return result;
    float4 frame=PART_DATA[partOffset+TRANSPORT_BASE],flow=PART_DATA[partOffset+TRANSPORT_BASE+1u],reaction=PART_DATA[partOffset+TRANSPORT_BASE+2u];
    float burn=1.0f,cooling=0.0f;
    if(flow.x>0.0f||flow.w>0.0f){
        float3 local=(p-frame.xyz)/frame.w;
        local=transportPoint(local,time,flow,detail);
        if(flow.x>0.0f&&detail>0.0f)p=frame.xyz+local*frame.w;
        burn=burnFraction(local,time,flow,reaction,detail);
        cooling=1.0f-burn;
    }
    bool indexed=(uint(header.z)&131072u)!=0u;
    uint2 candidates=uint2(0u);
    if(indexed)candidates=spatialCandidates(p,count,partOffset FIELD_PASS);
    uint cursor=0u;
    // Increasing bit order preserves the existing accumulation order.
    while(cursor<count){
        uint i=cursor;
        if(indexed){
            if(candidates.x!=0u){i=firstSpatialBit(candidates.x);candidates.x&=candidates.x-1u;}
            else if(candidates.y!=0u){i=32u+firstSpatialBit(candidates.y);candidates.y&=candidates.y-1u;}
            else break;
            if(i>=count)break;
        }
        cursor=i+1u;
        uint b=partOffset+PART_BASE+i*8u;
        float4 c=PART_DATA[b],r=PART_DATA[b+1u],flags=PART_DATA[b+7u];
        uint partFlags=uint(flags.x);
        uint minTier=partFlags>>16u;
        float activation=minTier==0u?1.0f:detailFade(detail,float(minTier)-1.0f);
        if(activation<=0.0f)continue;
        float3 n=(p-c.xyz)/r.xyz;
        if(abs(n.y)>=1.0f||abs(n.x)>=flags.y||abs(n.z)>=flags.z)continue;
        float4 o=PART_DATA[b+2u],e=PART_DATA[b+3u],m=PART_DATA[b+4u];
        float4 s=PART_DATA[b+5u],v=PART_DATA[b+6u];
        float h=0.5f*(n.y+1.0f),seed=v.w,support=0.0f;
        if(c.w>4.5f)support=isoFrontSupport(n,time,seed,m.x,m.y,m.z,s,v.x,detail,s.x);
        else if(c.w>3.5f)support=branchSupport(n,time,seed,m.x,s,v.x,m.y,detail,m.z);
        else if(c.w>2.5f)support=plumeSupport(n,time,seed,m.x,m.y,m.z,v.x,detail,s.x,s.z);
        else if(c.w>1.5f)support=sheetBand(n,time,seed,m.x,s,v.x,m.y,detail,m.z);
        else if(c.w>0.5f){
            float phase=seed+h*5.2f-time*4.2f;
            n.x-=m.y*h*sin(phase);n.z-=m.y*h*cos(phase*0.83f);
            if(m.z>0.0f&&detail>0.0f){
                float3 wp=float3(n.x*1.7f+seed,n.y*3.1f-time*2.7f,n.z*1.7f);
                n.x-=detailFade(detail,0.0f)*m.z*h*(2.0f*volumeNoise(wp)-1.0f);
                n.z-=detailFade(detail,0.0f)*m.z*h*(2.0f*volumeNoise(wp+float3(19,7,3))-1.0f);
            }
            float width=1.0f-m.x*h;
            support=max(0.0f,1.0f-(n.x*n.x+n.z*n.z)/(width*width))*clamp(4.0f*h,0.0f,1.0f)*clamp(6.0f*(1.0f-h),0.0f,1.0f);
        }else support=billowSupport(n,time,seed,m.z,detail);
        if(support<=0.0f)continue;
        float weight=pow(support,m.w)*r.w*global*activation;
        if(v.y>0.0f&&detail>0.0f){
            float3 np=n*v.z+float3(seed,seed*0.73f-time*2.7f,seed*0.31f);
            float noise=volumeNoise(np);
            if(detail>1.0f)noise=mix(noise,volumeNoise(np*2.1f),0.3f*detailFade(detail,1.0f));
            if(detail>2.0f)noise=mix(noise,volumeNoise(np*4.3f),0.15f*detailFade(detail,2.0f));
            weight*=max(0.0f,1.0f-detailFade(detail,0.0f)*v.y*(1.0f-support)*clamp((0.55f-noise)*2.0f,0.0f,1.0f));
        }
        weight*=maskWeight(maskPos,partFlags&65535u,mc,maskOffset FIELD_PASS);
        float heat=max(0.0f,1.0f-e.w*h)*(1.0f-flags.w*(1.0f-smooth01(support)));
        float3 emission=e.xyz;
        if(o.z>0.0f){
            float root=1.0f-o.y*(1.0f-smooth01(h*3.5f));
            emission+=thermalTint(650.0f+(o.z-650.0f)*heat)*(o.w*heat*heat*root*(1.0f-flow.w*cooling));
        }
        bool hot=o.z>0.0f&&o.w>0.0f;
        bool dark=!hot&&e.x==0.0f&&e.y==0.0f&&e.z==0.0f;
        float baseDensity=o.x*(dark?1.0f-flow.w*burn:1.0f);
        float generated=hot?reaction.z*flow.w*cooling:0.0f;
        float soot=generated+(dark?baseDensity:0.0f);
        float density=baseDensity+generated;
        result.optical+=float4(density,emission)*weight;
        result.scatter+=(density-reaction.w*soot)*weight;
    }
    return result;
}
MediumField functionalAtOffset(float3 p,float3 maskPos,uint partOffset,uint maskOffset FIELD_ARG){
    float level=clamp(PART_DATA[partOffset+1u].x,0.0f,3.0f);
    if((uint(PART_DATA[partOffset].z)&65536u)!=0u)return functionalTierAt(p,maskPos,level,partOffset,maskOffset FIELD_PASS);
    uint lower=uint(level);float blend=level-float(lower);
    MediumField a=functionalTierAt(p,maskPos,float(lower),partOffset,maskOffset FIELD_PASS);
    if(blend<=0.0f)return a;
    MediumField b=functionalTierAt(p,maskPos,float(lower+1u),partOffset,maskOffset FIELD_PASS);
    MediumField result;result.optical=mix(a.optical,b.optical,blend);
    result.scatter=mix(a.scatter,b.scatter,blend);
    return result;
}
// A batch sums local coefficients BEFORE integration. No image compositing.
#ifdef BATCH_VOLUME
MediumField functionalBatchMasked(float3 p,float3 maskPos,uint candidates FIELD_ARG){
    MediumField result;result.optical=float4(0.0f);result.scatter=0.0f;
    for(uint i=0u;i<uint(PART_DATA[0].x);++i){
        if((candidates&(1u<<i))==0u)continue;
        uint row=2u+3u*i;
        float4 lo=PART_DATA[row],hi=PART_DATA[row+1u];
        if(p.x<lo.x||p.y<lo.y||p.z<lo.z||p.x>hi.x||p.y>hi.y||p.z>hi.z)continue;
        MediumField v=functionalAtOffset(p,maskPos,uint(lo.w),uint(hi.w) FIELD_PASS);
        result.optical+=v.optical;result.scatter+=v.scatter;
    }
    return result;
}
#endif
MediumField functionalAt(float3 p,float3 maskPos FIELD_ARG){
#ifdef BATCH_VOLUME
    // Shadow and receiver rays never inherit the primary camera tile mask.
    return functionalBatchMasked(p,maskPos,255u FIELD_PASS);
#else
    return functionalAtOffset(p,maskPos,0u,0u FIELD_PASS);
#endif
}
)VOL";
#endif
}
