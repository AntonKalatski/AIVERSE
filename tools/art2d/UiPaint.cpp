#include "UiPaint.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace aiverse::art2d::paint {
std::string kingdomsPng();
std::string depthsPng();
std::string stationsPng();
std::string alienPng();
std::string framesPng();
std::string resourcesPng();

namespace {
using branding::Image;
using branding::Color;

// GPU-TWIN: exempt — slice fixed authoring sheets once, outside runtime.
// Hand-painted silhouettes cross cell boundaries. Identify each from its
// connected opaque core instead of cutting through adjacent art on a grid.
std::vector<Image> unpack(const std::string& png, int rows, int columns) {
    Image art;
    if (!atlas::decodeImageFile(png,art)) throw std::runtime_error("Invalid UI artwork");
    const int w = art.width, h = art.height;
    std::vector<Image> cells(rows*columns);
    std::vector<uint8_t> seen(w*h);
    std::vector<int> island;
    for (int i=0; i<w*h; ++i) {
        if (seen[i] || art.rgba[i*4+3]<190) continue;
        island.clear();
        island.push_back(i);
        seen[i] = 1;
        int left=i%w, right=left, top=i/w, bottom=top;
        for (size_t j=0; j<island.size(); ++j) {
            const int x=island[j]%w, y=island[j]/w;
            left=std::min(left,x);
            right=std::max(right,x);
            bottom=std::max(bottom,y);
            for (int v=std::max(0,y-1); v<=std::min(h-1,y+1); ++v)
                for (int u=std::max(0,x-1); u<=std::min(w-1,x+1); ++u) {
                    const int k=v*w+u;
                    if (!seen[k] && art.rgba[k*4+3]>=190) {
                        seen[k]=1;
                        island.push_back(k);
                    }
                }
        }
        if (island.size()<1500) continue;
        const int row = ((top+bottom)/2)*rows/h;
        const int col = ((left+right)/2)*columns/w;
        auto& cell = cells[row*columns+col];
        if (!cell.empty()) throw std::runtime_error("Ambiguous UI artwork cell");
        cell=branding::makeImage(right-left+1,bottom-top+1);
        for (int k : island)
            std::copy_n(art.px(k%w,k/w),4,cell.px(k%w-left,k/w-top));
    }
    for (const auto& cell : cells)
        if (cell.empty()) throw std::runtime_error("Incomplete UI artwork");
    return cells;
}

// Color only enamel, crystals and illuminated glass. Brass, carved wood,
// steel and the icon's semantic colors keep their original material response.
void shade(Image& image, std::string_view name, bool orbit, Color accent, bool resource) {
    const bool off=name=="disabled", pressed=name=="pressed";
    const bool selected=name=="selected";
    const float gain = name=="hover" ? 1.32f : pressed ? .68f : selected ? 1.45f : 1.f;
    float tint[] = {accent.r,accent.g,accent.b};
    for (size_t i=0; i<image.rgba.size(); i+=4) {
        auto* pixel = image.rgba.data()+i;
        if (!pixel[3]) continue;
        const float r=pixel[0],g=pixel[1],b=pixel[2];
        const float value=std::max({r,g,b}), gray=.30f*r+.59f*g+.11f*b;
        // Favor the painted center. Preserve the lighting and silhouette of carved ends.
        const float x = float(i/4%image.width)/image.width;
        const float y = float(i/4/image.width)/image.height;
        const bool frame = name=="slot" || name=="panel" || selected;
        const float chroma = value-std::min({r,g,b});
        const bool bar = name=="fill" || name=="track";
        const float center = std::clamp(std::min(((bar ? .41f : .31f)-std::abs(x-.5f))*11,
                                                (.33f-std::abs(y-.5f))*12),0.f,1.f);
        float mask = frame ? .4f*std::clamp(chroma/78.f,0.f,1.f) :
                             std::max(center*.94f,.26f*std::clamp(chroma/72.f,0.f,1.f));
        for (int c=0; c<3; ++c) {
            float v=pixel[c];
            if (resource) {
                // Very light reflected color, preserving the distinction between ores.
                v = v*(.93f+.10f*tint[c])+(orbit ? (c==2 ? 8 : 0) : (c==0 ? 6 : 0));
            } else {
                const float shine=std::max(0.f,gray-160.f);
                v=std::lerp(v,value*(.14f+1.10f*tint[c])+shine,mask);
                if (selected) v+=tint[c]*36;
                if (off) v=gray*.68f+16;
                if (name=="track") v=.55f*gray+.12f*v;
            }
            pixel[c]=uint8_t(std::clamp(v*gain,0.f,255.f));
        }
    }
}

const Image& buttonArt(int family, int index) {
    // Decode only the requested family, once per host process.
    switch (family) {
    case 0: { static const auto sheet=unpack(kingdomsPng(),5,5); return sheet.at(index); }
    case 1: { static const auto sheet=unpack(depthsPng(),5,5); return sheet.at(index); }
    case 2: { static const auto sheet=unpack(stationsPng(),5,5); return sheet.at(index); }
    default: { static const auto sheet=unpack(alienPng(),5,5); return sheet.at(index); }
    }
}
const Image& frameArt(int family, int row) {
    static const auto frames=unpack(framesPng(),5,4);
    return frames.at(row*4+family);
}
} // namespace

Image sprite(std::string_view name, int resource, int width, int height,
             int scale, int variant, Color accent) {
    const int id=variant-1, family=id/25;
    const int pad=scale*(resource>=0 ? 4 : 2);
    const int w=width*scale, h=height*scale;
    Image layer;
    if (resource>=0) {
        static const auto icons=unpack(resourcesPng(),5,10);
        layer=branding::fitContain(icons.at(resource),w-2*pad,h-2*pad);
    } else {
        const auto& src=(name=="panel" || name=="slot" || name=="selected")
            ? frameArt(family,(id%25)/5) : buttonArt(family,id%25);
        if (name=="fill" || name=="track") {
            // Resize the ends and center separately. Stretch just the unadorned core.
            const int cut=src.width*42/100, end=34*scale;
            layer=branding::makeImage(w-2*pad,h-2*pad);
            auto strip=[&](int from, int width, int x, int length) {
                Image part=branding::makeImage(width,src.height);
                for (int y=0;y<src.height;++y)
                    std::copy_n(src.px(from,y),4*width,part.px(0,y));
                branding::blit(layer,branding::resize(part,length,layer.height),x,0);
            };
            strip(0,cut,0,end);
            strip(cut,src.width-2*cut,end,layer.width-2*end);
            strip(src.width-cut,cut,layer.width-end,end);
        } else {
            layer=branding::resize(src,w-2*pad,h-2*pad-(name=="pressed" ? 3*scale : 0));
        }
    }
    shade(layer,name,family>=2,accent,resource>=0);
    Image out=branding::makeImage(w,h);
    branding::blit(out,layer,(w-layer.width)/2,name=="pressed" ? pad+3*scale : (h-layer.height)/2);
    return out;
}
} // namespace aiverse::art2d::paint
