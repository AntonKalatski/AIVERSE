#pragma once
#include <cstdint>
#include <array>
#include <cstddef>
#include <string_view>

namespace aiverse::render {
// An explicit per-item role, independent of frustum reculling. Ordinary
// items retain all existing visibility, material and shadow-batch tests.
// Deliberate per-submission experiment; ordinary coarse routing remains
// conventional. No production host opts into this directional permission.
enum class SunVsmCoarseReceiverMode : uint8_t { Conventional, DiagnosticDirectional };

enum class SunVsmResidentSelection : uint8_t {
    ExactOnly, PreferCoarseConventional, PreferCoarseDirectional
};
struct SunVsmResidentBenchmarkPolicy {
    SunVsmResidentSelection selection=SunVsmResidentSelection::ExactOnly;
    float errorPixels=1.f;
    bool refused=false;
};
// Pure host policy. The existing fixed-terrain/checked/resident gates and
// an additional explicit experimental gate must all hold. Invalid input
// retains the exact lane, never enables coarse by accident. Discrete
// pixel thresholds keep benchmark A/B configurations reproducible.
constexpr SunVsmResidentBenchmarkPolicy sunVsmResidentBenchmarkPolicy(
        bool fixedTerrain,bool checked,bool resident,bool experiment,
        std::string_view mode,std::string_view pixels) noexcept {
    SunVsmResidentBenchmarkPolicy result;
    if(mode.empty()||mode=="exact"||mode=="off")return result;
    if(!fixedTerrain||!checked||!resident||!experiment||
       (mode!="conventional"&&mode!="directional")){
        result.refused=true;return result;
    }
    if(pixels.empty()||pixels=="1")result.errorPixels=1.f;
    else if(pixels=="2")result.errorPixels=2.f;
    else if(pixels=="4")result.errorPixels=4.f;
    else if(pixels=="8")result.errorPixels=8.f;
    else if(pixels=="16")result.errorPixels=16.f;
    else if(pixels=="32")result.errorPixels=32.f;
    else if(pixels=="64")result.errorPixels=64.f;
    else{result.refused=true;return result;}
    result.selection=mode=="directional"?SunVsmResidentSelection::PreferCoarseDirectional:
        SunVsmResidentSelection::PreferCoarseConventional;
    return result;
}
constexpr const char* sunVsmResidentSelectionName(SunVsmResidentSelection selection) noexcept {
    switch(selection){
    case SunVsmResidentSelection::ExactOnly:return "exact";
    case SunVsmResidentSelection::PreferCoarseConventional:return "coarse-conventional";
    case SunVsmResidentSelection::PreferCoarseDirectional:return "coarse-directional";
    }
    return "invalid";
}

enum class SunVsmResidentRasterRole : uint8_t {
    Ordinary,
    OriginalShadowAndAuxiliary,
    CameraReceiver
};

// Phase 0 owns all conventional shadow views. The original also owns
// explicitly non-main colour views (reflection/probe); its shadow batch
// still cannot become a colour draw. Main-camera material/surface capture
// replays the same receiver as main colour, not the original geometry.
constexpr bool sunVsmResidentRasterAllowed(SunVsmResidentRasterRole role,
        int phase,bool mainView,bool auxiliary,bool primaryReceiverCapture) noexcept {
    switch(role){
    case SunVsmResidentRasterRole::Ordinary: return true;
    case SunVsmResidentRasterRole::OriginalShadowAndAuxiliary:
        return phase==0 || (phase==1 && !mainView && auxiliary);
    case SunVsmResidentRasterRole::CameraReceiver:
        return phase==1 && mainView && (!auxiliary || primaryReceiverCapture);
    }
    return false;
}
// Diagnostic direct indexed submission buckets, not GPU timing or pixel
// coverage. The flags identify the actual renderer pass, not a second view.
enum class SunVsmResidentRasterPass : uint8_t {
    SunNear, SunFar, Spot, ProbeShadow, WaterReflection, PlanarMirror,
    ProbeColour, Camera, MaterialReceiver, SurfaceReceiver, Count
};
constexpr SunVsmResidentRasterPass sunVsmResidentRasterPass(
        int phase,bool mainView,bool auxiliary,bool far,bool probe,
        bool mirror,bool material,bool surface) noexcept {
    using P=SunVsmResidentRasterPass;
    if(phase==0)return probe?P::ProbeShadow:far?P::SunFar:auxiliary?P::Spot:P::SunNear;
    if(phase!=1)return P::Count;
    if(!mainView)return probe?P::ProbeColour:mirror?P::PlanarMirror:P::WaterReflection;
    if(material)return P::MaterialReceiver;
    if(surface)return P::SurfaceReceiver;
    return auxiliary?P::Count:P::Camera;
}
struct SunVsmResidentRasterStats {
    static constexpr std::size_t kPasses=static_cast<std::size_t>(SunVsmResidentRasterPass::Count);
    std::array<uint64_t,kPasses> originalTriangles{},receiverTriangles{};
    uint64_t checkedDrawFailures=0,unexpectedPasses=0;
    void record(SunVsmResidentRasterRole role,SunVsmResidentRasterPass pass,uint64_t triangles) noexcept {
        if(role==SunVsmResidentRasterRole::Ordinary)return;
        const auto n=static_cast<std::size_t>(pass);
        if(n>=kPasses){++unexpectedPasses;return;}
        (role==SunVsmResidentRasterRole::OriginalShadowAndAuxiliary?
            originalTriangles:receiverTriangles)[n]+=triangles;
    }
};
} // namespace aiverse::render
