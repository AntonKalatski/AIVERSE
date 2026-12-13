#include "apps/client/MarkupView.h"
#include <cmath>
#include <cstdlib>
#include <iostream>
using aiverse::client::MarkupView;
using aiverse::markup::ViewRect;
static unsigned checks=0;
static void check(bool ok){if(!ok){std::cerr<<"MARKUP view check "<<checks+1<<" failed\n";std::abort();}++checks;}
static bool near(double a,double b){return std::abs(a-b)<1e-3;}
int main(){
    const ViewRect fit{100,50,400,300};
    MarkupView v;
    auto r=v.apply(fit);check(near(r.x,100)&&near(r.y,50)&&near(r.width,400)&&near(r.height,300)&&!v.zoomed());
    // Zoom keeps the image point under the focus in place.
    const float sx=200,sy=125;
    const double u=(sx-r.x)/r.width,w=(sy-r.y)/r.height;
    v.zoomAt(fit,2,sx,sy);r=v.apply(fit);
    check(v.zoomed()&&near(v.zoom,2)&&near(r.width,800)&&near(r.height,600));
    check(near(r.x+u*r.width,sx)&&near(r.y+w*r.height,sy));
    // The zoomed image always covers the frame: no empty border.
    v.pan(fit,10000,10000);r=v.apply(fit);check(near(r.x,100)&&near(r.y,50));
    v.pan(fit,-10000,-10000);r=v.apply(fit);check(near(r.x+r.width,500)&&near(r.y+r.height,350));
    // Limits and reset.
    v.zoomAt(fit,100,300,200);check(near(v.zoom,MarkupView::MaxZoom));
    v.zoomAt(fit,.001f,300,200);check(!v.zoomed()&&near(v.cx,.5f)&&near(v.cy,.5f));
    v.zoomAt(fit,3,300,200);v.reset();check(!v.zoomed());
    // Invalid input is ignored.
    v.zoomAt(fit,NAN,300,200);v.zoomAt(fit,-2,300,200);v.zoomAt({0,0,0,0},2,1,1);v.pan(fit,INFINITY,0);
    check(!v.zoomed()&&near(v.cx,.5f));
    // A focus outside the frame is clamped to its edge.
    v.zoomAt(fit,2,-1000,-1000);r=v.apply(fit);check(near(r.x,100)&&near(r.y,50));
    // Unzoomed pan does nothing.
    v.reset();v.pan(fit,50,50);check(near(v.cx,.5f)&&near(v.cy,.5f));
    std::cout<<"MARKUP view: "<<checks<<" checks passed\n";
}
