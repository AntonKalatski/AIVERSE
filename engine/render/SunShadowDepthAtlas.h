// Directional-light adapter of the shared virtual shadow depth atlas.
#pragma once
#include "SunShadowClipmap.h"
#include "VirtualShadowDepthAtlas.h"

namespace aiverse::render {
inline constexpr int kSunVsmMaxPhysicalPages=kVirtualShadowMaxPhysicalPages;
using SunVsmAtlasLayout=VirtualShadowAtlasLayout;
using SunVsmCasterChange=VirtualShadowCasterChange<SunVsmBounds>;
using SunVsmRasterPage=VirtualShadowRasterPage<SunVsmPage,SunVsmBounds>;
using SunVsmDepthBinding=VirtualShadowDepthBinding<SunVsmFrame>;
using SunVsmDepthStats=VirtualShadowDepthStats;

inline SunVsmBounds sunVsmRasterBounds(SunVsmPage page) {
    if (!page.valid()) return {1,1,0,0};
    const double s = sunVsmPageSpan(page.level);
    return {double(page.x)*s, double(page.y)*s,
            double(page.x+1)*s, double(page.y+1)*s};
}

struct SunVsmDepthPolicy : SunVsmPagePolicy {
    static SunVsmBounds rasterBounds(SunVsmPage page){return sunVsmRasterBounds(page);}
};
using SunShadowDepthAtlas=VirtualShadowDepthAtlas<SunVsmDepthPolicy>;
inline constexpr size_t kSunVsmTableBytes=SunShadowDepthAtlas::tableBytes;

// Never publish one domain as the complete combined shadow. Both tables
// must belong to this fence, same light basis, depth interval and windows.
inline SunVsmDepthBinding sunVsmPairDepthBindings(SunVsmDepthBinding a,const SunVsmDepthBinding& b){
    if(!a.valid()||!b.valid()||a.split()||b.split()||a.frameFence!=b.frameFence||
       a.frame.spaceRevision!=b.frame.spaceRevision||a.renderTargetFlipY!=b.renderTargetFlipY||
       a.layout.capacity!=b.layout.capacity||a.layout.columns!=b.layout.columns||
       a.layout.rows!=b.layout.rows||a.atlas.id==b.atlas.id||a.table.id==b.table.id)return {};
    for(int l=0;l<kSunVsmLevels;++l){
        const auto x=a.frame.windows[size_t(l)],y=b.frame.windows[size_t(l)];
        if(x.minX!=y.minX||x.minY!=y.minY)return {};
    }
    a.dynamicAtlas=b.atlas;a.dynamicTable=b.table;return a;
}
} // namespace aiverse::render
