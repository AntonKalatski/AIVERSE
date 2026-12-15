// Offline reference capture of the exported fur sphere and bear GLBs
// with the headless CPU device, a sphere-based camera fit and a 3x3 box resolve.
#include "engine/render/CameraPng.h"
#include "engine/render/HeadlessModelFrame.h"
#include "engine/render/Model.h"
#include <cmath>
#include <vector>
#include <string_view>
#include "engine/spatial/TriangleBvh.h"
#include <array>
#include <stdexcept>
#include <cstdio>
#include <algorithm>

namespace {
using namespace aiverse::render;

bool buildBlockers(const Model& m, bool surfaceOnly, aiverse::spatial::TriangleBvh& bvh) {
    std::vector<aiverse::spatial::TriangleBvhTri> faces;
    for (int id : m.order) {
        const int meshId = m.nodes.at(id).mesh;
        if (meshId < 0) continue;
        const auto& mesh = m.meshes.at(meshId);
        const auto& caster = surfaceOnly && !mesh.lods.empty()
            ? m.meshes.at(mesh.lods.back().mesh) : mesh;
        const auto& world = m.bindWorld.at(id);
        for (const auto& p : caster.primitives) {
            if (p.indexCount % 3) return false;
            auto point = [&](size_t i) {
                return world.transformPoint(m.vertices.at(m.indices.at(size_t(p.firstIndex)+i)).pos);
            };
            for (size_t j=0; j<p.indexCount; j+=3) {
                const auto a=point(j);
                faces.push_back({a,point(j+1)-a,point(j+2)-a,uint32_t(faces.size())});
            }
        }
    }
    if (faces.empty()) return false;
    bvh.build(std::move(faces));
    return true;
}

// Sample the same directional source over a small disk. Broad shadows
// soften with blocker distance. Nearby paws also occlude the studio fill.
struct StudioLight {
    std::array<float3, 21> key;
    std::array<float3, 10> fill;
    explicit StudioLight(float3 light) {
        const auto u=normalize(cross(light,{0,1,0}));
        const auto v=cross(light,u);
        for (size_t i=0;i<fill.size();++i) {
            const float angle=2.39996323f*float(i);
            const float r=std::sqrt((float(i)+.5f)/float(fill.size()));
            fill[i]={r*std::cos(angle),std::sqrt(1.f-r*r),r*std::sin(angle)};
        }
        key[0]=light;
        for (size_t i=1;i<key.size();++i) {
            const float angle=2.39996323f*float(i);
            const float radius=.079f*std::sqrt(float(i)/float(key.size()-1));
            key[i]=normalize(light+(u*std::cos(angle)+v*std::sin(angle))*radius);
        }
    }

    float floorLight(const aiverse::spatial::TriangleBvh& bvh, float3 p) const {
        unsigned hits=0;
        for (const auto ray : key) hits+=bvh.occluded(p,ray,8.f,.00018f);
        float contact=0;
        constexpr float reach=.19f;
        for (const auto ray : fill) {
            aiverse::spatial::TriangleBvhHit hit;
            if (bvh.intersect(p,ray,reach,hit,.00018f))
                contact+=1.f-hit.t/reach;
        }
        return (1.f-.52f*float(hits)/float(key.size()))*(1.f-.42f*contact/float(fill.size()));
    }
};

// The receiver is only part of the test set. Reuse the full blocker set
// for the floor even when the coat control disables blade self-shadowing.
void addStudioFloor(Model& m, const aiverse::spatial::TriangleBvh& bvh, float3 light,
                    std::vector<float>& illumination) {
    const StudioLight lamp(light);
    Primitive floor;
    floor.firstVertex=uint32_t(m.vertices.size());
    floor.firstIndex=uint32_t(m.indices.size());
    floor.material=int(m.materials.size());
    m.materials.emplace_back().baseColor={.958f,.958f,.958f,1};
    // The low camera angle foreshortens depth much more than width.
    constexpr uint32_t cols=448, rows=192;
    for (uint32_t j=0;j<=rows;++j) {
        for (uint32_t i=0;i<=cols;++i) {
            const uint32_t a=uint32_t(m.vertices.size());
            ModelVertex vertex{};
            vertex.pos={3.6f*float(i)/cols-1.8f,0,4.7f*float(j)/rows-3.5f};
            vertex.nrm={0,1,0};
            m.vertices.push_back(vertex);
            illumination.push_back(lamp.floorLight(bvh,vertex.pos));
            if (i && j)
                m.indices.insert(m.indices.end(),{a-cols-2,a-1,a,a-cols-2,a,a-cols-1});
        }
    }
    floor.indexCount=uint32_t(m.indices.size())-floor.firstIndex;
    floor.vertexCount=uint32_t(m.vertices.size())-floor.firstVertex;
    m.order.push_back(int(m.nodes.size()));
    m.nodes.emplace_back().mesh=int(m.meshes.size());
    m.bindWorld.push_back(mat4::identity());
    m.meshes.emplace_back().primitives.push_back(floor);
}

// Offline comparison only. The exported fixture keeps the undercoat as
// the last mesh LOD. In the control omit just the blades from the BVH,
// while the visible geometry, normals, textures and ground stay identical.
bool shadeCoat(Model& m, float3 light, float3 fill, std::string_view casters,
               std::vector<float>& illumination, bool floor=false) {
    const bool surfaceOnly = casters == "surface";
    illumination.assign(m.vertices.size(),1.f);
    aiverse::spatial::TriangleBvh bvh;
    if (!buildBlockers(m,surfaceOnly,bvh)) return false;
    const auto u=normalize(cross(light,{0,1,0}))*.105f;
    const auto v=cross(light,u);
    const std::array<float3,5> rays{light,normalize(light+u),normalize(light-u),
                                  normalize(light+v),normalize(light-v)};
    size_t tested=0, blocked=0;
    // The FUR fixture has one rigid instance per unique vertex range.
    std::vector<bool> used(m.vertices.size());
    for (int id : m.order) {
        const int meshId=m.nodes.at(id).mesh;
        if (meshId<0) continue;
        const auto& world=m.bindWorld.at(id);
        const auto normals=world.normalMatrix();
        for (const auto& p : m.meshes.at(meshId).primitives) {
            for (size_t i=p.firstVertex; i<size_t(p.firstVertex)+p.vertexCount; ++i) {
                if (used.at(i)) return false;
                used[i]=true;
                auto& vertex=m.vertices.at(i);
                const auto n=normalize(normals.transformDir(vertex.nrm));
                const float key=.71f*std::max(0.f,dot(n,light));
                unsigned hits=0;
                if (casters!="off" && key>0) {
                    const auto origin=world.transformPoint(vertex.pos)+n*.00022f;
                    for (auto ray : rays) hits+=bvh.occluded(origin,ray,8.f,.00018f);
                    tested+=rays.size();
                    blocked+=hits;
                }
                // The broad fill and ambient stay visible when the key is blocked.
                const bool coat=m.materials.at(p.material).baseTex>=0;
                const float bounce=.31f+.405f*std::max(0.f,dot(n,fill));
                const float scatter=coat ? .075f+.095f*(1.f-std::abs(n.z)) : 0.f;
                const float visibility=1.f-float(hits)/float(rays.size());
                illumination[i]=std::min(1.f,bounce+scatter+key*visibility);
            }
        }
    }
    std::printf("COAT_SHADOW triangles=%zu rays=%zu blocked=%zu\n",bvh.triangles(),tested,blocked);
    if (floor) {
        if (surfaceOnly && !buildBlockers(m,false,bvh)) return false;
        addStudioFloor(m,bvh,light,illumination);
    }
    return casters=="off" || tested>0;
}

// A studio receiver can sit behind the object used for framing.
bool checkReceiverDepth() {
    Model m;
    m.boundsMin={-1,0,0};
    m.boundsMax={1,0,0};
    m.order.push_back(0);
    m.nodes.emplace_back().mesh=0;
    m.bindWorld.push_back(mat4::identity());
    m.materials.emplace_back().baseColor={1,0,0,1};
    auto& p=m.meshes.emplace_back().primitives.emplace_back();
    p.indexCount=p.vertexCount=3;
    p.material=0;
    for (const auto pos : {float3{-1,-1,-2},float3{1,-1,-2},float3{0,1,-2}}) {
        m.indices.push_back(uint32_t(m.vertices.size()));
        auto& vertex=m.vertices.emplace_back();
        vertex.pos=pos;
        vertex.nrm={0,1,0};
    }
    HeadlessModelLook look;
    const auto visible=[&] {
        auto rgba=renderHeadlessModelFrame(m,"cpu",32,32,0,0,look);
        const size_t i=4*(16*32+16);
        return rgba.at(i)>rgba.at(i+1)+100;
    };
    if (visible()) return false;
    look.farPadding=1.5f;
    if (!visible()) return false;
    look.farPadding=-1;
    try {
        visible();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// The same receiver lies in the shadow of a lifted blade for the first
// light direction. Reverse the light and it must receive the full key.
bool checkCoatShadow() {
    Model m;
    m.order.push_back(0);
    m.nodes.emplace_back().mesh=0;
    m.bindWorld.push_back(mat4::identity());
    m.materials.emplace_back();
    m.meshes.resize(2);
    m.meshes[0].lods.emplace_back().mesh=1;
    for (float3 pos : std::array<float3,6>{{{0,0,0},{.4f,0,0},{0,0,.4f},
                                           {.04f,.1f,-.08f},{.16f,.1f,-.08f},{.1f,.1f,.08f}}}) {
        m.indices.push_back(uint32_t(m.vertices.size()));
        auto& vertex=m.vertices.emplace_back();
        vertex.pos=pos;
        vertex.nrm={0,1,0};
    }
    for (int i=0;i<2;++i) {
        auto& part=m.meshes[i].primitives.emplace_back();
        part.vertexCount=part.indexCount=i==0 ? 6 : 3;
    }
    std::vector<float> full,surface,opposite;
    const auto key=normalize(float3{1,1,0});
    const float3 fill{0,0,1};
    aiverse::spatial::TriangleBvh blockers;
    if (!buildBlockers(m,false,blockers)) return false;
    const auto point=float3{0,0,0};
    const auto reverse=normalize(float3{-1,1,0});
    if (StudioLight(key).floorLight(blockers,point)+.35f>=StudioLight(reverse).floorLight(blockers,point))
        return false;
    return shadeCoat(m,key,fill,"full",full) && shadeCoat(m,key,fill,"surface",surface)
        && shadeCoat(m,reverse,fill,"full",opposite)
        && full[0]+.4f<surface[0] && std::abs(surface[0]-opposite[0])<1e-5f;
}
} // namespace

int main(int argc, char** argv) {
    if (argc==2 && std::string_view(argv[1])=="--check-shadow")
        return checkCoatShadow() && checkReceiverDepth() ? 0 : 1;
    if (argc < 3 || argc > 6) return 2;
    auto model = aiverse::render::loadHeadlessModel(argv[1]);
    if (!model) return 1;
    const std::string_view mode = argc >= 4 ? argv[3] : "";
    const bool portrait = mode == "muzzle";
    const bool bear = mode == "bear" || portrait;
    const std::string_view side = argc >= 5 ? argv[4] : "left";
    const std::string_view casters = argc == 6 ? argv[5] : "full";
    if ((!bear && argc >= 4 && (mode != "sphere" || argc != 4)) ||
        (side != "left" && side != "right") ||
        (casters != "full" && casters != "surface" && casters != "off")) return 2;
    const float radius = portrait ? 1.247f : bear ? 1.178f : .585f;
    const float height = portrait ? .81f : bear ? .831f : 0;
    std::vector<float> illumination;
    const float yaw = 0.f;
    const float pitch = portrait ? .06f : bear ? .006f : .14f;
    if (bear) {
        // Trace the bind pose before adding any floor or background geometry.
        using namespace aiverse::render;
        Model& m = *model;
        const bool left = side=="left";
        const auto light=normalize(left ? float3{-.60f,.87f,.62f} : float3{.78f,.51f,.51f});
        const auto fill=normalize(left ? float3{.69f,.32f,.68f} : float3{-.63f,.44f,.56f});
        if (!shadeCoat(m,light,fill,casters,illumination,!portrait)) return 1;
    }
    if (argc >= 4) {
        // A neutral studio card behind the model to inspect silhouette coverage.
        using namespace aiverse::render;
        Model& m = *model;
        Primitive p;
        p.firstIndex = uint32_t(m.indices.size());
        p.firstVertex = uint32_t(m.vertices.size());
        p.vertexCount = 3;
        p.indexCount = 3;
        p.material = int(m.materials.size());
        Material card;
        card.baseColor = {.958f,.958f,.958f,1};
        m.materials.push_back(card);
        for (int i=0;i<3;++i) {
            ModelVertex v{};
            // One oversized triangle avoids a diagonal raster seam on the backdrop.
            const float y = i == 2 ? 8.f : -4.f;
            const float z = (portrait ? .24f : bear ? -3.64f : -.98f*radius) - std::tan(pitch)*y;
            v.pos = {i == 1 ? 8.f : -4.f, y+height, z};
            v.nrm = normalize(float3{.3f,.8f,.5f});
            m.vertices.push_back(v);
        }
        for (unsigned k : {0,1,2}) m.indices.push_back(p.firstVertex+k);
        m.order.push_back(int(m.nodes.size()));
        m.nodes.emplace_back().mesh = int(m.meshes.size());
        m.bindWorld.push_back(mat4::identity());
        m.meshes.emplace_back().primitives.push_back(p);
    }
    // The automatic camera fits the diagonal of an axis-aligned bounding
    // box. Supply the sphere's radius as the framing bound instead.
    model->boundsMin = {-radius, height, 0};
    model->boundsMax = {radius, height, 0};
    if (portrait) {
        model->boundsMin = {-.056f, 1.055f, .73f};
        model->boundsMax = {1.224f, 1.055f, .73f};
    }
    const unsigned size = bear ? 1080 : 768, samples = 3;
    aiverse::render::HeadlessModelLook look;
    if (bear) {
        illumination.resize(model->vertices.size(),1.f); // studio card
        look.vertexLight=illumination;
        if (!portrait) {
            look.fovY=.38f;
            look.farPadding=2.5f;
        }
    }
    const auto pixels = aiverse::render::renderHeadlessModelFrame(*model, "cpu", size*samples, size*samples, yaw, pitch, look);
    if (pixels.size() != size*size*samples*samples*4) return 1;
    std::vector<uint8_t> resolved(size*size*4);
    for (unsigned y = 0; y < size; ++y)
        for (unsigned x = 0; x < size; ++x)
            for (unsigned c = 0; c < 4; ++c) {
                unsigned sum = 0;
                for (unsigned j = 0; j < samples; ++j)
                    for (unsigned i = 0; i < samples; ++i)
                        sum += pixels[4*((y*samples+j)*size*samples+x*samples+i)+c];
                resolved[4*(y*size+x)+c] = uint8_t((sum+samples*samples/2)/(samples*samples));
            }
    return aiverse::render::cameraWritePngRgba8(argv[2], size, size, resolved) ? 0 : 1;
}
