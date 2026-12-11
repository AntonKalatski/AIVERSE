#pragma once
// Thin compatibility facade forwarding to the decomposed Schism render asset modules:
//   - ProceduralPbrTextureUtil.h : deterministic PBR noise, normal/tangent & upload helpers
//   - SchismMaterialBank.h       : single-upload shared PBR texture & material bank (~85% VRAM savings)
//   - OrganicGoreMeshes.h        : organic, mech, and spider gore/decal/stump meshes
//   - ArchetypeRigBuilders.h     : Combat Mech, 8-Legged Spider & destructible Glass/Wall SplitMesh builders
//   - FractureMeshAdapter.h      : SplitMesh/ShardOutput -> packed render::Model + fenced GPU retirement

#include "ArchetypeRigBuilders.h"
#include "FractureMeshAdapter.h"
#include "OrganicGoreMeshes.h"
#include "ProceduralPbrTextureUtil.h"
#include "SchismMaterialBank.h"

namespace aiverse::demo::anatomy_fps {

struct GoreAssetSet final : OrganicGoreMeshSet {
    SchismMaterialBank materialBank;

    void init(gfx::Device& device) {
        materialBank.init(device);
        OrganicGoreMeshSet::init(device, materialBank);
    }

    void shutdown(gfx::Device& device) {
        // Release all models borrowing bank textures first, then free bank-owned GPU textures.
        OrganicGoreMeshSet::shutdown(device);
        materialBank.shutdown(device);
    }
};

} // namespace aiverse::demo::anatomy_fps
