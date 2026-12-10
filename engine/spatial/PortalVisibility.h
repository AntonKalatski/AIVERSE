#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Cell-and-portal visibility (SPATIUM stage 42) for interiors, caves and
// buildings. Depth-first through portals: each portal polygon is clipped by
// the current view volume, and the volume narrows to the planes through the
// eye and the clipped polygon's edges. Conservative: a degenerate portal
// (eye on its plane) keeps the parent volume; an exhausted visit budget
// marks every graph-reachable cell visible.
class PortalGraph {
public:
    using Vec3=std::array<double,3>;
    struct Plane {Vec3 n{};double d=0;};          // inside: n.p + d >= 0
    struct Portal {uint32_t a=0,b=0;std::vector<Vec3> polygon;};
    struct Stats {size_t visits=0;bool budgetExhausted=false;};
private:
    uint32_t cells_=0;
    std::vector<Portal> portals_;
    std::vector<std::vector<uint32_t>> byCell_;
    static double dot(const Vec3& a,const Vec3& b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
    static Vec3 sub(const Vec3& a,const Vec3& b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
    static Vec3 cross(const Vec3& a,const Vec3& b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
    static std::vector<Vec3> clip(std::vector<Vec3> poly,const Plane& p){
        std::vector<Vec3> out;
        for(size_t i=0;i<poly.size();++i){
            const Vec3& a=poly[i];const Vec3& b=poly[(i+1)%poly.size()];
            const double da=dot(p.n,a)+p.d,db=dot(p.n,b)+p.d;
            if(da>=0)out.push_back(a);
            if((da>=0)!=(db>=0)){const double t=da/(da-db);out.push_back({a[0]+(b[0]-a[0])*t,a[1]+(b[1]-a[1])*t,a[2]+(b[2]-a[2])*t});}
        }
        return out;
    }
    void walk(uint32_t cell,const Vec3& eye,const std::vector<Plane>& volume,std::vector<uint8_t>& onPath,
              std::vector<uint8_t>& visible,Stats& st,size_t budget,uint32_t depth)const{
        visible[cell]=1;
        if(st.budgetExhausted)return;
        if(++st.visits>budget||depth>=256){st.budgetExhausted=true;return;}
        onPath[cell]=1;
        for(uint32_t pi:byCell_[cell]){
            const Portal& p=portals_[pi];
            const uint32_t next=p.a==cell?p.b:p.a;
            if(onPath[next])continue;
            auto poly=p.polygon;
            for(const auto& pl:volume){poly=clip(std::move(poly),pl);if(poly.size()<3)break;}
            if(poly.size()<3)continue;
            Vec3 centroid{};for(const auto& v:poly)for(int i=0;i<3;++i)centroid[i]+=v[i]/double(poly.size());
            const Vec3 normal=cross(sub(poly[1],poly[0]),sub(poly[2],poly[0]));
            const double nl=std::sqrt(dot(normal,normal));
            double scale=1;for(const auto& v:poly)for(double x:v)scale=std::max(scale,std::fabs(x));
            const double eyeDist=nl>0?std::fabs(dot(normal,sub(eye,poly[0])))/nl:0;
            std::vector<Plane> narrowed;
            if(nl<=1e-12*scale*scale||eyeDist<=1e-9*scale)narrowed=volume;   // degenerate: keep parent
            else{
                for(size_t i=0;i<poly.size();++i){
                    Plane e;e.n=cross(sub(poly[i],eye),sub(poly[(i+1)%poly.size()],eye));
                    e.d=-dot(e.n,eye);
                    if(dot(e.n,centroid)+e.d<0){for(auto& x:e.n)x=-x;e.d=-e.d;}
                    narrowed.push_back(e);
                }
                // Only what lies beyond the portal plane, seen from the eye.
                Plane beyond{normal,-dot(normal,poly[0])};
                if(dot(beyond.n,eye)+beyond.d>0){for(auto& x:beyond.n)x=-x;beyond.d=-beyond.d;}
                narrowed.push_back(beyond);
            }
            walk(next,eye,narrowed,onPath,visible,st,budget,depth+1);
        }
        onPath[cell]=0;
    }
public:
    explicit PortalGraph(uint32_t cells):cells_(cells),byCell_(cells){}
    uint32_t cellCount()const{return cells_;}
    const std::vector<Portal>& portals()const{return portals_;}
    // Portal ids of a cell in insertion order (the walk order).
    const std::vector<uint32_t>& portalsOf(uint32_t cell)const{return byCell_.at(cell);}
    // polygon: convex, planar, >= 3 vertices, any winding.
    void addPortal(uint32_t a,uint32_t b,std::vector<Vec3> polygon){
        if(a>=cells_||b>=cells_||a==b||polygon.size()<3)throw std::invalid_argument("invalid portal");
        byCell_[a].push_back(uint32_t(portals_.size()));byCell_[b].push_back(uint32_t(portals_.size()));
        portals_.push_back({a,b,std::move(polygon)});
    }
    // view: camera planes (empty = 360 degrees). Returns sorted visible cells.
    std::vector<uint32_t> visibleCells(uint32_t start,const Vec3& eye,const std::vector<Plane>& view,
                                      size_t visitBudget=100000,Stats* stats=nullptr)const{
        if(start>=cells_)throw std::invalid_argument("invalid start cell");
        std::vector<uint8_t> onPath(cells_),visible(cells_);
        Stats st;
        walk(start,eye,view,onPath,visible,st,visitBudget,0);
        if(st.budgetExhausted){
            std::vector<uint32_t> stack{start};visible.assign(cells_,0);visible[start]=1;
            while(!stack.empty()){
                const uint32_t c=stack.back();stack.pop_back();
                for(uint32_t pi:byCell_[c]){const uint32_t n=portals_[pi].a==c?portals_[pi].b:portals_[pi].a;if(!visible[n]){visible[n]=1;stack.push_back(n);}}
            }
        }
        if(stats)*stats=st;
        std::vector<uint32_t> out;
        for(uint32_t c=0;c<cells_;++c)if(visible[c])out.push_back(c);
        return out;
    }
};

} // namespace aiverse::spatial
