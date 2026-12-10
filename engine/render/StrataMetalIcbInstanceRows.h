#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace aiverse::render::strata {

// Existing renderer instance ABI: nine float4 rows, first four are the
// object-to-world matrix. The renderer owns the remaining fields.
using MetalIcbInstanceRow=std::array<float,36>;
struct MetalIcbInstanceRows {
    static constexpr uint32_t kMaxSlots=256;
    std::array<uint32_t,kMaxSlots> sourceSlots{};
    std::array<float,kMaxSlots*36> rows{};
    uint32_t count=0;
};
inline bool repeatMetalIcbInstanceRow(const MetalIcbInstanceRow& row,
    const float (&world)[16],uint32_t count,MetalIcbInstanceRows& out){
    if(count<2||count>MetalIcbInstanceRows::kMaxSlots||
       std::memcmp(row.data(),world,sizeof(world)))return false;
    for(float v:row)if(!std::isfinite(v))return false;
    // The existing encoder chooses baseInstance=tid; it does not consume
    // firstInstance from the GPU argument. Every slot gets the same row.
    for(uint32_t i=0;i<count;++i){
        out.sourceSlots[i]=i;
        std::memcpy(out.rows.data()+size_t(i)*row.size(),row.data(),sizeof(row));
    }
    out.count=count;return true;
}
} // namespace aiverse::render::strata
