#pragma once
// Whether a pipeline bind may skip its draws while the program's build is still pending instead of waiting
// for the driver. Only the GL device with deferred builds and KHR_parallel_shader_compile skips; the rule is
// kept here, without GL types, so it is testable without a GPU.
//
// Never skipped:
// - a shader made with ShaderDesc::requireLinkedProgram (linked at creation; its HDR variant keeps the flag),
// - any bind inside a pass made with PassDesc / RenderTargetPassDesc::requireLinkedPrograms: a pass that draws
//   once into a texture it keeps (capture, bake, cached field) would otherwise stay empty for good,
// - with AIVERSE_BLOCKING_SHADERS set (the waiting bind of earlier builds).
//
// programDeleteMustWait: with background builds a program that is released while other programs still link is
// kept and deleted at the first beginFrame with no program linking (or once the context is lost).

namespace aiverse::gfx {

struct PendingProgramBindState {
    bool deferredBuild = false;        // Device::setDeferredShaderBuild(true)
    bool parallelCompile = false;      // KHR_parallel_shader_compile: the driver builds in the background
    bool blockingBinds = false;        // AIVERSE_BLOCKING_SHADERS
    bool shaderRequiresLinked = false; // ShaderDesc::requireLinkedProgram (also on its HDR variant)
    bool passRequiresLinked = false;   // PassDesc / RenderTargetPassDesc::requireLinkedPrograms of the open pass
};

constexpr bool bindMaySkipPendingProgram(const PendingProgramBindState& s) {
    return s.deferredBuild && s.parallelCompile && !s.blockingBinds && !s.shaderRequiresLinked &&
           !s.passRequiresLinked;
}

struct PendingProgramDeleteState {
    bool deferredBuild = false;   // Device::setDeferredShaderBuild(true)
    bool parallelCompile = false; // KHR_parallel_shader_compile: the driver builds in the background
    bool contextLost = false;     // names of a lost context are gone; nothing to wait for
    unsigned linkingShaders = 0;  // shaders of the device still in state Linking
};

constexpr bool programDeleteMustWait(const PendingProgramDeleteState& s) {
    return s.deferredBuild && s.parallelCompile && !s.contextLost && s.linkingShaders > 0;
}

// Count only new blocking links in a loading scope. Already ready/failed
// programs and strict one-shot passes retain their original semantics.
struct LoadingShaderLinkBudget {
    bool active=false;
    unsigned remaining=0;
    constexpr void begin(unsigned links){active=true;remaining=links;}
    constexpr void end(){active=false;remaining=0;}
    constexpr bool admit(bool unresolved,bool strict){
        if(!active||!unresolved||strict)return true;
        if(!remaining)return false;
        --remaining;return true;
    }
};
constexpr bool needsSlicedLoadingShaderWarmup(bool web,bool deferred,bool parallel,bool blocking){
    return web&&deferred&&!parallel&&!blocking;
}

} // namespace aiverse::gfx
