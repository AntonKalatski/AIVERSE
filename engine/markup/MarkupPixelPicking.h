#pragma once
#include "MarkupSession.h"
#include "engine/spatial/SpatialPredicates.h"
#include "engine/spatial/IntegerCellRange.h"
#include "MarkupPixelIdentity.h"
#include <map>
#include <span>

namespace aiverse::markup {

struct PixelHit {
    PixelOwner owner;
    std::uint64_t pixels{}, depthPixels{};
    float minDepth=1.f,maxDepth=0.f;
};
struct RegionPixelReport {
    enum class Shape { Box, Ellipse, Polygon, ArrowTip, OpenPenBounds };
    Shape shape=Shape::Box;
    std::uint64_t pixels{}, nonEcs{}, unresolved{};
    bool budgetExceeded=false, invalidToken=false;
    std::vector<PixelHit> hits;
};

// Closed freehand is evaluated using even-odd polygon coverage. Open marks
// use their bounds, explicitly labeled; arrows sample a 5-pixel tip disk.
// The caller shares a work budget across regions. A failed budget never
// returns partial hits that could be mistaken for a complete selection.
inline std::optional<RegionPixelReport> inspectPixelRegion(
        const PixelOwnership& map,FrameKey frame,const Stroke& stroke,std::uint64_t& budget,
        PixelOwnerDomain expected=PixelOwnerDomain::RuntimeEcs) {
    if(!validPixelOwnership(map,frame,expected)||stroke.points.size()<2||
       stroke.points.size()>Session::MaxPoints ||
       (stroke.tool!=Tool::Pen && stroke.points.size()!=2)) return {};
    auto b=bounds(stroke);
    if(!b || (b->left==b->right && b->top==b->bottom)) return {};
    const double w=frame.width,h=frame.height;
    RegionPixelReport result;
    using Shape=RegionPixelReport::Shape;
    const auto first=stroke.points.front(),last=stroke.points.back();
    switch(stroke.tool) {
    case Tool::Rectangle:result.shape=Shape::Box;break;
    case Tool::Ellipse:result.shape=Shape::Ellipse;break;
    case Tool::Arrow:
        result.shape=Shape::ArrowTip;
        *b={float(std::max(0.,last.x-5./w)),float(std::max(0.,last.y-5./h)),
            float(std::min(1.,last.x+5./w)),float(std::min(1.,last.y+5./h))};
        break;
    case Tool::Pen:
        result.shape=stroke.points.size()>=3 &&
            std::hypot((first.x-last.x)*w,(first.y-last.y)*h)<=8.
            ?Shape::Polygon:Shape::OpenPenBounds;
        if(result.shape==Shape::OpenPenBounds) {
            b->left=float(std::max(0.,b->left-2./w));b->right=float(std::min(1.,b->right+2./w));
            b->top=float(std::max(0.,b->top-2./h));b->bottom=float(std::min(1.,b->bottom+2./h));
        }
        break;
    default:return {};
    }
    const int x0=std::clamp(int(std::floor(b->left*w)),0,int(frame.width));
    const int y0=std::clamp(int(std::floor(b->top*h)),0,int(frame.height));
    const int x1=std::clamp(int(std::ceil(b->right*w)),0,int(frame.width));
    const int y1=std::clamp(int(std::ceil(b->bottom*h)),0,int(frame.height));
    const auto work=std::uint64_t(x1-x0)*std::uint64_t(y1-y0)*
        (result.shape==Shape::Polygon?stroke.points.size():1);
    if(work>budget) {result.budgetExceeded=true;return result;}
    budget-=work;
    const auto contains=[&](double x,double y) {
        if(result.shape==Shape::ArrowTip)
            return std::hypot((x-last.x)*w,(y-last.y)*h)<=5.;
        if(result.shape==Shape::Ellipse) {
            const double rx=(b->right-b->left)*.5,ry=(b->bottom-b->top)*.5;
            if(rx<=0||ry<=0)return false;
            const double u=(x-(b->left+b->right)*.5)/rx,v=(y-(b->top+b->bottom)*.5)/ry;
            return u*u+v*v<=1.;
        }
        if(result.shape==Shape::Polygon)
            return aiverse::spatial::evenOddContains(stroke.points,x,y);
        return x>=b->left && x<=b->right && y>=b->top && y<=b->bottom;
    };
    std::map<PixelOwner,PixelHit> hits;
    if(x0<x1&&y0<y1)aiverse::spatial::visitCellRange(
        std::array<int64_t,2>{x0,y0},std::array<int64_t,2>{x1-1,y1-1},
        [&](const auto& cell){
        const int64_t x=cell[0],y=cell[1];
        if(!contains((double(x)+.5)/w,(double(y)+.5)/h))return;
        ++result.pixels;
        const auto i=std::size_t(y)*frame.width+std::size_t(x);
        const auto token=pixelToken(map.rgba.data()+i*4);
        if(token==0){++result.nonEcs;return;}
        if(token==UINT32_MAX){++result.unresolved;return;}
        if(token>map.owners.size()){++result.unresolved;result.invalidToken=true;return;}
        const auto owner=map.owners[token-1];
        auto& hit=hits[owner];hit.owner=owner;++hit.pixels;
        if(!map.depth.empty()) {
            const float d=map.depth[i];
            if(std::isfinite(d)&&d>=0&&d<=1) {
                ++hit.depthPixels;hit.minDepth=std::min(hit.minDepth,d);
                hit.maxDepth=std::max(hit.maxDepth,d);
            }
        }
    });
    if(result.invalidToken){result.hits.clear();return result;}
    for(const auto& item:hits)result.hits.push_back(item.second);
    std::sort(result.hits.begin(),result.hits.end(),[](const auto& a,const auto& b){
        return a.pixels!=b.pixels?a.pixels>b.pixels:a.owner<b.owner;
    });
    return result;
}

inline std::optional<std::string> pixelOwnershipReport(const Annotation& a,const PixelOwnership& map) {
    if(!validPixelOwnership(map,a.frame)||a.strokes.empty()||a.strokes.size()>Session::MaxStrokes)return {};
    std::ostringstream out;out.imbue(std::locale::classic());out<<std::fixed<<std::setprecision(6);
    out<<"\nGPU pixel ownership (renderer-declared coverage: "
       <<(map.coverage==PixelCoverage::Complete?"complete":map.coverage==PixelCoverage::OpaqueOnly?"opaque only":"partial")
       <<"). Native depth values are device [0,1], not metres.\n";
    std::uint64_t budget=64000000;
    std::size_t emitted=0;
    for(std::size_t i=0;i<a.strokes.size();++i) {
        const auto report=inspectPixelRegion(map,a.frame,a.strokes[i],budget);
        if(!report)return {};
        out<<"Region "<<i+1<<" GPU: ";
        if(report->budgetExceeded){out<<"unavailable (work limit)\n";continue;}
        if(report->invalidToken){out<<"unavailable (invalid owner token)\n";continue;}
        using Shape=RegionPixelReport::Shape;
        const char* shape=report->shape==Shape::Polygon?"closed freehand":
            report->shape==Shape::ArrowTip?"arrow tip":
            report->shape==Shape::Ellipse?"ellipse":
            report->shape==Shape::OpenPenBounds?"open pen bounds":"rectangle";
        out<<shape<<", pixels="<<report->pixels<<", nonECS="<<report->nonEcs
           <<", unresolved="<<report->unresolved<<"\n";
        if(report->hits.empty())out<<"  no resolved ECS pixel owners\n";
        std::size_t count=0;
        for(const auto& hit:report->hits) {
            if(count>=32||emitted>=128){out<<"  owner list truncated\n";break;}
            ++count;++emitted;
            out<<"  world="<<hit.owner.world<<" entity="<<hit.owner.entity
               <<" index="<<std::uint32_t(hit.owner.entity)<<" generation="<<std::uint32_t(hit.owner.entity>>32)
               <<" pixels="<<hit.pixels;
            if(hit.depthPixels)out<<" depth01=["<<hit.minDepth<<","<<hit.maxDepth<<"] depthSamples="<<hit.depthPixels;
            if(map.draws.size()==map.owners.size()) {
                std::uint64_t draws=0;
                for(std::size_t k=0;k<map.owners.size();++k)if(map.owners[k]==hit.owner)draws+=map.draws[k];
                out<<" opaqueDraws="<<draws;
            }
            out<<"\n";
        }
    }
    return out.str();
}
} // namespace aiverse::markup
