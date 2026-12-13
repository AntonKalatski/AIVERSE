#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <vector>

namespace aiverse::nav {

// Grid line of sight and string pulling (SPATIUM stage 46). Moved from the map
// grid (MapGrid::lineWalkable and its three string-pulling loops), which now
// call these; results are bit-identical to the previous private copies.
//
// gridLineWalk: integer Bresenham from (x0,y0) to (x1,y1) that also checks the
// side cells of every diagonal step, so a walkable line never clips a corner.
//   passable(x,y)          - the start cell may be entered at all;
//   cellOk(x,y)            - every visited cell (start and end included);
//   canStep(ax,ay,bx,by)   - one king move; on a diagonal step all four
//                            orthogonal moves around the 2x2 block must pass.
// Pure integer arithmetic: identical on every platform and in the GPU twin
// (GpuGridAnyAngle.h).
template<class Passable,class CellOk,class CanStep>
bool gridLineWalk(int x0,int y0,int x1,int y1,Passable&& passable,CellOk&& cellOk,CanStep&& canStep){
    const int dx=std::abs(x1-x0),dy=std::abs(y1-y0);
    const int sx=x0<x1?1:-1,sy=y0<y1?1:-1;
    int err=dx-dy,x=x0,y=y0;
    if(!passable(x,y))return false;
    for(;;){
        if(!cellOk(x,y))return false;
        if(x==x1&&y==y1)return true;
        const int e2=2*err;
        int nx=x,ny=y;
        if(e2>-dy){err-=dy;nx+=sx;}
        if(e2<dx){err+=dx;ny+=sy;}
        if(nx!=x&&ny!=y&&(!canStep(x,y,nx,y)||!canStep(x,y,x,ny)||!canStep(nx,y,nx,ny)||!canStep(x,ny,nx,ny)))return false;
        if(!canStep(x,y,nx,ny))return false;
        x=nx;y=ny;
    }
}

// Greedy windowed string pulling over a polyline of `count` points: from the
// current point i, take the farthest j in (i, i+window] that visible(i, j)
// accepts (falling back to i+1), append j and continue from j. Returns the
// kept indices (the start point 0 is not included). window >= count keeps the
// whole look-ahead; a bounded window keeps long paths O(n * window).
template<class Visible>
std::vector<size_t> stringPullIndices(size_t count,size_t window,Visible&& visible){
    std::vector<size_t> kept;
    size_t i=0;
    while(i+1<count){
        size_t j=window>=count-1-i?count-1:i+window;   // min(count-1, i+window) without overflow
        while(j>i+1&&!visible(i,j))--j;
        kept.push_back(j);
        i=j;
    }
    return kept;
}

} // namespace aiverse::nav
