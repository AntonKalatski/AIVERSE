#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace aiverse::spatial {

// Dense 3D light/sphere binning: every sphere is appended (in index order) to
// each cell of an nx*ny*nz grid (origin lo, cubic cells of `cellSize`) whose
// box it touches, using an exact closest-point sphere-box test per candidate
// cell. Candidate ranges come from truncating (p -/+ r - lo) / cellSize to
// int and clamping to the grid, all in float, so a baked grid keeps the same
// bins byte for byte. Cell index is x + nx*(y + ny*z).
// sphere(i, centre, radius) fills the float centre and radius of sphere i.
template<class Sphere>
void binSpheresInDenseGrid(std::size_t count,Sphere&& sphere,const std::array<float,3>& lo,
                           float cellSize,const std::array<int,3>& dims,
                           std::vector<std::vector<std::size_t>>& bins){
    const int nx=dims[0],ny=dims[1],nz=dims[2];
    const float inv=1.0f/cellSize;
    for(std::size_t i=0;i<count;++i){
        std::array<float,3> p{};float r=0;
        sphere(i,p,r);
        float a[3],b[3];
        for(int k=0;k<3;++k){a[k]=(p[k]-r-lo[k])*inv;b[k]=(p[k]+r-lo[k])*inv;}
        for(int z=std::max(0,int(a[2]));z<=std::min(nz-1,int(b[2]));++z)
        for(int y=std::max(0,int(a[1]));y<=std::min(ny-1,int(b[1]));++y)
        for(int x=std::max(0,int(a[0]));x<=std::min(nx-1,int(b[0]));++x){
            const float mn[3]={lo[0]+float(x)*cellSize,lo[1]+float(y)*cellSize,lo[2]+float(z)*cellSize};
            const float mx[3]={mn[0]+cellSize,mn[1]+cellSize,mn[2]+cellSize};
            float d[3];
            for(int k=0;k<3;++k)d[k]=std::clamp(p[k],mn[k],mx[k])-p[k];
            if(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]<=r*r)bins[std::size_t(x+nx*(y+ny*z))].push_back(i);
        }
    }
}

} // namespace aiverse::spatial
