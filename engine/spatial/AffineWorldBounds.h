#pragma once
#include "GpuQueryTypes.h"
#include <cmath>
#include <limits>

namespace aiverse::spatial {

// Column-major affine matrix. Diagnostic world-space envelope only:
// does not certify equivalence to a separately rounded object-to-clip
// multiplication. The caller must establish that contract separately.
// Preserve out on failure; reject projective and nonfinite transforms.
inline bool affineWorldBounds(const GpuBounds& local, const float (&m)[16],
                              GpuBounds& out) {
    if (!validGpuBounds(local)) return false;
    for (float v : m) if (!std::isfinite(v)) return false;
    if (m[3]!=0.f || m[7]!=0.f || m[11]!=0.f || m[15]!=1.f) return false;
    GpuBounds result{};
    for (size_t r=0;r<3;++r) {
        double low=m[12+r], high=low, magnitude=std::abs(low);
        for (size_t a=0;a<3;++a) {
            const double x=double(m[a*4+r])*local.lo[a];
            const double y=double(m[a*4+r])*local.hi[a];
            low+=x<y?x:y;
            high+=x>y?x:y;
            magnitude+=std::abs(x)>std::abs(y)?std::abs(x):std::abs(y);
        }
        // Relative guard based on absolute terms, not the possibly
        // cancelled result. Outward rounding also covers float conversion.
        const double pad=magnitude*8.0*std::numeric_limits<float>::epsilon()
                        +std::numeric_limits<float>::min();
        low-=pad; high+=pad;
        if (!(low>=-kGpuCoordinateLimit && high<=kGpuCoordinateLimit)) return false;
        result.lo[r]=std::nextafter(float(low),-std::numeric_limits<float>::infinity());
        result.hi[r]=std::nextafter(float(high),std::numeric_limits<float>::infinity());
    }
    if (!validGpuBounds(result)) return false;
    out=result;
    return true;
}

} // namespace aiverse::spatial
