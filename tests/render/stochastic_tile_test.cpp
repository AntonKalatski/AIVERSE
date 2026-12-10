// Deterministic tile-period measurement for repeating ground PBR maps.
// A periodic gravel map is sampled on a metric ground grid at three pixel
// footprints (near / mid / far) by: the plain repeat, the legacy TerraWeave
// 4-tile detile (CPU replica of terrainControlSampleMaterial) and the shared
// stochastic lattice (StochasticTileSampling.h). The one-tile-lag correlation
// of albedo luminance and of the normal X response must vanish for the new
// kernel while contrast stays that of a single sample. Shader wiring checks
// confirm every consumer uses the same kernel text.
#include "engine/render/StochasticTileSampling.h"
#include "engine/render/GeometryClipmapVirtualShaders.h"
#include "engine/view/game/GameTerrainShaders.h"
#include "tests/render/TilePeriodMetric.h"
#include <cstdio>
#include <string>

using namespace aiverse;
namespace {
int failures=0;
void check(bool ok,const char* what){std::printf("%s: %s\n",ok?"OK":"FAILED",what);if(!ok)++failures;}

struct Mips {
    const std::vector<test::Rgba8Image>& levels;
    std::array<double,4> bilinear(size_t level,double u,double v)const {
        const auto& m=levels[std::min(level,levels.size()-1)];
        const double x=u*m.width-.5,y=v*m.height-.5;
        const double fx0=std::floor(x),fy0=std::floor(y),fx=x-fx0,fy=y-fy0;
        const auto wrap=[](long long a,int n){return int(((a%n)+n)%n);};
        std::array<double,4> out{};
        for(int k=0;k<4;++k){
            const int px=wrap((long long)fx0+(k&1),m.width),py=wrap((long long)fy0+(k>>1),m.height);
            const double w=((k&1)?fx:1-fx)*((k>>1)?fy:1-fy);
            for(int c=0;c<4;++c)out[c]+=w*m.pixels[(size_t(py)*m.width+px)*4+c]/255.0;
        }
        return out;
    }
    std::array<double,4> trilinear(double u,double v,double footprint)const {
        const double lod=std::log2(std::max(footprint*levels[0].width,1.0));
        const size_t l0=size_t(lod);const double f=lod-double(l0);
        const auto a=bilinear(l0,u,v),b=bilinear(l0+1,u,v);
        std::array<double,4> out{};for(int c=0;c<4;++c)out[c]=a[c]*(1-f)+b[c]*f;return out;
    }
    std::array<double,4> mean()const {return bilinear(levels.size()-1,.5,.5);}
};
enum class Mode{Plain,Legacy,Stochastic};
// Returns {albedo luminance, tangent normal X} for one ground point.
std::array<double,2> shade(const Mips& albedo,const Mips& normal,Mode mode,double u,double v,double footprint) {
    std::array<double,4> a{},n{};
    const auto nxy=[](std::array<double,4> s,uint32_t inverseTurn){
        const auto r=render::stochasticTileTurn(2*s[0]-1,2*s[1]-1,inverseTurn);return std::array<double,2>{r[0],r[1]};};
    double nx=0;
    if(mode==Mode::Plain){a=albedo.trilinear(u,v,footprint);nx=2*normal.trilinear(u,v,footprint)[0]-1;}
    else if(mode==Mode::Legacy){
        // Replica of terrainControlSampleMaterial (TerrainControlSamplingShaders.h), slot 0.
        const double px=std::floor(u/4),py=std::floor(v/4),phx=u-px*4,phy=v-py*4;
        const auto smooth=[](double e){return e*e*(3-2*e);};
        const double fx=smooth(phx/4),fy=smooth(phy/4);
        for(int i=0;i<4;++i){
            const int cx=i&1,cy=i>>1;
            const double w=(cx?fx:1-fx)*(cy?fy:1-fy);
            const uint32_t h=render::stochasticTileHash(int32_t(px)+cx,int32_t(py)+cy,0),turn=h&3u;
            auto p=render::stochasticTileTurn(phx-cx*4,phy-cy*4,turn);
            p[0]+=((h>>8)&255u)/256.0;p[1]+=((h>>16)&255u)/256.0;
            const auto s=albedo.trilinear(p[0],p[1],footprint);
            for(int c=0;c<4;++c)a[c]+=w*s[c];
            nx+=w*nxy(normal.trilinear(p[0],p[1],footprint),(4u-turn)&3u)[0];
        }
    } else {
        const auto c=render::stochasticTileChart({0,0},u,v,footprint,0x5bd1e995u);
        for(int i=0;i<3;++i){
            const auto s=albedo.trilinear(c.uv[i][0],c.uv[i][1],footprint);
            for(int k=0;k<4;++k)a[k]+=c.weight[i]*s[k];
            nx+=c.weight[i]*nxy(normal.trilinear(c.uv[i][0],c.uv[i][1],footprint),(4u-c.turn[i])&3u)[0];
        }
        const auto m=albedo.mean();
        for(int k=0;k<4;++k)a[k]=std::clamp(m[k]+(a[k]-m[k])*c.gain,0.0,1.0);
        nx*=c.gain;
    }
    (void)n;
    return {.2126*a[0]+.7152*a[1]+.0722*a[2],nx};
}
struct Result{double lumaX,lumaZ,normalX,normalZ,deviation;};
Result measure(const Mips& albedo,const Mips& normal,Mode mode,int pixelsPerTile,int tiles=10) {
    const double footprint=1.0/pixelsPerTile;
    const int n=tiles*pixelsPerTile,lag=pixelsPerTile;
    std::vector<std::array<double,2>> g(size_t(n+lag)*(n+lag));
    for(int y=0;y<n+lag;++y)for(int x=0;x<n+lag;++x)
        g[size_t(y)*(n+lag)+x]=shade(albedo,normal,mode,.137+x*footprint,-3.71+y*footprint,footprint);
    test::PairStats lx,lz,nx,nz;
    for(int y=0;y<n;++y)for(int x=0;x<n;++x){
        const auto& p=g[size_t(y)*(n+lag)+x];
        const auto& px=g[size_t(y)*(n+lag)+x+lag];const auto& pz=g[size_t(y+lag)*(n+lag)+x];
        lx.add(p[0],px[0]);lz.add(p[0],pz[0]);nx.add(p[1],px[1]);nz.add(p[1],pz[1]);
    }
    return {lx.correlation(),lz.correlation(),nx.correlation(),nz.correlation(),lx.deviation()};
}
} // namespace

int main(){
    const auto gravel=test::makePeriodicGravel(128,7);
    const Mips albedo{gravel.albedo},normal{gravel.normal};
    std::printf("footprint(tile/px) mode        lumaX   lumaZ   normalX normalZ lumaStd\n");
    for(int ppt:{96,24,8}){
        Result r[3];const char* names[]={"plain","legacy4","stochastic"};
        for(int m=0;m<3;++m){
            r[m]=measure(albedo,normal,Mode(m),ppt);
            std::printf("1/%-16d %-11s %+.3f  %+.3f  %+.3f  %+.3f  %.4f\n",ppt,names[m],
                        r[m].lumaX,r[m].lumaZ,r[m].normalX,r[m].normalZ,r[m].deviation);
        }
        char label[160];
        std::snprintf(label,sizeof label,"1/%d: plain repeat answers at the tile period (>.95)",ppt);
        check(r[0].lumaX>.95&&r[0].lumaZ>.95,label);
        std::snprintf(label,sizeof label,"1/%d: legacy 4-tile detile keeps the tile period (>.7)",ppt);
        check(r[1].lumaX>.7&&r[1].lumaZ>.7,label);
        std::snprintf(label,sizeof label,"1/%d: stochastic lattice removes the tile-period response (|c|<.06)",ppt);
        check(std::abs(r[2].lumaX)<.06&&std::abs(r[2].lumaZ)<.06&&std::abs(r[2].normalX)<.06&&std::abs(r[2].normalZ)<.06,label);
        std::snprintf(label,sizeof label,"1/%d: stochastic contrast stays near a single sample",ppt);
        const double ratio=r[2].deviation/r[0].deviation;
        check(ppt>=24?(ratio>.9&&ratio<1.1):(ratio>.85&&ratio<1.45),label);
    }
    // Patch anchoring: a 4-tile integer anchor gives the same sites as global coordinates.
    bool anchored=true;
    for(int32_t px:{-70000,-3,0,5,123456})for(int32_t py:{-9,0,77777})for(double lu:{.01,1.7,3.99})for(double lv:{.3,2.2}){
        const auto a=render::stochasticTileChart(render::stochasticTilePatchOrigin(px,py),lu,lv,.01,3u);
        const auto b=render::stochasticTileChart({0,0},4.0*px+lu,4.0*py+lv,.01,3u);
        for(int i=0;i<3;++i){
            anchored=anchored&&a.turn[i]==b.turn[i]&&std::abs(a.weight[i]-b.weight[i])<1e-6;
            for(int k=0;k<2;++k){const double d=a.uv[i][k]-b.uv[i][k];anchored=anchored&&std::abs(d-std::round(d))<1e-6;}
        }
    }
    check(anchored,"patch-anchored lattice equals the global lattice (texture-period exact)");
    // No seams: shading is continuous across triangle edges.
    double jump=0,previous=shade(albedo,normal,Mode::Stochastic,0,.31,1.0/96)[0];
    for(int i=1;i<=30000;++i){
        const double v=shade(albedo,normal,Mode::Stochastic,i*1e-4,.31+i*.37e-4,1.0/96)[0];
        jump=std::max(jump,std::abs(v-previous));previous=v;
    }
    std::printf("max luminance step over 1e-4 tile: %.4f\n",jump);
    check(jump<.02,"stochastic blend is continuous (no lattice seams)");
    // Same arithmetic and wiring in every shader consumer.
    const std::string glsl=AIVERSE_STOCHASTIC_TILE_GLSL,msl=AIVERSE_STOCHASTIC_TILE_MSL;
    for(const char* token:{"1.75*uv.x-uv.y","2.0*uv.y","smoothstep(0.03125,0.125,footprint)","w*=w;","/1.75,0.5*float(site.y)",
                           "0x9e3779b9u","/32768.0","7*patchCell.x-4*patchCell.y"})
        check(glsl.find(token)!=std::string::npos&&msl.find(token)!=std::string::npos,token);
    check(render::kStochasticTileGainFadeStart==1.0/32.0&&render::kStochasticTileGainFadeEnd==1.0/8.0,"C++ gain fade matches shaders");
    using namespace render::shaders;
    for(bool transition:{false,true}){
        const auto d=geometryClipmapPbrShaderSource(transition),v=geometryClipmapVirtualShaderSource(transition),
                   f=geometryClipmapVirtualShaderSource(transition,true);
        check(d.fragment.find("c.noDetile,((u_flags.z>>slot)&1u)!=0u)")!=std::string::npos&&
              d.metal.find("c.noDetile,((u.flags.z>>slot)&1u)!=0u)")!=std::string::npos,"clipmap direct PBR reads the U2 stochastic mask");
        check(v.fragment.find("terrainVirtualMaterial(layers,anchor,uv,gx,gy,slot,c.noDetile,((u_flags.z>>slot)&1u)!=0u)")!=std::string::npos&&
              v.metal.find("slot,c.noDetile,((u.flags.z>>slot)&1u)!=0u)")!=std::string::npos,"clipmap virtual-texture PBR reads the mask");
        check(f.fragment.find("terrainStochasticVirtualTap(")!=std::string::npos&&f.metal.find("terrainStochasticVirtualTap(")!=std::string::npos,
              "virtual-texture feedback requests the stochastic colour/normal pages");
    }
    const std::string gameGl=game::shaders::kTerrainFS,gameMsl=game::shaders::kTerrainMSL;
    check(gameGl.find("terrainSplatAlbedo(tex5,0,")!=std::string::npos&&gameGl.find("terrainSplatNormal(tex12,3,")!=std::string::npos&&
          gameMsl.find("terrainSplatAlbedo(tex5,s5,0,u.pbr.z,")!=std::string::npos&&gameMsl.find("terrainSplatNormal(tex12,s12,3,u.pbr.z,")!=std::string::npos,
          "game terrain splat layers use the shared kernel (GLSL and MSL)");
    std::printf("%s (%d failed)\n",failures?"FAIL":"PASS",failures);
    return failures?1:0;
}
