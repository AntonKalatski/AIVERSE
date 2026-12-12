#pragma once
#include "PortalVisibility.h"
#include "engine/core/HashPrimitives.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Precomputed potentially visible sets (SPATIUM stage 44) for static
// cell/portal graphs: the offline counterpart of PortalGraph's runtime walk.
// The same cells and portals feed both (makePortalGraph).
//
// Algorithm (from-region, conservative): for every source cell A, a
// depth-first walk over simple portal paths A -P1-> C1 -P2-> C2 ... Every
// line from A into C_k crosses P1, P2, ..., P_k in that order. Cells one and
// two portals away are always marked. From three portals on, the walk keeps
// a source polygon S (part of P1) and a pass polygon Q (clipped previous
// portal) and clips the next target T by
//   - every separating plane of (S,Q) (through an edge of one polygon and a
//     vertex of the other, S strictly on one side, Q on the other), keeping
//     Q's side: points of T on the other side cannot lie on a line that
//     passes S first and Q next (the anti-penumbra), and
//   - Q's plane, keeping the side away from S.
// If the clipped target is empty the branch stops. Otherwise the target cell
// is marked, S is narrowed with the separating planes of (T',Q) and the walk
// continues with (S', T'). Clipping only ever removes points that no line
// through the whole portal sequence can reach, and walls inside cells only
// block further, so every truly visible pair is marked (conservative).
// Floating point: plane tests use a tolerance of tolerance*scale and clips
// keep a slack of slack*scale on the kept side (scale = largest coordinate
// magnitude), so rounding widens and never narrows. Degenerate cases
// (coplanar polygons, no separating plane) skip the clip. Cells must be
// convex: then a straight line visits each cell at most once and simple
// paths suffice. A per-source visit budget or the depth cap, if exhausted,
// marks every cell reachable from that source (still conservative). The
// result is made symmetric (a sees b iff b sees a) by OR.
//
// Storage: one row of ceil(cells/32) uint32 words per cell. The versioned
// flat format is [magic, version, cells, wordsPerRow, flags, checksum, rows].
struct PvsPortal {
    uint32_t a=0,b=0;
    std::vector<PortalGraph::Vec3> polygon;   // convex, planar, >= 3 vertices
};
struct PvsBuildOptions {
    std::size_t visitBudgetPerCell=1u<<20;
    uint32_t maxDepth=256;
    double tolerance=1e-9;   // relative plane-side tolerance
    double slack=1e-6;       // relative clip slack (kept side widened)
};
struct PvsBuildStats {
    std::size_t visits=0,clippedAway=0,budgetExhaustedCells=0;
};
enum class PvsLoadError {None,TooShort,BadMagic,BadVersion,BadHeader,SizeMismatch,BadPadding,BadChecksum,NotReflexive,NotSymmetric};

inline PortalGraph makePortalGraph(uint32_t cells,const std::vector<PvsPortal>& portals){
    PortalGraph g(cells);
    for(const auto& p:portals)g.addPortal(p.a,p.b,p.polygon);
    return g;
}

class PotentiallyVisibleSet {
public:
    using Vec3=PortalGraph::Vec3;
    static constexpr uint32_t kMagic=0x31535650u;   // "PVS1" little-endian
    static constexpr uint32_t kVersion=1;
    static constexpr uint32_t kHeaderWords=6;
    static constexpr uint32_t kFlagSymmetric=1;

    PotentiallyVisibleSet()=default;

    static PotentiallyVisibleSet build(uint32_t cells,const std::vector<PvsPortal>& portals,
                                       const PvsBuildOptions& options={},PvsBuildStats* stats=nullptr){
        for(const auto& p:portals){
            if(p.a>=cells||p.b>=cells||p.a==p.b||p.polygon.size()<3)throw std::invalid_argument("invalid pvs portal");
            for(const auto& v:p.polygon)for(double x:v)if(!std::isfinite(x))throw std::invalid_argument("invalid pvs portal");
        }
        PotentiallyVisibleSet pvs;pvs.reset(cells);
        Builder b{cells,portals,options,{},0,0,{},{},{},0,false};
        b.byCell.resize(cells);
        for(uint32_t i=0;i<portals.size();++i){b.byCell[portals[i].a].push_back(i);b.byCell[portals[i].b].push_back(i);}
        double scale=1;
        for(const auto& p:portals)for(const auto& v:p.polygon)for(double x:v)scale=std::max(scale,std::fabs(x));
        b.tol=options.tolerance*scale;b.slack=options.slack*scale;
        PvsBuildStats st;
        for(uint32_t a=0;a<cells;++a){
            b.visible.assign(cells,0);b.onPath.assign(cells,0);b.visits=0;b.exhausted=false;
            b.run(a);
            if(b.exhausted){
                ++st.budgetExhaustedCells;
                std::vector<uint32_t> stack{a};b.visible.assign(cells,0);b.visible[a]=1;
                while(!stack.empty()){
                    const uint32_t c=stack.back();stack.pop_back();
                    for(uint32_t pi:b.byCell[c]){const uint32_t n=portals[pi].a==c?portals[pi].b:portals[pi].a;if(!b.visible[n]){b.visible[n]=1;stack.push_back(n);}}
                }
            }
            st.visits+=b.visits;
            for(uint32_t c=0;c<cells;++c)if(b.visible[c]){pvs.set(a,c);pvs.set(c,a);}
        }
        st.clippedAway=b.clippedAway;
        if(stats)*stats=st;
        return pvs;
    }

    uint32_t cellCount()const noexcept{return cells_;}
    uint32_t wordsPerRow()const noexcept{return words_;}
    bool visible(uint32_t a,uint32_t b)const{
        if(a>=cells_||b>=cells_)throw std::out_of_range("pvs cell");
        return bits_[std::size_t(a)*words_+(b>>5)]>>(b&31)&1u;
    }
    std::span<const uint32_t> row(uint32_t a)const{
        if(a>=cells_)throw std::out_of_range("pvs cell");
        return {bits_.data()+std::size_t(a)*words_,words_};
    }
    std::vector<uint32_t> visibleCells(uint32_t a)const{
        std::vector<uint32_t> out;
        for(uint32_t b=0;b<cells_;++b)if(visible(a,b))out.push_back(b);
        return out;
    }
    // Ordered pairs (a,b) marked visible, including a==b.
    std::size_t visiblePairCount()const noexcept{
        std::size_t n=0;for(uint32_t w:bits_)n+=std::size_t(std::popcount(w));return n;
    }
    std::size_t byteSize()const noexcept{return bits_.size()*sizeof(uint32_t);}

    std::vector<uint32_t> serialize()const{
        std::vector<uint32_t> out{kMagic,kVersion,cells_,words_,kFlagSymmetric,0};
        out.insert(out.end(),bits_.begin(),bits_.end());
        out[5]=checksum(out);
        return out;
    }
    std::vector<uint8_t> serializeBytes()const{
        const auto words=serialize();
        std::vector<uint8_t> out(words.size()*4);
        for(std::size_t i=0;i<words.size();++i)for(int k=0;k<4;++k)out[i*4+k]=uint8_t(words[i]>>(8*k));
        return out;
    }
    // Validates everything before touching `out`.
    static PvsLoadError load(std::span<const uint32_t> data,PotentiallyVisibleSet& out){
        if(data.size()<kHeaderWords)return PvsLoadError::TooShort;
        if(data[0]!=kMagic)return PvsLoadError::BadMagic;
        if(data[1]!=kVersion)return PvsLoadError::BadVersion;
        const uint32_t cells=data[2],words=data[3],flags=data[4];
        if(uint64_t(words)!=(uint64_t(cells)+31)/32||(flags&~kFlagSymmetric))return PvsLoadError::BadHeader;
        if(uint64_t(data.size())-kHeaderWords!=uint64_t(cells)*words)return PvsLoadError::SizeMismatch;
        if(checksum(data)!=data[5])return PvsLoadError::BadChecksum;
        const auto bits=data.subspan(kHeaderWords);
        const uint32_t tail=cells&31;
        if(tail)for(uint32_t a=0;a<cells;++a)if(bits[std::size_t(a)*words+words-1]>>tail)return PvsLoadError::BadPadding;
        for(uint32_t a=0;a<cells;++a)if(!(bits[std::size_t(a)*words+(a>>5)]>>(a&31)&1u))return PvsLoadError::NotReflexive;
        if(flags&kFlagSymmetric)
            for(uint32_t a=0;a<cells;++a)for(uint32_t b=a+1;b<cells;++b)
                if((bits[std::size_t(a)*words+(b>>5)]>>(b&31)&1u)!=(bits[std::size_t(b)*words+(a>>5)]>>(a&31)&1u))
                    return PvsLoadError::NotSymmetric;
        out.cells_=cells;out.words_=words;out.bits_.assign(bits.begin(),bits.end());
        return PvsLoadError::None;
    }
    static PvsLoadError loadBytes(std::span<const uint8_t> data,PotentiallyVisibleSet& out){
        if(data.size()%4)return PvsLoadError::SizeMismatch;
        std::vector<uint32_t> words(data.size()/4);
        for(std::size_t i=0;i<words.size();++i)
            words[i]=uint32_t(data[i*4])|uint32_t(data[i*4+1])<<8|uint32_t(data[i*4+2])<<16|uint32_t(data[i*4+3])<<24;
        return load(words,out);
    }
    friend bool operator==(const PotentiallyVisibleSet& a,const PotentiallyVisibleSet& b){
        return a.cells_==b.cells_&&a.bits_==b.bits_;
    }

private:
    uint32_t cells_=0,words_=0;
    std::vector<uint32_t> bits_;
    void reset(uint32_t cells){cells_=cells;words_=(cells+31)/32;bits_.assign(std::size_t(cells)*words_,0);}
    void set(uint32_t a,uint32_t b){bits_[std::size_t(a)*words_+(b>>5)]|=uint32_t(1)<<(b&31);}
    // FNV-1a over every word except the checksum slot.
    static uint32_t checksum(std::span<const uint32_t> data){
        uint32_t h=kFnv32Offset;
        for(std::size_t i=0;i<data.size();++i){
            if(i==5)continue;
            h=fnv1a32Le(h,data[i],4);
        }
        return h;
    }

    using Poly=std::vector<Vec3>;
    struct Plane {Vec3 n{};double d=0;};
    static double dot(const Vec3& a,const Vec3& b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
    static Vec3 sub(const Vec3& a,const Vec3& b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
    static Vec3 cross(const Vec3& a,const Vec3& b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
    static double eval(const Plane& p,const Vec3& v){return dot(p.n,v)+p.d;}
    // Keep eval >= -slack.
    static Poly clip(const Poly& poly,const Plane& p,double slack){
        Poly out;
        if(poly.empty())return out;
        out.reserve(poly.size()+2);
        for(std::size_t i=0;i<poly.size();++i){
            const Vec3& a=poly[i];const Vec3& b=poly[(i+1)%poly.size()];
            const double da=eval(p,a)+slack,db=eval(p,b)+slack;
            if(da>=0)out.push_back(a);
            if((da>=0)!=(db>=0)){
                const double t=da/(da-db);
                out.push_back({a[0]+(b[0]-a[0])*t,a[1]+(b[1]-a[1])*t,a[2]+(b[2]-a[2])*t});
            }
        }
        return out;
    }
    static bool unitPlane(const Vec3& n,const Vec3& through,Plane& out){
        const double len=std::sqrt(dot(n,n));
        if(!(len>0)||!std::isfinite(len))return false;
        out.n={n[0]/len,n[1]/len,n[2]/len};out.d=-dot(out.n,through);
        return true;
    }

    struct Builder {
        uint32_t cells;
        const std::vector<PvsPortal>& portals;
        const PvsBuildOptions& options;
        std::vector<std::vector<uint32_t>> byCell;
        double tol,slack;
        std::vector<uint8_t> visible,onPath;
        std::size_t visits=0;
        std::size_t clippedAway=0;
        bool exhausted=false;

        uint32_t other(uint32_t pi,uint32_t c)const{return portals[pi].a==c?portals[pi].b:portals[pi].a;}
        // Clip `target` by the separating planes of (from, pass), keeping
        // pass's side, then by pass's plane, keeping the side away from `from`.
        Poly clipAntiPenumbra(const Poly& from,const Poly& pass,Poly target)const{
            for(int family=0;family<2&&target.size()>=3;++family){
                const Poly& edges=family==0?from:pass;
                const Poly& verts=family==0?pass:from;
                for(std::size_t i=0;i<edges.size()&&target.size()>=3;++i){
                    const Vec3& e0=edges[i];const Vec3& e1=edges[(i+1)%edges.size()];
                    for(const Vec3& v:verts){
                        Plane p;
                        if(!unitPlane(cross(sub(e1,e0),sub(v,e0)),e0,p))continue;
                        double fMin=0,fMax=0,pMin=0,pMax=0;bool first=true;
                        for(const Vec3& x:from){const double f=eval(p,x);if(first){fMin=fMax=f;first=false;}else{fMin=std::min(fMin,f);fMax=std::max(fMax,f);}}
                        first=true;
                        for(const Vec3& x:pass){const double f=eval(p,x);if(first){pMin=pMax=f;first=false;}else{pMin=std::min(pMin,f);pMax=std::max(pMax,f);}}
                        if(fMax<=tol&&fMin<-tol&&pMin>=-tol&&pMax>tol){}      // from -, pass +
                        else if(fMin>=-tol&&fMax>tol&&pMax<=tol&&pMin<-tol){for(auto& c:p.n)c=-c;p.d=-p.d;}
                        else continue;
                        target=clip(target,p,slack);
                        if(target.size()<3)break;
                    }
                }
            }
            if(target.size()>=3&&pass.size()>=3){
                Plane q;
                // Newell normal: robust for clipped, nearly collinear corners.
                Vec3 nn{};
                for(std::size_t i=0;i<pass.size();++i){
                    const Vec3& u=pass[i];const Vec3& w=pass[(i+1)%pass.size()];
                    nn[0]+=(u[1]-w[1])*(u[2]+w[2]);nn[1]+=(u[2]-w[2])*(u[0]+w[0]);nn[2]+=(u[0]-w[0])*(u[1]+w[1]);
                }
                if(unitPlane(nn,pass[0],q)){
                    double fMin=0,fMax=0;bool first=true;
                    for(const Vec3& x:from){const double f=eval(q,x);if(first){fMin=fMax=f;first=false;}else{fMin=std::min(fMin,f);fMax=std::max(fMax,f);}}
                    // Keep the side of pass's plane that does not contain `from`.
                    if(fMin>=-tol&&fMax>tol){for(auto& c:q.n)c=-c;q.d=-q.d;target=clip(target,q,slack);}
                    else if(fMax<=tol&&fMin<-tol)target=clip(target,q,slack);
                }
            }
            return target;
        }
        void run(uint32_t a){
            visible[a]=1;onPath[a]=1;
            for(uint32_t p1:byCell[a]){
                const uint32_t c1=other(p1,a);
                if(onPath[c1])continue;
                visible[c1]=1;
                if(!tick(1))return;
                onPath[c1]=1;
                for(uint32_t p2:byCell[c1]){
                    const uint32_t c2=other(p2,c1);
                    if(onPath[c2])continue;
                    visible[c2]=1;
                    if(!tick(2)){onPath[c1]=0;return;}
                    onPath[c2]=1;
                    walk(c2,portals[p1].polygon,portals[p2].polygon,3);
                    onPath[c2]=0;
                    if(exhausted){onPath[c1]=0;return;}
                }
                onPath[c1]=0;
            }
            onPath[a]=0;
        }
        bool tick(uint32_t depth){
            if(++visits>options.visitBudgetPerCell||depth>options.maxDepth){exhausted=true;return false;}
            return true;
        }
        void walk(uint32_t cell,const Poly& source,const Poly& pass,uint32_t depth){
            for(uint32_t pt:byCell[cell]){
                const uint32_t next=other(pt,cell);
                if(onPath[next])continue;
                Poly target=clipAntiPenumbra(source,pass,portals[pt].polygon);
                if(target.size()<3){++clippedAway;continue;}
                visible[next]=1;
                if(!tick(depth)){return;}
                Poly narrowed=clipAntiPenumbra(target,pass,source);
                if(narrowed.size()<3)narrowed=source;   // keep conservative
                onPath[next]=1;
                walk(next,narrowed,target,depth+1);
                onPath[next]=0;
                if(exhausted)return;
            }
        }
    };
};

} // namespace aiverse::spatial
