// FUR undercoat compute twin. One vec4 per texel, max absolute error 0.002
// per component vs furTexel. This kernel is for baking only.
#pragma once
#include "Fur.h"
#include "engine/spatial/GpuComputeKernel.h"

namespace aiverse::modeling {
class GpuFur {
    spatial::GpuKernelSet kernels_;
    static std::string source(bool metal) {
        return spatial::gpuKernelSource(metal, {{"vec4", "texels", false}},
            "uvec4 tile; vec4 style; vec4 depthParams;", R"S(
uint furHash(uint x) {
    x^=x>>16u; x*=0x7feb352du; x^=x>>15u; x*=0x846ca68bu; x^=x>>16u;
    return x;
}
float furValue(int i,int j,uint cols,uint rows,uint seed) {
    uint key=(uint(j+int(rows))%rows)*cols+uint(i+int(cols))%cols;
    return float(furHash(key^seed)>>8u)/8388608.0-1.0;
}
float furNoise(float x,float y,uint cols,uint rows,uint seed) {
    x*=float(cols);
    y*=float(rows);
    int a=int(floor(x)), b=int(floor(y));
    x-=float(a);
    y-=float(b);
    x*=x*(3.0-2.0*x);
    y*=y*(3.0-2.0*y);
    return (1.0-y)*((1.0-x)*furValue(a,b,cols,rows,seed)+x*furValue(a+1,b,cols,rows,seed))+
                 y*((1.0-x)*furValue(a,b+1,cols,rows,seed)+x*furValue(a+1,b+1,cols,rows,seed));
}
float furHorizon(float x,float y,float dx,float dy,float height,uint seed) {
    float a=furNoise(x+dx,y+dy,22u,6u,seed)-height;
    float b=furNoise(x+3.0*dx,y+3.0*dy,22u,6u,seed)-height;
    float slope=max(0.0,max(3.6*a,1.2*b));
    return slope*slope/(1.0+slope*slope);
}
)S", R"S(
    uint size=p.tile.x, cols=p.tile.y, rows=p.tile.z;
    if(i>=size*size) return;
    vec4 avg=vec4(0.0);
    for(uint k=0u;k<4u;++k) {
        float x=(float(i%size)+0.25+0.5*float(k&1u))/float(size)*float(cols);
        float y=(float(i/size)+0.25+0.5*float(k>>1u))/float(size)*float(rows);
        float hidden=0.0, bendX=0.0, bendY=0.0;
        float shade=1.0, grouping=0.0, fine=0.0;
        if(p.style.w>0.0) {
            float u=x/float(cols), v=y/float(rows);
            float drift=furNoise(u,v,5u,4u,p.tile.w+7u)+0.28*furNoise(u,v,14u,9u,p.tile.w+12u);
            float bend=(p.style.w==3.0 ? 0.058 : 0.024)*drift;
            float s=u+bend;
            float grouped=furNoise(s,v,22u,6u,p.tile.w+23u);
            float strength=p.depthParams.x*p.style.x;
            if(strength>0.0) {
                float west=furHorizon(s,v,-0.014,0.0,grouped,p.tile.w+23u);
                float east=furHorizon(s,v,0.014,0.0,grouped,p.tile.w+23u);
                float south=furHorizon(s,v,0.0,-0.038,grouped,p.tile.w+23u);
                float north=furHorizon(s,v,0.0,0.038,grouped,p.tile.w+23u);
                hidden=strength*(0.34*(west+east)+0.16*(south+north));
                bendX=strength*(west-east);
                bendY=0.55*strength*(south-north);
            }
            float strands=furNoise(s+0.005*grouped,v,73u,11u,p.tile.w+47u);
            grouping=0.56*grouped+0.44*strands;
            fine=furNoise(s+0.004*strands,v,196u,19u,p.tile.w+92u);
            x=(s+0.0045*grouped)*float(cols);
            y+=0.55*strands;
            if(p.style.w==2.0) {
                float spot=furNoise(u+0.4*bend,v,7u,5u,p.tile.w+61u)+0.21*grouping+0.13*fine;
                shade=0.028+0.972*clamp(0.85-3.2*spot,0.0,1.0);
            }
        }
        int ix=int(floor(x)), iy=int(floor(y));
        float depth=0.0, pigment=0.0, slope=0.0, along=0.0;
        for(int j=iy-1;j<=iy+1;++j) {
            uint row=uint(j+2*int(rows))%rows;
            for(int a=ix-1;a<=ix+1;++a) {
                uint col=uint(a+2*int(cols))%cols;
                for(uint lane=0u;lane<3u;++lane) {
                    uint h=furHash(p.tile.w^((row*cols+col)*3u+lane));
                    float alongHair=p.style.w>0.0 ? 0.9+0.54*float(h>>24u)/255.0 : 1.25+0.5*float(h>>24u)/255.0;
                    float v=(y-float(j)-0.1-0.8*float(h&255u)/255.0)*alongHair;
                    if(abs(v)>=1.0) continue;
                    float lean=p.style.y*0.45+(float((h>>16u)&255u)/255.0-0.5)*(p.style.w>0.0 ? 1.34 : 0.52);
                    float curve=p.style.w>0.0 ? 0.24*float(int(lane)-1)*(1.0-v*v) : 0.0;
                    float u=x-float(a)-0.1-0.8*float((h>>8u)&255u)/255.0-lean*v-curve;
                    float width=p.style.w>0.0 ? (0.13+0.13*p.style.x)*(1.0-v*v) : (0.16+0.14*p.style.x)*(1.0-v*v);
                    if(abs(u)>=width) continue;
                    float r=u/width;
                    float w=(1.0-r*r)*(1.0-v*v)*p.style.x*3.0;
                    float tint=0.75+0.22*v+p.style.z*(float(h>>24u)/255.0-0.5)*0.5;
                    float luster=float((h>>3u)&255u)/255.0;
                    depth+=w;
                    pigment+=w*(p.style.w>0.0 ? (0.38+0.24*v+p.style.z*(luster*luster-0.33)) : clamp(tint,0.2,1.0));
                    slope+=w*r;
                    along+=w*(v*0.25-r*lean);
                }
            }
        }
        float coverage=1.0-exp(-depth);
        float factor=coverage/max(depth,0.000001);
        float tone=0.32*(1.0-coverage)+pigment*factor;
        if(p.style.w>0.0) {
            float value=0.075*(1.0-coverage)+pigment*factor;
            float shadow=0.66+p.style.z*(0.5*grouping+0.25*fine);
            tone=shade*(0.038+1.82*max(0.02,value)*shadow*shadow);
        }
        tone=clamp(tone,0.0,1.0);
        avg+=0.25*vec4(tone*(1.0-hidden),coverage,slope*factor+bendX,along*factor+bendY);
    }
    texels[i]=avg;
)S");
    }
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 1); }
    bool initialize(gfx::Device& d) {
        return supported(d) && kernels_.initialize(d, {{source(true), source(false), 1}}, "FUR undercoat");
    }
    bool bake(gfx::Device& d, gfx::BufferHandle output, const FurTile& tile) {
        if (!kernels_.ready(d) || !d.frameSerial() || !validFurTile(tile)) return false;
        const uint32_t count = tile.size * tile.size;
        return spatial::gpu_query_detail::bufferFits(d, output, count * sizeof(FurSample)) &&
               kernels_.encode(d, 0, {output}, &tile, sizeof tile, count);
    }
    void shutdown(gfx::Device& d) { kernels_.shutdown(d); }
};
} // namespace aiverse::modeling
