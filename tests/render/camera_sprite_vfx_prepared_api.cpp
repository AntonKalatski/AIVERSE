// LENS prepared sprite and VFX draw-only API surface.
// No device, resource allocation, animation ticking or rendering required.
#include "engine/view/game/Game2DView.h"
#include "engine/view/game/GameView.h"
#include "apps/client/ClientFx.h"
#include "engine/render/CameraClientAdapter.h"
#include <type_traits>
#include "engine/render/SunShadowTerrainSource.h"
#include "engine/view/game/GameTerrainRender.h"
#include <array>
#include <limits>

using namespace aiverse;
static_assert(std::is_same_v<
    decltype(&game::Rts2DView::submitPrepared),
    void(game::Rts2DView::*)(render::Renderer3D&)>);
static_assert(std::is_same_v<
    decltype(&game::GameView::drawPreparedSprites),
    void(game::GameView::*)(render::Renderer3D&,uint64_t)>);
static_assert(std::is_same_v<
    decltype(&client::ClientFx::renderPrepared),
    void(client::ClientFx::*)(const render::Camera3D&,const render::mat4&,
                             int,int,const render::Lighting&,render::Renderer3D*)>);
// The existing LDR call remains valid through the default renderer argument.
static_assert(std::is_same_v<decltype(std::declval<client::ClientFx&>().renderPrepared(
    std::declval<const render::Camera3D&>(), std::declval<const render::mat4&>(),
    1, 1, std::declval<const render::Lighting&>())), void>);
// Finite source proofs are independent of gameplay and scoped to the
// actual native renderer; a host cannot pass just a resident instance count.
static_assert(std::is_same_v<decltype(&game::GameView::appendSunVsmGeometryBounds),
    bool(game::GameView::*)(render::SunVsmEnvelopeBuilder&)const>);
static_assert(std::is_same_v<decltype(&game::GameView::appendSunVsmStaticViewBounds),
    bool(game::GameView::*)(render::SunVsmEnvelopeBuilder&,const game::GameScene&,
        const std::vector<uint8_t>*,const render::Renderer3D&)const>);
static_assert(std::is_same_v<decltype(&game::Rts2DView::sunVsmEmptySource),
    bool(game::Rts2DView::*)()const>);
static_assert(std::is_same_v<decltype(&game::TerrainRenderer::appendSunVsmResidentTerrainBounds),
    bool(game::TerrainRenderer::*)(render::SunVsmEnvelopeBuilder&,const render::Renderer3D&)const>);
static_assert(std::is_same_v<decltype(&game::TerrainRenderer::appendSunVsmNextTerrainBounds),
    bool(game::TerrainRenderer::*)(render::SunVsmEnvelopeBuilder&,const render::Renderer3D&,const game::MapGrid&)const>);
static_assert(std::is_same_v<decltype(&game::TerrainRenderer::appendSunVsmFrameCandidateBounds),
    bool(game::TerrainRenderer::*)(render::SunVsmEnvelopeBuilder&,const render::Renderer3D&,
        const game::MapGrid&,const std::shared_ptr<game::TerrainRenderer::PreparedFrame>&)const>);
static_assert(std::is_same_v<decltype(&game::GameView::appendSunVsmTerrainBenchmarkBounds),
    bool(game::GameView::*)(render::SunVsmEnvelopeBuilder&,const game::GameScene&,
        render::Renderer3D&,const game::MapGrid&,double,bool,bool)>);
int main(){
    struct Vertex {render::float3 pos; float morph[2];};
    std::array<Vertex,3> v{{{{0,2,0},{-4,0}},{{2,-1,0},{7,0}},{{0,0,3},{0,0}}}};
    std::array<uint32_t,3> idx{0,1,2};
    const auto b=render::sunVsmTerrainMorphBounds(v,idx);
    if(!b||b->lo.y!=-4||b->hi.y!=7||b->hi.x!=2||b->hi.z!=3)return 1;
    idx[2]=3;
    if(render::sunVsmTerrainMorphBounds(v,idx))return 2;
    idx[2]=2;
    v[2].morph[0]=std::numeric_limits<float>::quiet_NaN();
    if(render::sunVsmTerrainMorphBounds(v,idx))return 3;
    v[2].morph[0]=render::kSunVsmFiniteWorldLimit+1;
    if(render::sunVsmTerrainMorphBounds(v,idx))return 4;
    render::SunVsmTerrainMorphState morph{{0,0,0},2,6};
    if(!morph.valid()||morph.position({0,0,0},8).y!=0||
       morph.position({4,0,0},8).y!=4||morph.position({8,0,0},8).y!=8)return 5;
    morph.end=morph.start;
    if(morph.valid())return 6;
    return 0;
}
