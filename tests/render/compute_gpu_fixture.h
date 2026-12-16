#pragma once
#include "compute_gpu_noise_fixture.h"
#include "compute_gpu_grid_fixture.h"
#include "compute_gpu_bc_fixture.h"
#include "compute_gpu_gen_fixture.h"
#include "compute_gpu_bake_fixture.h"
#include "compute_gpu_vision_fixture.h"
#include "compute_gpu_cave_fixture.h"
#include "compute_gpu_modeling_fixture.h"
#include "compute_gpu_modeling_bake_fixture.h"
#include "compute_gpu_terrain_brush_fixture.h"
#include "compute_gpu_modeling_image_fixture.h"
#include "compute_gpu_fx_fixture.h"
#include "compute_gpu_video_fixture.h"
#include "compute_gpu_speech_fixture.h"
#include "compute_gpu_audio_fixture.h"
#include "compute_gpu_neural_fixture.h"
#include "compute_gpu_destruction_fixture.h"
#include "compute_gpu_sculpt_fixture.h"
#include "compute_gpu_modeling_joints_fixture.h"

// GPU twins of engine/library compute algorithms outside SPATIUM and NAV.
// Each fixture compares bit for bit with the CPU reference, except the named
// tolerance-verified exemptions (baked output: BC mips, SDF bake; cave mesh geometry; modeling volume field, texture bake; terrain brushes;
// SpectraFX particle evolution, presentation-only float; VOCE speech renderer, presentation audio; audio note render; SYNAPSE float neural kernels; voice denoise gains)
// and the float-mode LIQUA substep (tolerance; the deterministic mode is bit for bit), and dynamic bounced GI
// (presentation, half-precision atlas; tolerance).
#include "compute_gpu_voice_fixture.h"
#include "compute_gpu_liqua_fixture.h"
#include "compute_gpu_gi_fixture.h"
namespace aiverse::computegpu::test {
inline int run(gfx::Device& d, int argc, char** argv){
    try{
        if (argc != 1) {
            if (argc != 2 || std::strcmp(argv[1], "--liqua-5") != 0) {
                std::cerr << "expected no arguments or --liqua-5\n";
                return 2;
            }
            require(spatial::gpuKernelSupported(d,4), "LIQUA needs four storage buffers", d);
            runLiqua5(d);
            const auto api = d.info().backend;
            const char* name = api == gfx::Backend::Vulkan ? "vulkan" :
                               api == gfx::Backend::GLES3 ? "gles" :
                               api == gfx::Backend::Metal ? "metal" : "unknown";
            std::cout << "COMPUTE GPU liqua-5 PASS " << name << '\n';
            return 0;
        }
        runNoise(d);
        runGridFields(d);
        runBc(d);
        runGen(d);
        runBakeSdf(d);
        runVision(d);
        runCaves(d);
        runModelingSdf(d);
        runModelingBake(d);
        runTerrainBrush(d);
        runModelingImage(d);
        runFxEvolution(d);
        runVideoColor(d);
        runSpeech(d);
        runAudioNotes(d);
        runNeural(d);
        runDestruction(d);
        runVoiceDenoise(d);
        runLiqua(d);
        runModelingSculpt(d);
        runModelingJoints(d);
        runGi(d);
    }catch(const std::exception& e){
        std::cout<<"COMPUTE GPU FAIL: "<<e.what()<<'\n';
        return 1;
    }
    std::cout<<"COMPUTE GPU twins PASS\n";
    return 0;
}
} // namespace aiverse::computegpu::test
