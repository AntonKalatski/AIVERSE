#include "engine/render/TerrainControlAtlasPool.h"
#include "engine/render/TerrainControlMaterial.h"
#include "engine/render/TerrainControlSamplingShaders.h"
#include "engine/render/TerrainControlPbrBinding.h"
#include "engine/render/GeometryClipmapFarControlShaders.h"
#include <iostream>
#include <map>
#include <set>

using namespace aiverse::terrain;
using namespace aiverse::render;
using namespace aiverse::gfx;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F> void reject(F&& f,const char* why){
    try{f();}catch(const std::invalid_argument&){return;}catch(const std::out_of_range&){return;}
    throw std::runtime_error(why);
}
TerrainMaterialPalette palette(){
    TerrainMaterialPalette p;
    p[0]=TerrainMaterialSlot{"terrain-pbr/soil",100};
    p[17]=TerrainMaterialSlot{"terrain-pbr/rock",240};
    p[31]=TerrainMaterialSlot{"terrain-pbr/grass",80};
    return p;
}
uint32_t soil(){return packTerrainControl({0,0,0,0,3,false});}
uint32_t rock(){return packTerrainControl({0,17,200,7,5,true});}

void testCodec(){
    for(uint32_t a=0;a<32;++a)for(uint32_t b=0;b<32;++b)
        for(uint32_t w:{0u,1u,127u,128u,254u,255u})
            for(uint32_t r=0;r<16;++r)for(uint32_t s=0;s<8;++s)for(bool nd:{false,true}){
                TerrainControlFields f{uint8_t(a),uint8_t(b),uint8_t(w),uint8_t(r),uint8_t(s),nd};
                const auto word=packTerrainControl(f);
                require(unpackTerrainControl(word)==f&&terrainControlWord(terrainControlBytes(word))==word,
                        "32-bit round trip");
            }
    reject([]{(void)unpackTerrainControl(1u<<26);},"reserved bits");
    reject([]{(void)packTerrainControl({32,0,0,0,3,false});},"invalid slot");
}

void testMap(){
    TerrainControlMap map(100,palette(),soil());
    require(map.cellAt(-1,-101)==TerrainControlCell{-1,-2},"signed floor cell");
    const auto initial=map.stamp();
    std::array<TerrainControlEdit,2> edits{{{{-1,0},soil(),rock()},{{2,-3},soil(),rock()}}};
    auto changed=map.apply(edits,initial);
    require(changed.before==initial&&changed.after.revision==1&&changed.dirty&&
            changed.dirty->contains(-1,0)&&changed.dirty->contains(2,-3)&&map.overrideCount()==2,
            "transaction and dirty bounds");
    require(map.sampleCm(-1,0)==rock()&&map.sampleCm(0,0)==soil(),"sparse control sampling");
    const auto saved=map.snapshot();
    reject([&]{(void)map.apply(edits,initial);},"stale transaction");
    auto bad=edits;bad[0].before=rock();bad[0].after=soil();
    bad[1].before=rock();bad[1].after=packTerrainControl({0,9,10,0,3,false});
    reject([&]{(void)map.apply(bad,map.stamp());},"unresolved palette transaction");
    require(map.stamp()==changed.after&&map.snapshot().overrides==saved.overrides,"no partial mutation");
    auto dup=bad;dup[1]=dup[0];
    reject([&]{(void)map.apply(dup,map.stamp());},"duplicate cell");
    for(auto& e:edits)std::swap(e.before,e.after);
    auto undone=map.apply(edits,map.stamp());
    require(undone.after.revision==2&&map.overrideCount()==0,"undo removes default entries");
    const TerrainControlEdit noop{{0,0},soil(),soil()};
    require(map.apply(std::span<const TerrainControlEdit>(&noop,1),map.stamp()).edits.empty()&&
            map.stamp()==undone.after,"no-op revision");
    map.restore(saved);
    require(map.stamp().epoch==initial.epoch+1&&map.stamp().revision==1&&
            map.snapshot().overrides==saved.overrides,"restore epoch and exact snapshot");
    auto malformed=saved;malformed.overrides.push_back(saved.overrides.front());
    const auto before=map.stamp();
    reject([&]{map.restore(malformed);},"duplicate restore");
    require(map.stamp()==before&&map.snapshot().overrides==saved.overrides,"transactional restore");
}

struct Mirror {
    uint32_t n=8;
    std::vector<uint8_t> bytes=std::vector<uint8_t>(8*8*4);
    bool write(const TerrainControlUpload& r,std::span<const uint8_t> data){
        for(uint32_t z=0;z<r.height;++z)for(uint32_t x=0;x<r.width;++x)
            std::copy_n(data.data()+(size_t(z)*r.width+x)*4,4,
                        bytes.data()+(size_t(r.z+z)*n+r.x+x)*4);
        return true;
    }
    void verify(const TerrainControlMap& map,const TerrainControlWindow& w){
        for(uint32_t z=0;z<n;++z)for(uint32_t x=0;x<n;++x){
            TerrainControlCell cell{int32_t(w.origin.x+int32_t(x)),int32_t(w.origin.z+int32_t(z))};
            const size_t i=(size_t(terrainControlMod(cell.z,n))*n+terrainControlMod(cell.x,n))*4;
            std::array<uint8_t,4> encoded{};std::copy_n(bytes.data()+i,4,encoded.begin());
            require(terrainControlWord(encoded)==map.wordAt(cell),"GPU mirror cell");
        }
    }
};

void testBatches(){
    TerrainControlMap map(100,palette(),soil());
    const TerrainControlEdit e{{-3,-2},soil(),rock()};
    map.apply(std::span<const TerrainControlEdit>(&e,1),map.stamp());
    Mirror mirror;std::optional<TerrainControlWindow> publication;
    const auto sink=[&](const auto& r,auto bytes){return mirror.write(r,bytes);};
    auto p=planTerrainControlWindow(map,0,0,8);
    auto initial=prepareTerrainControlBatch(map,p,publication);
    require(initial&&initial->bytes.size()==256&&initial->regions.size()==1,"full atlas");
    require(publishTerrainControlBatch(map,*initial,publication,sink),"initial publication");
    mirror.verify(map,p);
    auto idle=prepareTerrainControlBatch(map,p,publication,0);
    require(idle&&idle->bytes.empty(),"stationary map no uploads");
    auto next=planTerrainControlWindow(map,100,0,8);
    require(!prepareTerrainControlBatch(map,next,publication,7),"strip budget");
    auto scroll=prepareTerrainControlBatch(map,next,publication,8);
    require(scroll&&scroll->bytes.size()==32,"one entering column");
    require(publishTerrainControlBatch(map,*scroll,publication,sink),"scroll publication");
    mirror.verify(map,next);
    const TerrainControlEdit paint{{-1,1},soil(),rock()};
    map.apply(std::span<const TerrainControlEdit>(&paint,1),map.stamp());
    next=planTerrainControlWindow(map,100,0,8);
    auto dirty=prepareTerrainControlBatch(map,next,publication);
    require(dirty&&dirty->bytes.size()==4,"only edited texel");
    require(!publishTerrainControlBatch(map,*dirty,publication,[](const auto&,auto){return false;})&&
            !publication,"failed write invalidates old window");
    auto recovery=prepareTerrainControlBatch(map,next,publication);
    require(recovery&&recovery->bytes.size()==256&&
            publishTerrainControlBatch(map,*recovery,publication,sink),"full recovery");
    mirror.verify(map,next);
    const auto saved=map.snapshot();map.restore(saved);
    next=planTerrainControlWindow(map,-1,-1,8);
    require(prepareTerrainControlBatch(map,next,publication)->bytes.size()==256,"restore epoch refresh");
    auto neg=planTerrainControlWindow(map,-1601,-2601,8);
    auto jump=prepareTerrainControlBatch(map,neg,publication);
    require(jump&&publishTerrainControlBatch(map,*jump,publication,sink),"negative jump");
    mirror.verify(map,neg);
    const auto desc=terrainControlTextureDesc(8);
    require(desc.format==PixelFormat::RGBA8&&desc.filter==Filter::Nearest&&desc.mipLevels==1&&
            validateTextureDesc(desc)==TextureDescError::None,"exact control texture layout");
}

class MockDevice final:public Device {
public:
    DeviceInfo info_{};
    std::string err;
    uint32_t next=1;
    uint64_t fence=0,completed=0,writes=0;
    bool pass=false,failUpload=false;
    std::map<uint32_t,TextureDesc> textures;
    const DeviceInfo& info()const override{return info_;}
    const std::string& lastError()const override{return err;}
    uint64_t gpuSubmissionFence()const override{return fence;}
    uint64_t gpuCompletedFence()const override{return completed;}
    bool canUpdateSharedBuffers()const override{return fence&&!pass;}
    BufferHandle createBuffer(const BufferDesc&)override{return {};}
    void updateBuffer(BufferHandle,const void*,size_t,size_t)override{}
    void destroyBuffer(BufferHandle)override{}
    TextureHandle createTexture(const TextureDesc& d)override{
        require(!pass&&d.format==PixelFormat::RGBA8&&d.filter==Filter::Nearest&&d.mipLevels==1,"control atlas creation");
        textures.emplace(next,d);return {next++};
    }
    bool textureInfo(TextureHandle h,TextureInfo& out)const override{
        auto it=textures.find(h.id);if(it==textures.end())return false;
        out={it->second.width,it->second.height,it->second.format};return true;
    }
    void updateTexture(TextureHandle,int,int,int,int,const void*,int)override{throw std::runtime_error("unchecked upload");}
    bool updateTextureRegion(TextureHandle h,const TextureUploadDesc& u)override{
        require(!pass&&textures.contains(h.id)&&u.data&&u.width>0&&u.height>0&&
                u.rowPitchBytes==u.width*4,"checked control upload");
        ++writes;return !failUpload;
    }
    void destroyTexture(TextureHandle h)override{textures.erase(h.id);}
    ShaderHandle createShader(const ShaderDesc&)override{return {};}
    void destroyShader(ShaderHandle)override{}
    PipelineHandle createPipeline(const PipelineDesc&)override{return {};}
    void destroyPipeline(PipelineHandle)override{}
    void beginFrame(int,int)override{}
    void endFrame()override{fence=0;}
    void beginPass(const PassDesc&)override{pass=true;}
    void endPass()override{pass=false;}
    void setViewport(const Rect&)override{}
    void setScissor(const Rect&)override{}
    void setPipeline(PipelineHandle)override{}
    void setVertexBuffer(BufferHandle,size_t)override{}
    void setIndexBuffer(BufferHandle,size_t)override{}
    void setTexture(int,TextureHandle)override{}
    void setUniforms(int,const void*,size_t)override{}
    void draw(uint32_t,uint32_t)override{}
    void drawIndexed(uint32_t,uint32_t,int32_t,uint32_t)override{}
};
struct Fixture {
    MockDevice d;TerrainControlAtlasPool pool{8,2};
    ~Fixture(){d.fence=0;d.completed=UINT64_MAX;(void)pool.shutdown(d);}
};
void testPool(){
    TerrainControlMap map(100,palette(),soil());
    Fixture f;auto& d=f.d;auto& pool=f.pool;
    d.fence=1;
    auto a=pool.prepare(d,map,1,0,0);
    require(a&&pool.owns(a)&&d.writes==1,"first GPU atlas");
    auto same=pool.prepare(d,map,1,0,0,0);
    require(same==a&&d.writes==1,"same lease reuse");
    auto b=pool.prepare(d,map,2,100,0);
    require(b&&d.textures.size()==2,"second camera atlas");
    require(!pool.prepare(d,map,3,200,0),"bounded atlas capacity");
    require(pool.textureForDraw(d,a).valid(),"tracked draw handle");
    a.reset();same.reset();d.fence=2;d.completed=0;
    require(!pool.prepare(d,map,1,100,0),"GPU fence prevents overwrite");
    d.completed=1;
    auto c=pool.prepare(d,map,1,100,0);
    require(c&&pool.owns(b)&&pool.stats().uploadedBytes==544,"scroll reuses completed slot");
    c.reset();d.completed=2;d.fence=3;d.failUpload=true;
    require(!pool.prepare(d,map,1,200,0)&&pool.owns(b),"failed atlas update does not affect other view");
    d.completed=3;d.fence=4;d.failUpload=false;
    auto recovered=pool.prepare(d,map,1,200,0);
    require(recovered&&pool.owns(recovered),"full recovery after transfer failure");
    recovered.reset();d.fence=0;d.completed=4;
    require(!pool.shutdown(d),"capture lease blocks shutdown");
    b.reset();
    require(pool.shutdown(d)&&d.textures.empty()&&d.acquireGpuAllocationBudget()->stats().charged()==0,
            "explicit budget/fence release");
}

void testMaterial(){
    const auto p=palette();
    const TerrainControlMaterialArrays handles{{1},{2},{3}};
    std::array<TextureResourceInfo,3> resources{};
    for(uint32_t i=0;i<3;++i){
        auto& r=resources[i];r.handle={i+1};r.dimension=TextureDimension::Texture2DArray;
        r.width=r.height=32;r.arrayLayers=8;r.mipLevels=6;
    }
    resources[0].format=PixelFormat::RGBA8_sRGB;resources[2].format=PixelFormat::R8;
    std::vector<TerrainControlResolvedMaterial> resolved{{"terrain-pbr/soil",{2,3,4}},
        {"terrain-pbr/rock",{1,5,6}},{"terrain-pbr/grass",{0,2,7}}};
    auto gpu=resolveTerrainControlPalette(p,resolved,handles,resources);
    require(gpu&&gpu->usedMask==((1u<<0)|(1u<<17)|(1u<<31))&&gpu->slots[17].values[1]==5.f,
            "stable material slots resolved independently");
    require(gpu->stochasticMask==0u,"stochastic tiling is opt-in");
    {
        auto q=p;q[17]->stochasticTiling=true;
        const auto s=resolveTerrainControlPalette(q,resolved,handles,resources);
        require(s&&s->stochasticMask==(1u<<17)&&s->usedMask==gpu->usedMask&&s->slots[17].values==gpu->slots[17].values,
                "stochastic tiling slot mask (U2 flags.z)");
    }
    resolved[2].layers.height=8;
    require(!resolveTerrainControlPalette(p,resolved,handles,resources),"array layer range rejected");
    resolved[2].layers.height=7;resources[1].format=PixelFormat::RGBA8_sRGB;
    require(!resolveTerrainControlPalette(p,resolved,handles,resources),"linear normal contract");
    for(float a:{0.f,0.25f,1.f})for(float b:{0.f,0.5f,1.f})for(float strength:{0.f,2.f,8.f}){
        float previous=0;
        for(int i=0;i<=255;++i){
            const auto v=terrainControlHeightBlend(float(i)/255.f,a,b,strength);
            require(v>=previous&&v>=0&&v<=1,"monotone bounded height weight");previous=v;
        }
        require(previous==1.f&&terrainControlHeightBlend(0,a,b,strength)==0.f,"paint endpoints");
    }
    for(uint8_t r=0;r<16;++r)for(uint8_t s=0;s<8;++s){
        auto a=terrainControlUvTransform(37,r,s,-900000123,800000001);
        auto b=terrainControlUvTransform(37,r,s,-900000023,800000101);
        for(size_t axis=0;axis<2;++axis){
            const auto& row=axis?a.rowZ:a.rowX;
            const double moved=a.detilePatch[axis]*4.0+a.detilePhase[axis]+row[0]+row[1];
            const double rebased=b.detilePatch[axis]*4.0+b.detilePhase[axis];
            require(std::abs(moved-rebased)<1e-5,"UV phase invariant under origin rebase");
        }
    }
    require(terrainControlDetileHash(-1,2,17)==0xe9cbfc67u,"stable patch hash");   // golden: shaders mirror this hash
}
void testPhaseTable(){
    const auto p=palette();
    const auto key=terrainControlPhaseKey(p,{-999999999,0,999999999});
    const auto table=buildTerrainControlPhaseTable(key);
    require(table.size()*sizeof(table[0])==kTerrainControlPhaseBytes,"phase texture byte count");
    for(size_t slot=0;slot<32;++slot)for(uint8_t r=0;r<16;++r)for(uint8_t s=0;s<8;++s){
        const auto i=slot*kTerrainControlPhaseWidth+(uint32_t(r)*8+s)*3;
        if(!p[slot]){
            require(table[i]==std::array<float,4>{}&&table[i+1]==std::array<float,4>{}&&
                    table[i+2]==std::array<float,4>{},"unused palette phase zeroed");continue;
        }
        const auto transform=terrainControlUvTransform(p[slot]->repeatCm,r,s,key.originXcm,key.originZcm);
        for(size_t axis=0;axis<2;++axis){
            const auto& row=axis?transform.rowZ:transform.rowX;
            require(table[i][axis*2]==float(row[0])&&table[i][axis*2+1]==float(row[1]),
                    "UV gradients share CPU phase transform");
            const auto encodedPatch=int64_t(table[i+2][axis])*65536+int64_t(table[i+2][axis+2]);
            const auto actual=double(encodedPatch)*4.0+table[i+1][axis];
            const auto expected=double(transform.detilePatch[axis])*4.0+transform.detilePhase[axis];
            require(table[i+1][axis]>=0&&table[i+1][axis]<4&&std::abs(actual-expected)<1e-5,
                    "exact signed patch reconstruction and float phase");
        }
    }
    const auto desc=terrainControlPhaseTextureDesc();
    require(desc.format==PixelFormat::RGBA32F&&desc.filter==Filter::Nearest&&desc.mipLevels==1&&
            validateTextureDesc(desc)==TextureDescError::None,"phase texture descriptor");
    auto regular=shaders::geometryClipmapPbrShaderSource(false);
    auto seam=shaders::geometryClipmapPbrShaderSource(true);
    require(regular.vertex.find("sampler2DArray tex1")!=std::string::npos&&
            regular.vertex.find("tex0")==std::string::npos&&
            regular.metal.find("[[texture(1)]]")!=std::string::npos&&
            regular.fragment==seam.fragment,"shared PBR fragment and separate shadow/height slots");
    require(regular.fragment.find("terrainDielectricPbr")!=std::string::npos&&
            regular.fragment.find("shadowAt(v_position,g)")!=std::string::npos&&
            regular.metal.find("shadowAt(f,in.world,g")!=std::string::npos&&
            seam.metal.find("int2 world=int2(in.worldParts.xy)")!=std::string::npos,
            "canonical terrain GGX/shadow and seam source composition");
}
void testVirtualContracts(){
    require(terrainControlVirtualLayoutValid(4,4,3,16,128,2,0),"canonical indexed VT layout");
    require(!terrainControlVirtualLayoutValid(3,3,2,1,128,2,0)&&
            !terrainControlVirtualLayoutValid(4,2,3,1,128,2,0)&&
            !terrainControlVirtualLayoutValid(4,4,2,1,128,2,0)&&
            !terrainControlVirtualLayoutValid(4,4,3,17,128,2,0)&&
            !terrainControlVirtualLayoutValid(4,4,3,1,128,0,0),
            "unsupported page geometry or feedback range rejected");
    std::set<std::array<int,4>> schedule;
    for(uint64_t f=0;f<48;++f){
        const auto p=terrainControlFeedbackSelection(f,0.5f,0.25f);
        schedule.insert({int(p.channel),p.overlay,p.anchor,p.upperMip});
        require(p.derivativeScaleX==0.5f&&p.derivativeScaleY==0.25f,"feedback/main derivative scale");
    }
    require(schedule.size()==48,"all domain/material/anchor/mip combinations");
    for(bool seam:{false,true}){
        const auto color=shaders::geometryClipmapVirtualShaderSource(seam,false);
        const auto feedback=shaders::geometryClipmapVirtualShaderSource(seam,true);
        require(color.vertex==feedback.vertex,"same displacement and seam geometry in feedback");
        require(color.fragment.find("aiverseSampleVirtualTrilinear")!=std::string::npos&&
                color.metal.find("aiverse_sample_virtual_trilinear")!=std::string::npos,
                "canonical VT sampling reused");
        for(int slot=7;slot<=12;++slot)
            require(color.fragment.find("sampler2DArray tex"+std::to_string(slot)+";")!=std::string::npos&&
                    color.metal.find("[[texture("+std::to_string(slot)+")]]")!=std::string::npos,
                    "six canonical VT texture slots");
        require(feedback.fragment.find("o_feedback=aiverseMaterialFeedback")!=std::string::npos&&
                feedback.metal.find("return aiverse_material_feedback(t.uv")!=std::string::npos&&
                feedback.fragment.find("rtsEncodeScene")==std::string::npos&&
                feedback.metal.find("rtsEncodeScene")==std::string::npos,
                "lossless feedback output without HDR/display transform");
        require(feedback.fragment.find("terrainVirtualTap")!=std::string::npos&&
                color.fragment.find("terrainVirtualTap")!=std::string::npos&&
                feedback.metal.find("terrainVirtualTap")!=std::string::npos&&
                color.metal.find("terrainVirtualTap")!=std::string::npos,
                "color and feedback share detile taps");
    }
}
struct FarMirror {
    uint32_t levels;
    std::vector<uint8_t> bytes;
    explicit FarMirror(uint32_t n):levels(n),bytes(size_t(128)*128*n*4){}
    bool write(TerrainControlFarPage p,std::span<const uint8_t> data) {
        const auto x=terrainControlMod(p.page.x,4)*32;
        const auto y=p.level*128+terrainControlMod(p.page.z,4)*32;
        for(uint32_t z=0;z<32;++z)
            std::copy_n(data.data()+size_t(z)*128,128,bytes.data()+(size_t(y+z)*128+x)*4);
        return true;
    }
    uint32_t read(const TerrainControlFarWindow& w,TerrainControlCell c) const {
        const auto a=terrainControlFarAddress(w,c);
        if(!a)return w.source->defaultWord();
        std::array<uint8_t,4> encoded{};
        std::copy_n(bytes.data()+(size_t(a->y)*128+a->x)*4,4,encoded.begin());
        return terrainControlWord(encoded);
    }
};
void testFarPages(){
    TerrainControlMap map(100,palette(),soil());
    const uint32_t grass=packTerrainControl({31,31,255,15,7,true});
    std::vector<TerrainControlEdit> paint;
    const auto set=[&](int32_t x,int32_t z,uint32_t word){paint.push_back({{x,z},soil(),word});};
    set(-12,-19,rock());
    set(90,-80,rock());set(91,-80,rock());set(90,-79,rock());
    set(100,-80,rock());set(101,-80,rock()); // tie against default
    set(104,-80,rock());set(105,-80,rock());set(104,-79,grass);set(105,-79,grass);
    for(int z=0;z<3;++z)for(int x=0;x<3;++x)set(200+x,200+z,grass);
    map.apply(paint,map.stamp());
    auto window=planTerrainControlFarWindow(map,0,0,3);
    std::optional<TerrainControlFarWindow> publication;
    FarMirror mirror(3);
    auto sink=[&](auto page,auto bytes){return mirror.write(page,bytes);};
    auto initial=prepareTerrainControlFarBatch(map,window,publication);
    require(initial&&initial->pages.size()==48&&initial->bytes.size()==48*4096,
            "complete 3-level categorical page atlas");
    require(publishTerrainControlFarBatch(map,*initial,publication,sink),"initial far pages");
    require(terrainControlFarAddress(window,{-12,-19})->page.level==0&&
            mirror.read(window,{-12,-19})==rock(),"exact negative-coordinate page");
    require(terrainControlFarAddress(window,{90,-80})->page.level==1&&
            mirror.read(window,{90,-80})==rock()&&mirror.read(window,{91,-79})==rock(),
            "dominant full packed word in 2x2 coarse cell");
    require(mirror.read(window,{100,-80})==soil(),"default wins area tie");
    require(mirror.read(window,{105,-79})==std::min(grass,rock()),"stable non-default tie");
    require(terrainControlFarAddress(window,{200,200})->page.level==2&&
            mirror.read(window,{203,203})==grass,"direct 4x4 source aggregation");
    require(!terrainControlFarAddress(window,{256,256})&&mirror.read(window,{256,256})==soil(),
            "explicit default beyond configured extent");
    const auto u=terrainControlFarUniforms(window,map);
    require(u.range[0]==3&&u.windows[0]==std::array<int32_t,4>{-2,-2,1,0}&&
            u.windows[2]==std::array<int32_t,4>{-2,-2,4,256},"GPU page-window ABI");
    auto idle=prepareTerrainControlFarBatch(map,window,publication,{0,0,0});
    require(idle&&idle->bytes.empty()&&idle->examinedOverrides==0,"unchanged far window no work");
    auto scrolled=planTerrainControlFarWindow(map,3200,0,3);
    require(!prepareTerrainControlFarBatch(map,scrolled,publication,{3,1000,1000}),"entering-page budget refusal");
    auto scroll=prepareTerrainControlFarBatch(map,scrolled,publication,{4,1000,1000});
    require(scroll&&scroll->pages.size()==4&&scroll->bytes.size()==16384,"only four entering pages");
    require(publishTerrainControlFarBatch(map,*scroll,publication,sink),"scroll far pages");
    FarMirror full(3);auto fresh=prepareTerrainControlFarBatch(map,scrolled);
    std::optional<TerrainControlFarWindow> fullPublication;
    require(fresh&&publishTerrainControlFarBatch(map,*fresh,fullPublication,
             [&](auto page,auto bytes){return full.write(page,bytes);})&&full.bytes==mirror.bytes,
            "scroll exactly matches complete rebuilt atlas");
    const TerrainControlEdit edit{{-12,-19},rock(),grass};
    map.apply(std::span<const TerrainControlEdit>(&edit,1),map.stamp());
    scrolled=planTerrainControlFarWindow(map,3200,0,3);
    auto dirty=prepareTerrainControlFarBatch(map,scrolled,publication);
    require(dirty&&dirty->pages.size()==3,"edit invalidates one ancestor page at each level");
    auto invalid=*dirty;invalid.pages.pop_back();invalid.bytes.resize(invalid.pages.size()*4096);
    reject([&]{publishTerrainControlFarBatch(map,invalid,publication,sink);},"incomplete far page batch");
    require(!publishTerrainControlFarBatch(map,*dirty,publication,[](auto,auto){return false;})&&
            !publication,"failed partial upload invalidates whole publication");
    auto recovered=prepareTerrainControlFarBatch(map,scrolled,publication);
    require(recovered&&recovered->pages.size()==48&&
            publishTerrainControlFarBatch(map,*recovered,publication,sink)&&
            mirror.read(scrolled,{-12,-19})==grass,"complete recovery after failed page transfer");
    auto saved=map.snapshot();map.restore(saved);
    const auto restored=planTerrainControlFarWindow(map,3200,0,3);
    require(prepareTerrainControlFarBatch(map,restored,publication)->pages.size()==48,
            "rollback epoch invalidates all far pages");
    require(!prepareTerrainControlFarBatch(map,restored,publication,{48,10000,0}),"histogram memory budget");
    require(!prepareTerrainControlFarBatch(map,restored,publication,{48,1,10000}),"source traversal budget");
    require(terrainControlFarRequiredLevels(map,0,0,{-200,-200,200,200})==3,
            "smallest sufficient far window for geometry footprint");
    require(terrainControlFarCovers(window,{-200,-200,200,200})&&
            !terrainControlFarCovers(window,{-200,-200,256,256}),"coverage extent validation");
    auto outer=planTerrainControlFarWindow(map,999999999,-999999999,24);
    require(validTerrainControlFarWindow(outer,map)&&
            terrainControlFarAddress(outer,{-10000000,9999999}).has_value(),"full signed world coverage");
}
struct FarFixture {
    MockDevice d;TerrainControlFarPool pool{3,2};
    ~FarFixture(){d.fence=0;d.completed=UINT64_MAX;(void)pool.shutdown(d);}
};
void testFarPool(){
    TerrainControlMap map(100,palette(),soil());
    FarFixture f;auto& d=f.d;auto& pool=f.pool;d.fence=1;
    auto a=pool.prepare(d,map,1,0,0);
    require(a&&pool.owns(a)&&pool.stats().uploadedPages==48,"initial far atlas lease");
    auto same=pool.prepare(d,map,1,100,0,{0,0,0});
    require(same==a&&d.writes==48,"same page windows reuse publication");
    auto b=pool.prepare(d,map,2,3200,0);
    require(b&&pool.stats().resident==2&&pool.textureForDraw(d,a).valid(),"second observer and actual read fence");
    a.reset();same.reset();d.fence=2;d.completed=0;
    require(!pool.prepare(d,map,1,3200,0),"live GPU and CPU readers block reuse");
    d.completed=1;
    auto next=pool.prepare(d,map,1,3200,0);
    require(next&&pool.owns(b)&&pool.stats().uploadedPages==100,"completed slot scrolls four pages");
    next.reset();d.fence=3;d.completed=2;d.failUpload=true;
    require(!pool.prepare(d,map,1,6400,0)&&pool.owns(b),"failed far transfer preserves other observer");
    d.fence=4;d.completed=3;d.failUpload=false;
    auto recovered=pool.prepare(d,map,1,6400,0);
    require(recovered&&pool.stats().uploadedPages==148,"invalidated slot full recovery");
    recovered.reset();d.fence=0;d.completed=4;
    require(!pool.shutdown(d),"far capture retains resources");
    b.reset();
    require(pool.shutdown(d)&&d.textures.empty()&&d.acquireGpuAllocationBudget()->stats().charged()==0,
            "far pool budget released");
}
void testFarShaders(){
    for(bool seam:{false,true})for(int kind=0;kind<3;++kind){
        const bool vt=kind==1,feedback=kind==2;
        const auto s=shaders::geometryClipmapFarControlShaderSource(seam,vt,feedback);
        const auto slot=std::to_string(vt?13:7);
        require(s.fragment.find("sampler2D tex"+slot+";")!=std::string::npos&&
                s.metal.find("[[texture("+slot+")]]")!=std::string::npos&&
                s.fragment.find("uniform U4")!=std::string::npos&&
                s.metal.find("farControl [[buffer(5)]]")!=std::string::npos,
                "same far control slot and U4 in each variant");
        require(s.fragment.find("terrainControlReadFar(tex2,tex"+slot)!=std::string::npos&&
                s.metal.find("terrainControlReadFar(tex2,tex"+slot)!=std::string::npos&&
                s.fragment.find("texelFetch(farMap,texel,0)")!=std::string::npos&&
                s.metal.find("farMap.read(uint2(texel),0)")!=std::string::npos,
                "categorical exact fetch in color and feedback");
    }
}
} // namespace
int main(){
    try{testCodec();testMap();testBatches();testPool();testMaterial();testPhaseTable();testVirtualContracts();testFarPages();testFarPool();testFarShaders();
        std::cout<<"Terrain control map, palette and atlas mock RHI PASS\n";return 0;}
    catch(const std::exception& e){std::cerr<<"Terrain control map FAIL: "<<e.what()<<'\n';return 1;}
}
