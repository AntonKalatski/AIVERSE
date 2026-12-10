// Release-safe regression for giValidateGpuBvh containment tolerance.
// Self-contained: builds flat GiGpuBvh packets by hand (no paged arena,
// no GPU device). Covers the float32-ULP containment rule that replaced the
// old 1e-5 * |world coordinate| margin, plus basic structural rejections.
// StaticPointShadows.h (pulled in via GiGpuBvh.h) relies on <cstdint>
// already being included.
#include <cstdint>
#include "engine/render/GiGpuBvhValidator.h"
#include "tests/AlwaysCheck.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>

using namespace aiverse::render;

namespace {

GiGpuBvhTri tri(float x0, float x1) {
    return {{x0, 0.f, 0.f, 0.f}, {x1, 1.f, 0.f, 0.f}, {x0, 0.f, 1.f, 0.f},
            {.4f, .3f, .2f, 0.f}};
}

GiGpuBvhNode leaf(float lox, float hix, uint32_t first, uint32_t count) {
    return {{lox, 0.f, 0.f, 0.f}, {hix, 1.f, 1.f, 0.f}, {0, 0, first, count}};
}

GiGpuBvhNode inner(float lox, float hix, uint32_t left, uint32_t right) {
    return {{lox, 0.f, 0.f, 0.f}, {hix, 1.f, 1.f, 0.f}, {left, right, 0, 0}};
}

float up(float v, int steps) {
    for (int i = 0; i < steps; ++i)
        v = std::nextafter(v, std::numeric_limits<float>::infinity());
    return v;
}

// Frozen predicates from the two original owners. Deliberately test the
// distinct contracts independently rather than demanding they agree.
using V=std::array<float,3>;
bool legacyGiSlab(const V& lower,const V& upper,const V& origin,const V& direction,float maxDist){
    float lo=0,hi=maxDist;
    for(int k=0;k<3;++k){
        const auto i=static_cast<std::size_t>(k);
        const float p=origin[i],d=direction[i],mn=lower[i],mx=upper[i];
        if(std::abs(d)<1e-10f){if(p<mn||p>mx)return false;continue;}
        float t0=(mn-p)/d,t1=(mx-p)/d;
        if(t0>t1)std::swap(t0,t1);
        lo=std::max(lo,t0);hi=std::min(hi,t1);
        if(lo>hi)return false;
    }
    return true;
}
bool legacyBakeSlab(const V& lower,const V& upper,const V& origin,const V& direction,float best,float& tn){
    const V inv{1.f/(std::fabs(direction[0])>1e-12f?direction[0]:1e-12f),
                1.f/(std::fabs(direction[1])>1e-12f?direction[1]:1e-12f),
                1.f/(std::fabs(direction[2])>1e-12f?direction[2]:1e-12f)};
    float t0=0,t1=best;
    for(std::size_t a=0;a<3;++a){
        float ta=(lower[a]-origin[a])*inv[a],tb=(upper[a]-origin[a])*inv[a];
        if(ta>tb)std::swap(ta,tb);
        t0=std::max(t0,ta);t1=std::min(t1,tb*1.0000004f);
    }
    tn=t0;return t0<=t1;
}
void slabParity33C(){
    using namespace aiverse::spatial;
    unsigned giHits=0,bakeHits=0,total=0;
    auto verify=[&](const V& lo,const V& hi,const V& origin,const V& dir,float limit){
        const bool gi=legacyGiSlab(lo,hi,origin,dir,limit);
        AIVERSE_TEST_CHECK(rayAabbDirect(lo,hi,origin,dir,limit,1e-10f)==gi);
        float nearOld=0,nearNew=0;
        const bool bake=legacyBakeSlab(lo,hi,origin,dir,limit,nearOld);
        AIVERSE_TEST_CHECK(rayAabbReciprocal(lo,hi,origin,rayAabbFlooredInverse(dir,1e-12f),
            limit,1.0000004f,nearNew)==bake);
        AIVERSE_TEST_CHECK(nearOld==nearNew&&std::signbit(nearOld)==std::signbit(nearNew));
        giHits+=gi?1u:0u;bakeHits+=bake?1u:0u;++total;
    };
    for(float d:{0.f,-0.f,1e-13f,-1e-13f,1e-12f,-1e-12f,1e-10f,-1e-10f,1.f,-1.f})
        for(float x:{-2.f,-1.f,0.f,1.f,2.f})
            for(float limit:{0.f,.5f,2.f,1e20f})
                verify({-1,-1,-1},{1,1,1},{x,0,0},{d,0,0},limit);
    uint32_t seed=0x13d5a39u;
    auto next=[&](){seed^=seed<<13u;seed^=seed>>17u;seed^=seed<<5u;return seed;};
    for(unsigned n=0;n<8192;++n){
        V lo{},hi{},origin{},dir{};
        for(std::size_t k=0;k<3;++k){
            lo[k]=float(int(next()%257)-128)*.125f;
            hi[k]=lo[k]+float(next()%65)*.125f;
            origin[k]=float(int(next()%257)-128)*.125f;
            dir[k]=float(int(next()%65)-32)*.125f;
        }
        verify(lo,hi,origin,dir,float(next()%129)*.25f);
    }
    AIVERSE_TEST_CHECK(giHits>0&&giHits<total&&bakeHits>0&&bakeHits<total);
}

} // namespace

int main() {
    slabParity33C();
    // Empty packet is valid; half-empty packets are not.
    GiGpuBvh empty;
    AIVERSE_TEST_CHECK(giValidateGpuBvh(empty).valid);
    GiGpuBvh onlyNode;
    onlyNode.nodes.push_back(leaf(0, 1, 0, 0));
    AIVERSE_TEST_CHECK(!giValidateGpuBvh(onlyNode).valid);

    // Simple valid leaf near the origin.
    GiGpuBvh simple;
    simple.triangles.push_back(tri(0.f, 1.f));
    simple.nodes.push_back(leaf(0.f, 1.f, 0, 1));
    const auto ok = giValidateGpuBvh(simple);
    AIVERSE_TEST_CHECK(ok.valid);
    AIVERSE_TEST_CHECK(ok.reachableNodes == 1);
    AIVERSE_TEST_CHECK(ok.referencedTriangles == 1);

    // Near origin: old tolerance (1e-5 at |x|<=1) accepted an escape of
    // 5e-6; the one-ULP rule must reject it.
    GiGpuBvh smallEscape = simple;
    smallEscape.triangles[0].b.x = 1.f + 5e-6f;
    AIVERSE_TEST_CHECK(!giValidateGpuBvh(smallEscape).valid);

    // Large world: 112 units outside a leaf at x=1e8 was admitted by the old
    // world-scaled margin (1e-5 * 1e8 = 1000). Must be rejected now.
    GiGpuBvh distant;
    distant.triangles.push_back(tri(100000128.f, 100000128.f));
    distant.nodes.push_back(leaf(100000000.f, 100000016.f, 0, 1));
    AIVERSE_TEST_CHECK(!giValidateGpuBvh(distant).valid);
    distant.nodes[0].hi.x = 100000128.f;
    AIVERSE_TEST_CHECK(giValidateGpuBvh(distant).valid);

    // Exactly one representable float step of rounding is tolerated at each
    // endpoint, two steps are not (both small and large magnitudes).
    for (float base : {1.f, 4096.f, 100000000.f}) {
        GiGpuBvh b;
        b.triangles.push_back(tri(base, up(base, 1)));
        b.nodes.push_back(leaf(base, base, 0, 1));
        AIVERSE_TEST_CHECK(giValidateGpuBvh(b).valid);
        b.triangles[0].b.x = up(base, 2);
        AIVERSE_TEST_CHECK(!giValidateGpuBvh(b).valid);
    }

    // Internal node: child AABB escaping its parent at a large coordinate is
    // rejected with the child-escape diagnostic.
    GiGpuBvh tree;
    tree.triangles.push_back(tri(50000000.f, 50000004.f));
    tree.triangles.push_back(tri(50000016.f, 50000032.f));
    tree.nodes.push_back(inner(50000000.f, 50000032.f, 1, 2));
    tree.nodes.push_back(leaf(50000000.f, 50000004.f, 0, 1));
    tree.nodes.push_back(leaf(50000016.f, 50000032.f, 1, 1));
    AIVERSE_TEST_CHECK(giValidateGpuBvh(tree).valid);
    tree.nodes[0].hi.x = 50000016.f; // right child escapes by 16 units (4 ULP)
    const auto esc = giValidateGpuBvh(tree);
    AIVERSE_TEST_CHECK(!esc.valid);
    AIVERSE_TEST_CHECK(esc.error != nullptr);

    // Structural rejections still apply.
    GiGpuBvh cycle;
    cycle.triangles.push_back(tri(0.f, 1.f));
    cycle.nodes.push_back(inner(0.f, 1.f, 0, UINT32_MAX));
    AIVERSE_TEST_CHECK(!giValidateGpuBvh(cycle).valid);
    GiGpuBvh badRange = simple;
    badRange.nodes[0].meta[2] = 5;
    AIVERSE_TEST_CHECK(!giValidateGpuBvh(badRange).valid);
    GiGpuBvh nan = simple;
    nan.triangles[0].a.y = std::numeric_limits<float>::quiet_NaN();
    AIVERSE_TEST_CHECK(!giValidateGpuBvh(nan).valid);

    std::puts("gi_gpu_bvh_validator: OK");
    return 0;
}
