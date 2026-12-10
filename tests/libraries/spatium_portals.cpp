// SPATIUM cell/portal visibility vs a sampled segment oracle on a room grid.
#include "engine/spatial/PortalVisibility.h"
#include <cstdlib>
#include <iostream>
#include <random>

using namespace aiverse::spatial;
using V=PortalGraph::Vec3;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM portals failure: "<<what<<"\n";std::exit(1);}}
constexpr int W=8,H=6;constexpr double S=10,Z=3;
// Door on the wall between (x,y) and (x+1,y): interval [lo,hi] along y, height [0,dz].
struct Door {bool open=false;double lo=0,hi=0,dz=0;};
Door vdoor[W][H],hdoor[W][H]; // vdoor[x][y]: wall x=(x+1)*S between cells; hdoor[x][y]: wall y=(y+1)*S
static int cellOf(double x,double y){return int(y/S)*W+int(x/S);}
// Segment eye->p passes only through doors (and stays in the frustum test by caller).
static bool clear(const V& e,const V& p){
    std::vector<std::pair<double,int>> cross; // t, encoded wall
    for(int k=1;k<W;++k){const double x=k*S;if((e[0]-x)*(p[0]-x)<0)cross.push_back({(x-e[0])/(p[0]-e[0]),k});}
    for(int k=1;k<H;++k){const double y=k*S;if((e[1]-y)*(p[1]-y)<0)cross.push_back({(y-e[1])/(p[1]-e[1]),-k});}
    for(auto [t,w]:cross){
        const double x=e[0]+(p[0]-e[0])*t,y=e[1]+(p[1]-e[1])*t,z=e[2]+(p[2]-e[2])*t;
        if(w>0){const int cy=int(y/S);const Door& d=vdoor[w-1][cy];if(!d.open||y<cy*S+d.lo||y>cy*S+d.hi||z>d.dz)return false;}
        else{const int cx=int(x/S);const Door& d=hdoor[cx][-w-1];if(!d.open||x<cx*S+d.lo||x>cx*S+d.hi||z>d.dz)return false;}
    }
    return true;
}
static bool inView(const std::vector<PortalGraph::Plane>& v,const V& p){
    for(const auto& pl:v)if(pl.n[0]*p[0]+pl.n[1]*p[1]+pl.n[2]*p[2]+pl.d<0)return false;
    return true;
}
int main(){
    std::mt19937 rng(4);
    auto uni=[&](double a,double b){return a+(b-a)*double(rng()%100000)/100000.0;};
    PortalGraph g(W*H);
    for(int x=0;x<W;++x)for(int y=0;y<H;++y){
        if(x+1<W&&rng()%3){auto& d=vdoor[x][y];d.open=true;d.lo=uni(1,6);d.hi=d.lo+uni(0.8,3);d.dz=uni(2,3);
            const double wx=(x+1)*S;g.addPortal(y*W+x,y*W+x+1,{{wx,y*S+d.lo,0},{wx,y*S+d.hi,0},{wx,y*S+d.hi,d.dz},{wx,y*S+d.lo,d.dz}});}
        if(y+1<H&&rng()%3){auto& d=hdoor[x][y];d.open=true;d.lo=uni(1,6);d.hi=d.lo+uni(0.8,3);d.dz=uni(2,3);
            const double wy=(y+1)*S;g.addPortal(y*W+x,(y+1)*W+x,{{x*S+d.lo,wy,0},{x*S+d.hi,wy,0},{x*S+d.hi,wy,d.dz},{x*S+d.lo,wy,d.dz}});}
    }
    size_t visibleTotal=0,cellsTotal=0;
    for(int trial=0;trial<40;++trial){
        const V eye{uni(1,W*S-1),uni(1,H*S-1),uni(0.5,1.8)};
        std::vector<PortalGraph::Plane> view;
        if(trial%2){ // 90-degree horizontal wedge looking along a random direction
            const double a=uni(0,6.283),h=0.785;
            for(double s:{-1.0,1.0}){const double b=a+s*h;PortalGraph::Plane p;p.n={-s*std::sin(b),s*std::cos(b),0};p.d=-(p.n[0]*eye[0]+p.n[1]*eye[1]);view.push_back(p);}
        }
        PortalGraph::Stats st;
        const auto vis=g.visibleCells(uint32_t(cellOf(eye[0],eye[1])),eye,view,100000,&st);
        check(!st.budgetExhausted,"budget");
        std::vector<uint8_t> isVis(W*H);for(auto c:vis)isVis[c]=1;
        check(isVis[cellOf(eye[0],eye[1])]||!view.empty(),"own cell visible");
        for(int c=0;c<W*H;++c){
            if(isVis[c])continue;
            const int cx=c%W,cy=c/W;
            for(int s=0;s<400;++s){
                const V p{uni(cx*S+0.01,cx*S+S-0.01),uni(cy*S+0.01,cy*S+S-0.01),uni(0,Z)};
                if(inView(view,p)&&clear(eye,p)){std::cerr<<"cell "<<c<<" seen\n";check(false,"invisible cell is truly hidden");}
            }
        }
        visibleTotal+=vis.size();cellsTotal+=W*H;
    }
    check(visibleTotal<cellsTotal/2,"portals cull most rooms");
    std::cout<<"SPATIUM portal visibility PASS ("<<visibleTotal<<"/"<<cellsTotal<<" cells visible)\n";
}
