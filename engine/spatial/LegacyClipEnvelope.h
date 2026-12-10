#pragma once
#include "AffineWorldBounds.h"
#include <algorithm>
#include <span>

namespace aiverse::spatial {

struct LegacyClipInstance {
    GpuBounds local{};
    float objectToWorld[16]{};
};

// Diagnostic helper: widen each inward plane using the maximum absolute
// terms of the two legacy matrix products across the entire instance set.
// No normalization (avoids division by tiny normals). Reject degenerate
// planes and excessive magnitudes instead of silently tightening clipping.
// Assumes ordinary IEEE float arithmetic, including FMA or separate ops;
// native shader parity is required before this becomes a dispatch certificate.
inline bool legacyClipEnvelope(const float (&vp)[16],
    std::span<const LegacyClipInstance> instances, GpuQueryParams& out) {
    if (instances.empty() || instances.size()>4096) return false;
    for (float x:vp) if (!std::isfinite(x) || std::abs(x)>1e15f) return false;
    double rowMagnitude[4]{};
    double worldMagnitude[3]{};
    for (const auto& instance:instances) {
        GpuBounds world;
        if (!affineWorldBounds(instance.local,instance.objectToWorld,world)) return false;
        for (size_t a=0;a<3;++a)
            worldMagnitude[a]=std::max(worldMagnitude[a],
                double(std::max(std::abs(world.lo[a]),std::abs(world.hi[a]))));
        for (size_t r=0;r<4;++r) {
            double total=0;
            for (size_t c=0;c<4;++c) {
                double coefficient=0;
                for (size_t k=0;k<4;++k)
                    coefficient+=std::abs(double(vp[k*4+r])*instance.objectToWorld[c*4+k]);
                const double extent=c==3?1.0:double(std::max(
                    std::abs(instance.local.lo[c]),std::abs(instance.local.hi[c])));
                total+=coefficient*extent;
                // Reject even intermediate coefficient overflow in legacy multiplication.
                if (coefficient>1e30) return false;
            }
            if (total>1e30) return false;
            rowMagnitude[r]=std::max(rowMagnitude[r],total);
        }
    }
    GpuQueryParams result{};
    result.info={uint32_t(instances.size()),uint32_t(QueryMode::Frustum),6,0};
    for (size_t plane=0;plane<6;++plane) {
        const size_t axis=plane/2;
        const double sign=plane%2?-1.0:1.0;
        double rounding=0;
        for (size_t c=0;c<3;++c) {
            const double exact=double(vp[c*4+3])+sign*vp[c*4+axis];
            result.planes[plane][c]=float(exact);
            rounding+=std::abs(double(result.planes[plane][c])-exact)*worldMagnitude[c];
        }
        const double offset=double(vp[15])+sign*vp[12+axis];
        const double guard=(rowMagnitude[3]+rowMagnitude[axis])*
            (64.0*std::numeric_limits<float>::epsilon())+rounding+1e-6;
        const double widened=offset+guard;
        if (!(std::abs(widened)<=kGpuCoordinateLimit)) return false;
        result.planes[plane][3]=std::nextafter(float(widened),
            std::numeric_limits<float>::infinity());
    }
    if (!validGpuQuery(result)) return false;
    out=result;
    return true;
}

} // namespace aiverse::spatial
