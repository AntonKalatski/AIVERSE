// Current-submission provenance is independent of persistent content identity.
// An owner can reproduce identical deformation bytes on subsequent frames;
// those frames must still publish their own valid fence before using VSM.
#pragma once
#include "Renderer3D.h"

namespace aiverse::render {
inline bool sunVsmVertexStreamFrameCurrent(const gfx::Device& dev,const ModelDraw& d,
        bool requireOwner=false){
    if(!d.sunVsmVertexStreamFrame&&!d.sunVsmVertexStreamFence)return !requireOwner;
    if(!d.model||d.sunVsmVertexStreamGeometryRevision!=d.model->geometryRevision)return false;
    if(d.sunVsmAnimationRevision){
        if(!d.nodeWorld||!d.sunVsmVertexStreamSkinPose||
           d.nodeWorld->size()!=d.sunVsmVertexStreamSkinPose->size())return false;
        for(size_t i=0;i<d.nodeWorld->size();++i)
            for(size_t j=0;j<16;++j)
                if((*d.nodeWorld)[i].m[j]!=(*d.sunVsmVertexStreamSkinPose)[i].m[j])return false;
    }else if(d.sunVsmVertexStreamSkinPose)return false;
    return d.sunVsmVertexStreamFrame&&d.sunVsmVertexStreamFence&&dev.gpuHealthy()&&
        d.sunVsmVertexStreamFrame==dev.frameSerial()&&
        d.sunVsmVertexStreamFence==dev.gpuSubmissionFence();
}
} // namespace aiverse::render
