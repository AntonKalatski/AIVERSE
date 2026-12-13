#include "UiSprites.h"
#include "UiPaint.h"
#include "UiControls.h"
#include <aiverselib/app/Theme.h>
#include "engine/core/Random.h"
#include <random>
#include <algorithm>
#include <string_view>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <numbers>

namespace aiverse::art2d {
namespace {
using branding::Color;
using branding::Image;
using Points = std::vector<std::pair<float, float>>;

Color rgb(unsigned c) {
    return {float(c >> 16) / 255, float((c >> 8) & 255) / 255, float(c & 255) / 255};
}
Color mix(Color a, Color b, float t) {
    return {std::lerp(a.r,b.r,t), std::lerp(a.g,b.g,t), std::lerp(a.b,b.b,t),std::lerp(a.a,b.a,t)};
}
const Color white = rgb(0xffffff), ink = rgb(0x100e28);

enum class Finish { Candy, Pixel, Relic, Neon, Generated, Modern, Flat };
enum class Contour { Round, Bevel, Slant, Notch, Capsule };
enum class Surface { Satin, Glass, Metal, Outline, Flat };
enum class Ornament { None, Studs, Stars, Wings, Stripes, Inlay };
struct Design {
    uint32_t seed = 0;
    Contour contour{};
    Surface surface{};
    Ornament ornament{};
    int radius = 0, stroke = 0, lift = 0, relief = 0;
    int rays = 5, crown = 25;
    bool pixel = false;
};
struct Palette {
    Finish finish;
    Color accent, trim, base, rim;
    Design design{};
    bool pixels() const { return finish == Finish::Pixel || design.pixel; }
};

// Each channel is a 120-degree shift of the same HSV ramp. Quantize at the
// recipe boundary so feeding the exported #RRGGBB back in is lossless.
Color wheel(int angle, int saturation, int value) {
    auto channel = [&](int shift) {
        const int distance = std::abs((angle + shift) % 360 - 180);
        const int ramp = std::clamp(distance - 60, 0, 60);
        return float(value * (6000 - saturation * (60-ramp)) / 6000) / 255;
    };
    return {channel(0),channel(240),channel(120)};
}

// GPU-TWIN: exempt — bounded recipe selection once per offline export.
Palette generatePalette(uint32_t seed) {
    Random rng(seed);
    const int hue = rng.range(0,359);
    const int secondary = hue + (rng.below(2) ? rng.range(140,215) : rng.range(24,62));
    const int ground = rng.below(2) ? hue : secondary;
    const int saturation = rng.range(52,88);
    const int trimSaturation = rng.range(24,68);
    const int baseSaturation = rng.range(35,68);
    Palette p{Finish::Generated,
        wheel(hue,saturation,rng.range(185,253)),
        wheel(secondary,trimSaturation,rng.range(215,255)),
        wheel(ground,baseSaturation,rng.range(49,92)),
        wheel(ground,55,rng.range(22,39))};
    auto& d = p.design;
    d.seed = seed;
    d.contour = Contour(rng.below(5));
    d.surface = Surface(rng.below(5));
    d.ornament = Ornament(rng.below(6));
    d.pixel = rng.below(6)==0;
    d.radius = d.contour==Contour::Capsule ? 21 : rng.range(5,16);
    d.stroke = rng.range(d.pixel ? 2 : 1,4);
    d.lift = rng.range(2,6);
    d.relief = rng.range(20,65);
    d.rays = rng.range(4,8);
    d.crown = rng.range(21,30);
    return p;
}

Json describe(const Palette& p) {
    static constexpr const char* contours[] = {"round","bevel","slant","notch","capsule"};
    static constexpr const char* surfaces[] = {"satin","glass","metal","outline","flat"};
    static constexpr const char* ornaments[] = {"none","studs","stars","wings","stripes","inlay"};
    const auto& d = p.design;
    Json data = Json::object();
    data.set("contour",Json::string(contours[int(d.contour)]));
    data.set("surface",Json::string(surfaces[int(d.surface)]));
    data.set("ornament",Json::string(ornaments[int(d.ornament)]));
    data.set("radius",Json::number(int64_t(d.radius)));
    data.set("stroke",Json::number(int64_t(d.stroke)));
    data.set("lift",Json::number(int64_t(d.lift)));
    data.set("relief",Json::number(int64_t(d.relief)));
    data.set("rays",Json::number(int64_t(d.rays)));
    data.set("crown",Json::number(int64_t(d.crown)));
    data.set("pixel",Json::fromBool(d.pixel));
    data.set("trim",Json::string(splash::colorHex(p.trim)));
    data.set("base",Json::string(splash::colorHex(p.base)));
    data.set("rim",Json::string(splash::colorHex(p.rim)));
    return data;
}

Palette palette(const std::string& style) {
    if (style == "modern") return {Finish::Modern, rgb(0x7364f7), rgb(0x9dacce), rgb(0x202a40), rgb(0x080f22)};
    if (style == "flat") return {Finish::Flat, rgb(0x12b69f), rgb(0xff805d), rgb(0x253651), rgb(0x132036)};
    if (style == "candy") return {Finish::Candy, rgb(0xff5974), rgb(0xffefbb), rgb(0x513792), rgb(0x31194e)};
    if (style == "pixel") return {Finish::Pixel, rgb(0x50d497), rgb(0xffda73), rgb(0x373666), rgb(0x16132f)};
    if (style == "relic") return {Finish::Relic, rgb(0x138578), rgb(0xe4ac52), rgb(0x34232c), rgb(0x210f19)};
    if (style == "neon") return {Finish::Neon, rgb(0x43f8fa), rgb(0xad82ff), rgb(0x121833), rgb(0x081027)};
    throw std::invalid_argument("Unknown UI sprite style");
}

// Shapes are authored in logical pixels relative to the current tile. Paint opaque
// layers on a small supersampled tile, then let BrandImage filter the alpha edge.
struct Tile {
    const Palette& p;
    int w, h, samples;
    Image image;

    Tile(const Palette& colors, int width, int height, int scale)
        : p(colors), w(width), h(height), samples(p.pixels() ? 1 : 2 * scale),
          image(branding::makeImage(w*samples, h*samples)) {}

    void paint(const Points& points, Color top, Color bottom) {
        // Flat keeps the authored color regions but uses one solid pigment per path.
        if (p.finish==Finish::Flat) top = bottom = mix(top,bottom,.5f);
        float lo = float(h), hi = 0;
        for (auto v : points) { lo = std::min(lo,v.second); hi = std::max(hi,v.second); }
        const int step = p.pixels() ? 2 : 1;
        std::vector<float> hits;
        hits.reserve(points.size());
        for (int row = 0; row < image.height; row += step) {
            float y = (row + step * .5f) / samples;
            if (y < lo || y >= hi) continue;
            hits.clear();
            auto [ax,ay] = points.back();
            for (auto [bx,by] : points) {
                if ((ay > y) != (by > y)) hits.push_back(ax + (y-ay)*(bx-ax)/(by-ay));
                ax = bx; ay = by;
            }
            std::sort(hits.begin(), hits.end());
            float t = (y-lo)/(hi-lo);
            if (step == 2) t = std::floor(t * 4) / 3;
            const auto c = mix(top,bottom,t).rgba8();
            auto edge = [&](float x) {
                return std::clamp(int(std::round(x*samples/step))*step, 0, image.width);
            };
            for (size_t i = 1; i < hits.size(); i += 2) {
                const int left = edge(hits[i-1]), right = edge(hits[i]);
                for (int j = 0; j < step; ++j)
                    for (int x = left; x < right; ++x) {
                        auto* d = image.px(x,row+j);
                        d[0] = uint8_t(c); d[1] = uint8_t(c>>8); d[2] = uint8_t(c>>16); d[3] = uint8_t(c>>24);
                    }
            }
        }
    }
    void flat(const Points& shape, Color c) { paint(shape,c,c); }

    void oval(float x, float y, float rx, float ry, Color a, Color b) {
        Points path;
        for (int i = 0; i < 48; ++i) {
            float angle = i * std::numbers::pi_v<float> / 24;
            path.emplace_back(x + rx*std::cos(angle), y + ry*std::sin(angle));
        }
        paint(path,a,b);
    }

    void box(float x, float y, float r, float b, float radius, Color top, Color bottom) {
        float k = std::min({radius, (r-x)/2, (b-y)/2});
        if (p.finish==Finish::Candy || p.finish==Finish::Modern || p.finish==Finish::Flat ||
            (p.finish==Finish::Generated &&
            (p.design.contour==Contour::Round || p.design.contour==Contour::Capsule))) {
            Points path;
            for (int i = 0; i < 4; ++i) {
                for (int j = 0; j <= 10; ++j) {
                    const float a = (i + j*.1f) * std::numbers::pi_v<float> / 2;
                    path.emplace_back((i==0 || i==3 ? r-k : x+k) + k*std::cos(a),
                                      (i<2 ? b-k : y+k) + k*std::sin(a));
                }
            }
            paint(path,top,bottom);
        } else {
            if (p.finish==Finish::Generated && p.design.contour==Contour::Notch) {
                float n = k*.55f;
                paint({{x+n,y},{r-n,y},{r-n,y+n},{r,y+n},{r,b-n},{r-n,b-n},
                       {r-n,b},{x+n,b},{x+n,b-n},{x,b-n},{x,y+n},{x+n,y+n}},top,bottom);
                return;
            }
            float q = p.finish==Finish::Neon || p.design.contour==Contour::Slant ? 0 : k;
            paint({{x+k,y},{r-q,y},{r,y+q},{r,b-k},{r-k,b},{x+q,b},{x,b-q},{x,y+k}},top,bottom);
        }
    }
    void diamond(float x, float y, float r, Color a, Color b) {
        paint({{x,y-r},{x+r,y},{x,y+r},{x-r,y}},a,b);
    }

    // Ornaments stay inside the fixed ends of the nine-patch. No motif is
    // stamped into the horizontal stretch region.
    void ornament(float x, float y, float side, Color trim, Color gem) {
        const Color shine = mix(trim,white,.76f);
        switch (p.design.ornament) {
        case Ornament::None: break;
        case Ornament::Studs:
            oval(x,y,5,5,p.rim,shine);
            oval(x,y,3,3,shine,trim);
            break;
        case Ornament::Stars:
            paint({{x,y-8},{x+2,y-2},{x+6,y},{x+2,y+2},
                   {x,y+8},{x-2,y+2},{x-6,y},{x-2,y-2}},shine,trim);
            diamond(x,y,2,gem,gem);
            break;
        case Ornament::Wings:
            for (float dy : {-1.f,1.f})
                paint({{x-side*4,y},{x+side*2,y+dy*10},{x+side*4,y+dy*11},
                       {x,y},{x+side*4,y+dy*4}},shine,trim);
            diamond(x+side*3,y,3,shine,gem);
            break;
        case Ornament::Stripes:
            for (float offset : {-3.f,2.f}) {
                float a = x+side*offset;
                flat({{a-2,y+5},{a+1,y+5},{a+5,y-5},{a+2,y-5}},trim);
            }
            break;
        case Ornament::Inlay:
            diamond(x,y,7,shine,trim);
            diamond(x,y,5,p.rim,trim);
            diamond(x,y,3,white,gem);
            break;
        }
    }

    void generatedControl(Color face, Color trim, bool inset, bool pressed, bool hover) {
        const auto& d = p.design;
        const float drop = pressed ? d.lift : 0;
        const float depth = inset || pressed ? 0 : d.lift;
        const float relief = d.relief*.01f;
        const Color bright = mix(face,white,relief), shade = mix(face,p.rim,relief);
        const Color line = inset ? mix(trim,p.base,.28f) : trim;
        auto frame = [&](float insetPx, Color a, Color b, float lift) {
            box(insetPx,insetPx+drop,w-insetPx,h-insetPx-lift,
                std::max(0.f,d.radius-insetPx+2),a,b);
        };
        frame(2,p.rim,p.rim,0);
        const float edge = 2+d.stroke, inner = edge+2;
        frame(edge,shade,mix(face,p.rim,.68f),0);
        frame(edge,mix(line,white,.52f),mix(line,p.rim,.25f),depth);
        const float mid = (h+drop-depth)*.5f;
        switch (d.surface) {
        case Surface::Flat:
            frame(edge,face,face,depth);
            break;
        case Surface::Satin:
            frame(inner,inset ? shade : bright,inset ? face : shade,depth);
            break;
        case Surface::Metal:
            frame(inner,p.rim,p.rim,depth);
            frame(inner+2,shade,bright,depth);
            box(inner+3,inner+3+drop,w-inner-3,mid,std::max(1.f,d.radius-inner-2),
                face,mix(bright,white,.22f));
            break;
        case Surface::Glass:
            frame(inner,bright,shade,depth);
            box(inner+2,inner+2+drop,w-inner-2,mid+1,std::max(1.f,d.radius-inner),
                mix(bright,white,.45f),mix(face,white,.14f));
            break;
        case Surface::Outline:
            frame(edge,mix(face,white,.55f),inset ? line : face,depth);
            frame(edge+d.stroke,p.rim,mix(p.rim,face,hover ? .60f : .32f),depth);
            break;
        }
        // Keep the decorative end caps away from the narrow bar fill.
        if (h >= 64) {
            const float x = 16;
            for (float side : {1.f,-1.f})
                ornament(side>0 ? x : w-x,mid,side,line,face);
        }
    }

    void control(std::string_view name) {
        const bool disabled = name=="disabled", pressed = name=="pressed", hover = name=="hover";
        const bool inset = name=="track" || name=="slot" || name=="panel";
        const Color accent = disabled ? rgb(0x818397) :
            hover ? mix(p.accent,white,.28f) : pressed ? mix(p.accent,ink,.28f) : p.accent;
        const Color face = inset ? p.base : accent;
        const Color trim = disabled ? rgb(0xaaaabb) : p.trim;
        float offset = pressed ? 4 : 0;
        auto frame = [&](float d, float k, Color a, Color b, float lift=0) {
            box(d,d+offset,w-d,h-d-lift,k,a,b);
        };
        switch (p.finish) {
        case Finish::Modern: {
            const bool selected = name=="selected";
            const float radius = name=="panel" ? 20 : h<64 ? 18 : 15;
            offset = pressed ? 2 : 0;
            // A narrow translucent penumbra stays inside the sprite padding.
            if (!inset && !pressed && !disabled) {
                Color penumbra = p.rim;
                penumbra.a = .10f;
                box(2,5,w-2,h-1,radius+2,penumbra,penumbra);
                penumbra.a = .24f;
                box(3,5,w-3,h-2,radius+1,penumbra,penumbra);
            }
            Color fill = selected ? mix(p.base,p.accent,.20f) : face;
            Color line = selected ? p.accent : inset ? mix(p.base,p.trim,.33f) : mix(face,white,.28f);
            float stroke = selected ? 2.5f : 1.f;
            frame(4,radius,line,mix(line,p.rim,.28f));
            frame(4+stroke,radius-stroke,mix(fill,white,inset ? .025f : .07f),mix(fill,p.rim,.045f));
            break;
        }
        case Finish::Flat: {
            offset = pressed ? 2 : 0;
            const float radius = name=="panel" ? 8 : 5;
            if (name=="selected") {
                frame(3,radius,p.accent,p.accent);
                frame(7,radius-4,p.base,p.base);
            } else {
                // Darken bright accents on hover, including pure white.
                Color solid = hover && p.accent.r+p.accent.g+p.accent.b>2.4f ?
                    mix(p.accent,p.base,.14f) : name=="track" ? p.rim : face;
                frame(3,radius,solid,solid);
            }
            break;
        }
        case Finish::Generated:
            generatedControl(face,trim,inset,pressed,hover);
            break;
        case Finish::Candy: {
            const float k = name=="panel" ? 19 : 21;
            float lift = inset || pressed ? 1 : 5;
            frame(3,k,p.rim,p.rim);
            frame(6,k-3,mix(face,ink,.26f),mix(face,ink,.55f));
            frame(6,k-3,inset ? trim : mix(face,white,.8f),mix(face,white,.12f),lift);
            frame(9,k-6,mix(face,white,inset ? .06f : .28f),mix(face,ink,.16f),lift);
            if (!inset) {
                box(12,11+offset,w-12,h*.48f+offset,11,mix(face,white,.6f),mix(face,white,.24f));
                oval(21,15+offset,4,2,white,white);
            }
            break;
        }
        case Finish::Pixel:
            frame(2,8,p.rim,p.rim);
            frame(6,6,mix(face,ink,.2f),mix(face,ink,.55f));
            frame(6,6,inset ? trim : mix(face,white,.66f),face,pressed ? 0 : 4);
            frame(10,4,mix(face,white,.12f),mix(face,ink,.18f),pressed ? 0 : 4);
            for (float x : {12.f,w-16.f})
                box(x,8+offset,x+4,12+offset,0,white,trim);
            break;
        case Finish::Relic:
            frame(2,12,p.rim,p.rim);
            frame(4,11,mix(trim,white,.65f),mix(trim,ink,.48f));
            frame(7,9,p.rim,p.rim);
            frame(9,8,trim,mix(trim,ink,.36f));
            frame(10,7,mix(face,ink,.44f),mix(face,white,.09f));
            for (float x : {10.f,w-10.f}) {
                for (float y : {10+offset,h-10.f}) {
                    diamond(x,y,7,white,mix(trim,ink,.35f));
                    diamond(x,y,4,ink,trim);
                    diamond(x,y,2,white,accent);
                }
            }
            break;
        case Finish::Neon: {
            Color line = inset ? trim : accent;
            frame(2,16,mix(p.rim,line,.2f),p.rim);
            frame(5,14,mix(line,white,.38f),line);
            frame(7,13,p.rim,mix(p.base,line,hover ? .55f : inset ? .06f : .23f));
            for (float x : {9.f,13.f,17.f})
                flat({{x,h-10.f},{x+3,h-10.f},{x+5,h-15.f},{x+3,h-15.f}},line);
            flat({{w-20.f,5+offset},{w-11.f,5+offset},{w-14.f,9+offset},{w-22.f,9+offset}},line);
            break;
        }
        }
    }

    Image finish(int scale) const {
        if (p.finish != Finish::Pixel || scale == 1) return branding::resize(image,w*scale,h*scale);
        Image out = branding::makeImage(w*scale,h*scale);
        for (int y=0; y<out.height; ++y)
            for (int x=0; x<out.width; ++x)
                std::copy_n(image.px(x/scale,y/scale),4,out.px(x,y));
        return out;
    }
};

struct Resource { const char* name; unsigned hue; };
constexpr Resource resources[] = {
    {"coin",0xffad16},{"gem",0x28c8ff},{"energy",0xffce22},{"heart",0xff345a},{"star",0xff9734},
    {"wood",0xc37538},{"stone",0x859ec1},{"potion",0xd45aff},{"shield",0x388fff},{"leaf",0x59d957},
    // Raw materials and liquids
    {"coal",0x465269},{"iron-ore",0xabc8e0},{"copper-ore",0xf58344},{"gold-ore",0xffc326},{"crystal",0xb041ff},
    {"salt",0xdaefff},{"clay",0xc36241},{"sand",0xf5c969},{"oil",0x394659},{"water",0x16bfff},
    // Food and crops
    {"wheat",0xffbc22},{"apple",0xf33236},{"carrot",0xff7c18},{"berries",0x793ce4},{"mushroom",0xee3937},
    {"fish",0x2babb8},{"bread",0xd8862d},{"meat",0xec4e58},{"cheese",0xffbb1b},{"honey",0xfcae17},
    // Crafting and technology
    {"planks",0xc47a38},{"brick",0xc6472f},{"ingot",0x85add6},{"cloth",0x9d67d2},{"leather",0x9a532e},
    {"rope",0xca9043},{"gear",0x99a8bf},{"battery",0x62d738},{"chip",0x159e86},{"fuel",0xe45929},
    // Valuables and collectibles
    {"key",0xffbc26},{"crown",0xffce29},{"scroll",0xe7b975},{"book",0x596ad1},{"pouch",0xd19045},
    {"ticket",0xee487e},{"pearl",0xffb5e3},{"rune",0x35d7ba},{"feather",0x73cdf5},{"orb",0x804ae7}
};
constexpr int columns = 10;
static_assert(std::size(resources) % columns == 0);

// The same silhouettes remain recognizable across themes. Different material
// ramps, silhouette bevels, highlights and pixel grids carry the style.
void icon(Tile& tile, std::string_view name, Color hue) {
    auto& p = tile.p;
    const bool generated = p.finish==Finish::Generated;
    const bool modern = p.finish==Finish::Modern, solid = p.finish==Finish::Flat;
    if (modern || solid) hue = mix(hue,p.accent,modern ? .12f : .06f);
    const bool neon = p.finish==Finish::Neon || (generated && p.design.surface==Surface::Outline);
    const bool relic = p.finish==Finish::Relic || (generated && p.design.surface==Surface::Metal);
    if (generated) {
        hue = mix(hue,p.accent,p.design.relief*.0035f);
        if (p.design.surface==Surface::Flat) hue = mix(hue,p.trim,.36f);
    }
    const Color edge = neon ? mix(hue,white,.5f) : relic ? p.trim : p.rim;
    const Color light = mix(hue,white,solid ? .26f : modern ? .40f : relic ? .42f : .65f);
    const Color dark = mix(hue,ink,solid ? .24f : modern ? .39f : neon ? .82f : .54f);
    const Color high = neon ? mix(hue,ink,.5f) : light;
    const Color low = neon ? p.rim : mix(hue,ink,relic ? .48f : .18f);
    auto body = [&](Points path) {
        auto layer = [&](float k, float dy, Color a, Color b) {
            Points shape = path;
            for (auto& [x,y] : shape) { x = 32+(x-32)*k; y = 32+(y-32)*k+dy; }
            tile.paint(shape,a,b);
        };
        if (solid) {
            layer(1.03f,0,hue,hue);
            return;
        }
        if (modern) {
            layer(1.10f,0,light,dark);
            layer(1.02f,0,mix(hue,white,.23f),low);
            return;
        }
        if (generated) {
            layer(1.08f+p.design.stroke*.027f,p.design.lift*.25f,p.rim,p.rim);
            layer(1.06f+p.design.stroke*.022f,0,neon ? light : p.trim,relic ? p.trim : edge);
            layer(1,0,high,low);
            return;
        }
        layer(1.18f,1,p.rim,p.rim);
        layer(neon ? 1.16f : 1.12f,0,edge,neon ? hue : edge);
        layer(neon ? .98f : 1.f,0,high,low);
    };
    if (name=="coin" && (modern || solid)) {
        tile.oval(32,32,24,24,light,solid ? light : dark);
        tile.oval(32,32,21,21,hue,solid ? hue : low);
        tile.diamond(32,32,13,white,solid ? white : light);
        tile.diamond(32,32,6,hue,hue);
    } else if (name=="coin") {
        tile.oval(32,33,25,26,p.rim,p.rim);
        tile.oval(32,33,22,23,edge,dark);
        tile.oval(32,30,22,21,light,hue);
        tile.oval(32,30,17,16,dark,white);
        tile.oval(32,30,15,14,low,high);
        if (generated && p.design.ornament != Ornament::None) {
            tile.oval(32,30,11,11,dark,hue);
            tile.ornament(32,30,1,light,p.accent);
        } else {
            tile.diamond(32,30,11,white,hue);
            tile.diamond(32,30,6,dark,hue);
        }
    } else if (name=="gem") {
        const float crown = float(p.design.crown);
        body({{8,crown},{19,12},{45,12},{56,crown},{32,54}});
        tile.flat({{8,crown},{22,crown},{32,54}},dark);
        tile.flat({{22,crown},{42,crown},{32,54}},neon ? dark : hue);
        tile.flat({{42,crown},{56,crown},{32,54}},mix(hue,ink,.35f));
        tile.flat({{19,12},{22,crown},{32,12}},solid ? light : white);
        tile.flat({{32,12},{42,crown},{45,12}},hue);
        tile.flat({{22,crown},{32,12},{42,crown}},light);
    } else if (name=="energy") {
        body({{31,9},{49,9},{37,26},{51,26},{20,56},{27,36},{13,36}});
        if (!solid) tile.flat({{13,36},{34,14},{49,9},{31,9}},light);
        tile.flat({{20,56},{37,31},{51,26}},hue);
    } else if (name=="heart") {
        body({{32,54},{12,35},{9,28},{9,21},{14,14},{20,12},{26,13},{32,19},
              {38,13},{44,12},{50,14},{55,21},{55,28},{52,35}});
        if (!solid) {
            tile.paint({{12,35},{27,41},{40,37},{53,32},{32,54}},hue,dark);
            if (!modern) tile.oval(20,21,5,3,white,light);
        }
    } else if (name=="star") {
        Points star;
        const int count = 2 * p.design.rays;
        for (int i=0; i<count; ++i) {
            float a = i*std::numbers::pi_v<float>/p.design.rays;
            float radius = i%2 ? 13 : (generated || modern ? 23 : 25);
            star.emplace_back(32+radius*std::sin(a),33-radius*std::cos(a));
        }
        body(star);
        if (!solid) for (int i=0; i<count; i+=2)
            tile.paint({star[i],star[i+1],{32,33}},hue,dark);
    } else if (name=="wood") {
        body({{9,36},{32,11},{41,10},{52,18},{55,28},{31,53},{19,53},{11,47}});
        tile.flat({{23,40},{51,17},{54,28},{30,52}},dark);
        tile.flat({{19,33},{40,12},{44,15},{23,35}},light);
        tile.oval(21,41,13,13,edge,dark);
        tile.oval(21,41,10,10,light,hue);
        tile.oval(21,41,7,7,dark,low);
        tile.oval(21,41,5,5,light,hue);
        tile.oval(21,41,2,2,dark,dark);
    } else if (name=="stone") {
        body({{8,39},{16,21},{35,12},{48,18},{56,40},{46,50},{19,50}});
        tile.flat({{8,39},{16,21},{35,12},{26,31}},light);
        tile.flat({{26,31},{48,18},{56,40},{46,50}},dark);
        tile.flat({{8,39},{26,31},{46,50},{19,50}},low);
        tile.flat({{34,26},{42,22},{37,28},{43,31},{32,42},{37,32},{30,30}},p.trim);
    } else if (name=="potion") {
        body({{23,10},{41,10},{41,23},{49,31},{52,42},{46,51},{38,55},{26,55},
              {18,51},{12,42},{15,31},{23,23}});
        tile.paint({{16,35},{26,33},{40,36},{48,34},{49,42},{42,50},{24,50},{15,42}},hue,dark);
        tile.box(20,13,44,20,3,white,hue);
        tile.box(24,7,40,14,2,p.trim,rgb(0x995137));
        if (!solid) {
            tile.oval(24,39,3,4,white,light);
            tile.oval(36,43,2,2,white,hue);
        }
    } else if (name=="shield") {
        body({{32,9},{53,17},{51,36},{45,46},{32,55},{19,46},{13,36},{11,17}});
        tile.paint({{32,15},{47,21},{45,36},{40,43},{32,49},{24,43},{19,36},{17,21}},dark,hue);
        tile.paint({{32,15},{47,21},{45,36},{40,43},{32,49}},hue,low);
        tile.diamond(32,31,10,white,p.trim);
    } else if (name=="leaf") {
        body({{11,51},{16,42},{15,31},{21,20},{34,15},{53,9},{51,30},{45,43},{33,48},{21,47},{16,54}});
        tile.paint({{15,51},{26,32},{47,16},{33,34},{43,33},{27,41}},high,dark);
    } else if (name=="coal" || name.ends_with("-ore")) {
        body({{9,39},{15,23},{29,12},{44,15},{54,28},{51,45},{35,53},{17,49}});
        const Color rock = mix(p.rim,rgb(0x67718b),.68f);
        tile.flat({{9,39},{15,23},{31,27},{35,53},{17,49}},rock);
        tile.flat({{31,27},{44,15},{54,28},{51,45},{35,53}},p.rim);
        tile.flat({{15,23},{29,12},{44,15},{31,27}},mix(rock,white,.28f));
        if (name=="coal") {
            tile.paint({{11,38},{19,26},{24,37},{19,47}},high,low);
            tile.flat({{35,32},{46,22},{42,36}},hue);
        } else {
            const float dx = name=="iron-ore" ? 4 : name=="gold-ore" ? -3 : 0;
            tile.paint({{15,31},{23,19},{32+dx,25},{29+dx,39},{20,42}},light,hue);
            tile.flat({{15,31},{23,19},{22,32}},white);
            tile.diamond(42+dx,32,8,light,hue);
            tile.diamond(34+dx,44,5,white,hue);
        }
    } else if (name=="crystal" || name=="salt") {
        float peak = name=="crystal" ? 9 : 18;
        body({{12,48},{9,23},{20,29},{22,19},{33,peak},{41,22},{40,31},{54,19},{51,42},{34,54}});
        tile.flat({{33,peak},{41,22},{34,54},{29,22}},hue);
        tile.flat({{22,19},{33,peak},{29,22}},white);
        tile.paint({{9,23},{20,29},{34,54},{17,41}},light,dark);
        tile.paint({{34,54},{40,31},{54,19},{44,41}},white,hue);
        tile.flat({{54,19},{51,42},{34,54},{44,41}},dark);
    } else if (name=="clay") {
        body({{10,43},{13,31},{19,28},{23,15},{41,13},{49,22},{46,31},{55,39},{50,48},{25,51}});
        tile.flat({{14,31},{31,35},{46,31},{35,40}},dark);
        tile.flat({{19,28},{23,15},{28,25},{46,31},{30,32}},hue);
        tile.flat({{29,19},{41,16},{44,22}},light);
        tile.oval(23,42,6,2,light,hue);
    } else if (name=="sand") {
        body({{8,45},{17,36},{26,20},{34,15},{44,30},{54,39},{56,46},{31,50}});
        tile.flat({{34,15},{44,30},{54,39},{56,46},{41,44}},dark);
        tile.flat({{17,36},{26,20},{34,15},{27,32}},light);
        for (auto [x,y] : Points{{28,41},{35,33},{21,38},{39,44},{30,28}})
            tile.oval(x,y,2,2,hue,dark);
    } else if (name=="oil" || name=="water") {
        body({{32,9},{44,24},{51,36},{49,45},{41,52},{30,55},{19,51},{13,44},{13,34},{21,23}});
        tile.oval(32,38,16,14,hue,dark);
        if (!solid) {
            tile.oval(24,33,5,7,white,light);
            tile.oval(29,25,2,2,white,light);
        }
        if (name=="oil") tile.flat({{20,43},{32,46},{46,37},{40,47},{30,50}},p.trim);
        else if (!solid) tile.oval(39,44,6,3,light,hue);
    } else if (name=="wheat") {
        body({{18,51},{26,40},{13,32},{11,20},{24,26},{24,15},{33,22},{42,10},{52,9},
              {51,23},{43,29},{53,33},{43,40},{35,40},{37,49},{24,46},{22,54}});
        for (int i=0;i<3;i++) {
            float x=22+8*i, y=39-8*i;
            tile.paint({{x,y},{x-8,y-6},{x-9,y-16},{x,y-9}},light,hue);
            tile.paint({{x,y},{x+12,y-2},{x+15,y+4},{x+6,y+5}},white,hue);
        }
        tile.flat({{18,51},{43,20},{23,52}},dark);
    } else if (name=="apple") {
        body({{32,20},{43,16},{52,21},{55,33},{48,49},{40,54},{32,51},{23,54},{15,47},
              {10,32},{14,21},{23,16}});
        if (!solid) {
            tile.oval(24,33,11,14,light,hue);
            tile.oval(21,27,5,4,white,light);
        }
        tile.flat({{30,24},{27,10},{32,9},{35,23}},rgb(0x713925));
        tile.paint({{32,18},{39,9},{51,9},{44,16}},rgb(0xc3fa4c),rgb(0x32822e));
    } else if (name=="carrot") {
        body({{11,53},{17,35},{27,19},{37,16},{48,27},{46,36},{26,49}});
        tile.flat({{11,53},{31,29},{27,19},{17,35}},light);
        tile.flat({{22,27},{34,33},{20,31}},dark);
        tile.flat({{27,41},{39,39},{33,44}},dark);
        tile.paint({{36,21},{34,9},{42,8},{42,16},{51,8},{55,13},{48,21},{56,20},{54,28},{44,28}},
                   rgb(0xbafb61),rgb(0x39833a));
    } else if (name=="berries") {
        body({{11,33},{15,22},{31,18},{46,19},{53,30},{50,41},{41,43},{34,54},{22,50},{19,42}});
        tile.paint({{32,25},{16,15},{14,9},{27,11},{33,18},{43,10},{51,12},{44,21}},rgb(0xacff67),rgb(0x397633));
        for (auto [x,y] : Points{{22,30},{42,30},{31,42}}) {
            tile.oval(x,y,11,11,hue,dark);
            if (!solid) tile.oval(x-3,y-4,4,3,white,light);
        }
    } else if (name=="mushroom") {
        body({{9,33},{12,22},{20,14},{32,10},{43,13},{52,22},{55,32},{42,37},{44,48},{36,54},
              {25,53},{19,48},{23,37}});
        tile.oval(32,33,22,6,hue,dark);
        tile.paint({{25,33},{39,33},{43,48},{35,53},{25,51},{21,47}},rgb(0xffdda0),white);
        for (auto [x,y] : Points{{19,26},{31,17},{44,25}}) tile.oval(x,y,5,4,white,light);
    } else if (name=="fish") {
        body({{8,32},{18,22},{25,20},{34,13},{38,22},{44,28},{55,19},{52,32},{55,45},
              {43,38},{35,44},{24,49},{24,44},{15,41}});
        tile.paint({{8,32},{22,37},{42,34},{35,43},{22,44}},white,light);
        tile.flat({{26,31},{40,25},{35,37}},dark);
        tile.oval(19,29,4,4,white,white);
        tile.oval(18,29,2.5f,2.5f,ink,ink);
    } else if (name=="bread") {
        body({{10,39},{16,26},{33,15},{44,12},{53,18},{55,28},{48,39},{29,50},{17,51},{10,46}});
        tile.flat({{10,39},{16,45},{32,43},{51,33},{44,41},{26,50},{14,49}},hue);
        for (float x : {18.f,27.f,36.f}) {
            float y=40-x*.6f;
            tile.paint({{x,y},{x+6,y-3},{x+12,y+7},{x+10,y+11}},dark,light);
        }
    } else if (name=="meat") {
        body({{10,38},{14,27},{26,16},{42,11},{51,15},{54,27},{47,40},{30,51},{18,50},{11,46}});
        tile.oval(32,31,20,16,light,white);
        tile.oval(32,31,17,13,hue,dark);
        tile.oval(38,27,7,6,white,light);
        tile.oval(38,27,3,3,low,hue);
        tile.flat({{14,33},{27,31},{33,43},{26,36}},light);
    } else if (name=="cheese") {
        body({{10,33},{39,14},{51,20},{54,30},{54,45},{10,50}});
        tile.flat({{10,33},{54,30},{54,45},{10,50}},hue);
        tile.oval(37,24,6,3,dark,hue);
        tile.oval(24,41,4,4,dark,low);
        tile.oval(43,38,6,5,dark,low);
    } else if (name=="honey") {
        body({{17,12},{47,12},{44,21},{52,28},{51,46},{44,53},{20,53},{13,45},{12,28},{20,21}});
        tile.box(16,26,48,50,6,hue,dark);
        tile.box(16,11,48,18,3,rgb(0xffdc9e),rgb(0x985732));
        tile.flat({{17,19},{47,19},{51,28},{42,25},{36,28},{23,25},{13,28}},light);
        tile.paint({{22,38},{27,30},{37,30},{42,38},{37,46},{27,46}},white,hue);
        tile.diamond(32,38,5,hue,dark);
    } else if (name=="planks") {
        for (float dy : {10.f,0.f}) {
            tile.paint({{9,31+dy},{41,11+dy},{55,17+dy},{55,26+dy},{23,45+dy},{9,40+dy}},edge,dark);
            tile.flat({{11,31+dy},{41,13+dy},{53,17+dy},{23,36+dy}},high);
            tile.flat({{23,36+dy},{53,17+dy},{53,24+dy},{23,42+dy}},low);
            tile.flat({{19,30+dy},{38,17+dy},{29,25+dy}},hue);
        }
    } else if (name=="brick" || name=="ingot") {
        float d=name=="brick" ? 0 : 6;
        body({{9,35},{13+d,25},{37,12},{51-d,16},{55,35},{27,52},{9,46}});
        tile.flat({{13+d,25},{37,12},{51-d,16},{27,32}},high);
        tile.flat({{27,32},{51-d,16},{55,35},{27,52}},dark);
        tile.flat({{9,35},{13+d,25},{27,32},{27,52},{9,46}},hue);
        if (d) tile.flat({{18,26},{37,13},{30,24}},white);
        else tile.flat({{31,31},{48,21},{44,32},{31,41}},low);
    } else if (name=="cloth") {
        body({{11,31},{40,11},{50,13},{54,23},{49,30},{55,36},{37,53},{14,48}});
        tile.flat({{18,42},{51,23},{49,30},{27,46}},dark);
        tile.flat({{25,46},{54,31},{54,36},{36,49}},p.trim);
        tile.oval(20,37,11,12,light,hue);
        tile.oval(20,38,8,8,dark,low);
        tile.oval(19,40,5,4,light,hue);
    } else if (name=="leather") {
        body({{23,10},{32,14},{41,10},{53,21},{46,30},{53,44},{43,53},{32,47},
              {21,53},{11,44},{18,30},{11,21}});
        tile.paint({{23,16},{32,20},{41,16},{46,22},{39,31},{45,44},{32,40},{20,45},{24,30},{18,23}},hue,dark);
        tile.flat({{23,23},{32,25},{27,36}},low);
    } else if (name=="rope") {
        for (float y : {39.f,32.f,25.f}) {
            tile.oval(32,y,23,14,edge,dark);
            tile.oval(32,y,21,12,light,hue);
            tile.oval(32,y,13,6,dark,low);
            for (float x : {18.f,26.f,34.f,42.f})
                tile.flat({{x,y+5},{x+5,y+10},{x+2,y+11}},dark);
        }
        tile.paint({{18,34},{24,38},{15,54},{9,50}},light,hue);
    } else if (name=="gear") {
        Points path;
        for (int i=0;i<32;++i) {
            float a=(i+.5f)*std::numbers::pi_v<float>/16;
            float r=(i%4==0 || i%4==3) ? 23 : 17;
            path.emplace_back(32+r*std::cos(a),32+r*std::sin(a));
        }
        body(path);
        tile.oval(32,32,12,12,dark,white);
        tile.oval(32,32,9,9,p.rim,dark);
    } else if (name=="battery") {
        body({{18,15},{26,15},{26,9},{38,9},{38,15},{46,15},{46,54},{18,54}});
        tile.box(18,16,46,22,2,white,dark);
        tile.box(18,48,46,54,2,white,dark);
        tile.flat({{32,24},{40,24},{34,33},{40,33},{27,46},{30,36},{24,36}},white);
    } else if (name=="chip") {
        for (float i : {19.f,27.f,35.f,43.f}) {
            tile.box(i,8,i+4,56,1,light,p.trim);
            tile.box(8,i,56,i+4,1,light,p.trim);
        }
        body({{16,16},{48,16},{48,48},{16,48}});
        tile.box(21,21,43,43,2,dark,light);
        tile.box(23,23,41,41,2,low,p.rim);
        tile.oval(27,27,2,2,white,light);
    } else if (name=="fuel") {
        body({{12,23},{18,14},{26,17},{31,10},{48,10},{52,16},{52,50},{16,54}});
        tile.box(31,13,48,20,3,dark,p.rim);
        tile.flat({{11,18},{17,11},{26,17},{19,24}},ink);
        tile.flat({{22,28},{28,28},{46,45},{40,45}},dark);
        tile.flat({{22,45},{40,27},{46,27},{28,45}},dark);
    } else if (name=="key") {
        body({{9,47},{32,25},{29,18},{35,11},{45,10},{54,20},{52,30},{43,35},{37,32},
              {28,41},{33,46},{28,51},{24,46},{17,54}});
        tile.oval(42,22,11,11,light,hue);
        tile.oval(42,22,7,7,dark,low);
        tile.diamond(42,22,5,white,p.accent);
        tile.flat({{10,47},{33,25},{35,27},{13,50}},light);
    } else if (name=="crown") {
        body({{9,17},{23,28},{32,11},{41,28},{55,17},{48,49},{16,49}});
        tile.box(15,41,49,49,3,light,hue);
        tile.diamond(32,31,9,dark,light);
        tile.diamond(32,31,6,white,rgb(0xe0163a));
        for (float x : {18.f,46.f}) tile.diamond(x,33,3,white,p.accent);
    } else if (name=="scroll") {
        body({{10,39},{38,11},{47,11},{54,21},{52,29},{24,54},{14,52}});
        tile.oval(20,44,10,10,hue,light);
        tile.oval(20,44,7,7,dark,hue);
        tile.oval(21,46,4,4,light,hue);
        tile.flat({{23,26},{29,20},{43,36},{45,53},{37,47},{32,54},{33,36}},rgb(0xb61d36));
        tile.oval(35,33,7,7,rgb(0xff5448),rgb(0x951233));
    } else if (name=="book") {
        body({{10,44},{18,12},{51,12},{54,20},{47,53},{12,52}});
        tile.flat({{12,44},{45,44},{52,16},{46,50},{12,50}},white);
        tile.flat({{12,44},{20,13},{51,13},{44,44}},hue);
        tile.flat({{22,46},{27,46},{25,56},{20,55}},rgb(0xdc2931));
        tile.diamond(33,28,10,p.trim,light);
        tile.diamond(33,28,6,dark,hue);
    } else if (name=="pouch") {
        body({{19,11},{31,15},{45,10},{40,23},{49,31},{54,46},{44,53},{19,53},{10,44},
              {15,32},{24,23}});
        tile.box(19,20,45,26,3,p.trim,dark);
        tile.flat({{20,29},{26,25},{21,44},{16,41}},light);
        tile.oval(34,39,9,9,rgb(0xffea95),rgb(0xf99522));
        tile.diamond(34,39,5,white,hue);
    } else if (name=="ticket") {
        body({{9,26},{43,11},{47,19},{44,23},{48,28},{52,26},{55,36},{20,52},
              {16,44},{20,39},{16,34},{12,35}});
        tile.flat({{16,28},{40,17},{47,34},{23,45}},dark);
        tile.flat({{19,29},{39,20},{44,33},{24,42}},hue);
        tile.diamond(31,31,7,white,p.trim);
    } else if (name=="pearl") {
        body({{11,38},{9,23},{16,16},{24,15},{32,10},{41,15},{49,16},{55,26},
              {50,38},{54,44},{33,54},{12,46}});
        for (float x : {15.f,24.f,34.f,44.f})
            tile.flat({{x,18},{x+4,17},{32,42}},hue);
        tile.oval(32,42,19,6,low,dark);
        tile.oval(32,35,12,12,white,hue);
        if (!solid) tile.oval(28,30,4,4,white,light);
    } else if (name=="rune") {
        body({{10,32},{16,17},{32,10},{48,17},{54,33},{45,49},{29,54},{14,46}});
        tile.paint({{15,32},{23,18},{41,18},{49,32},{39,46},{24,46}},low,p.rim);
        tile.flat({{19,32},{32,20},{44,32},{32,44},{27,39},{33,39},{39,32},{32,26},{24,34}},light);
    } else if (name=="feather") {
        body({{11,53},{18,41},{16,28},{27,17},{32,21},{33,14},{53,9},{50,26},{41,29},
              {47,32},{33,42},{22,43},{14,55}});
        tile.flat({{18,42},{44,20},{34,37},{43,33},{31,41}},dark);
        tile.flat({{11,53},{27,31},{48,14},{26,38}},white);
    } else if (name=="orb") {
        tile.oval(32,32,24,24,edge,p.rim);
        tile.oval(32,32,21,21,hue,dark);
        tile.oval(32,32,16,16,low,light);
        tile.oval(34,30,12,12,dark,hue);
        tile.diamond(31,32,9,light,white);
        if (!solid) tile.oval(22,20,6,4,white,light);
    }
    if (generated && !neon && !relic)
        tile.ornament(51,13,-1,p.trim,hue);
    if (p.finish==Finish::Candy && name!="heart") {
        tile.diamond(49,12,5,white,light);
        tile.diamond(55,18,2,white,light);
    }
    if (relic && (name=="shield" || name=="gem" || name=="heart"))
        tile.diamond(32,52,4,white,p.trim);
    if (neon) {
        tile.diamond(52,12,3,white,hue);
        tile.diamond(10,48,2,hue,white);
    }
}
} // namespace

Image controls::glyph(std::string_view name, Color c) {
    auto p=palette("modern");
    Tile t(p,64,64,2);
    if (name=="tick") t.flat({{5,34},{13,26},{26,39},{51,12},{59,20},{26,54}},c);
    else if (name=="close") {
        t.flat({{12,18},{18,12},{52,46},{46,52}},c);
        t.flat({{12,46},{46,12},{52,18},{18,52}},c);
    } else if (name=="plus" || name=="minus") {
        t.box(9,28,55,36,3,c,c);
        if (name=="plus") t.box(28,9,36,55,3,c,c);
    } else if (name=="back") t.flat({{39,8},{46,15},{29,32},{46,49},{39,56},{15,32}},c);
    else if (name=="next") t.flat({{25,8},{18,15},{35,32},{18,49},{25,56},{49,32}},c);
    else if (name=="play") t.flat({{16,8},{55,32},{16,56}},c);
    else if (name=="pause") {
        t.box(14,11,26,53,3,c,c);
        t.box(38,11,50,53,3,c,c);
    } else if (name=="menu") {
        for (int y : {13,28,43}) t.box(9,y,55,y+8,3,c,c);
    } else t.oval(32,32,28,28,c,c);
    return t.finish(2);
}

// GPU-TWIN: exempt — bounded offline authoring of a fixed sprite set, never a runtime pass.
UiSheet bakeUiSprites(const UiRecipe& recipe) {
    const bool painted = recipe.style=="illustrated";
    const bool automatic = recipe.style=="auto" || painted;
    if (!automatic && recipe.seed) throw std::invalid_argument("Seed requires auto or illustrated");
    if (recipe.variant<0 || recipe.variant>100 || (!painted && recipe.variant))
        throw std::invalid_argument("Variants 1..100 require illustrated style");
    Palette p = automatic ? generatePalette(recipe.seed ? *recipe.seed : std::random_device{}()) : palette(recipe.style);
    if (!recipe.accent.empty() && (!lib::app::colorToken(recipe.accent) || !splash::parseColor(recipe.accent,p.accent)))
        throw std::invalid_argument("Accent must be #RRGGBB");
    const int variant = recipe.variant ? recipe.variant : 1+int(p.design.seed%100);
    const int s = recipe.scale;
    if (s != 1 && s != 2) throw std::invalid_argument("Scale must be 1 or 2");
    UiSheet sheet;
    const int count = recipe.expanded ? int(std::size(resources)) : columns;
    const int height = 160 + 64*(count/columns);
    auto number = [](int v){ return Json::number(int64_t(v)); };
    sheet.manifest = Json::object();
    sheet.manifest.set("version",number(1));
    sheet.manifest.set("style",Json::string(recipe.style));
    if (automatic) {
        sheet.manifest.set("seed",Json::number(int64_t(p.design.seed)));
        if (painted) sheet.manifest.set("variant",number(variant));
        else sheet.manifest.set("design",describe(p));
    }
    sheet.manifest.set("accent",Json::string(splash::colorHex(p.accent)));
    sheet.manifest.set("scale",number(s));
    sheet.manifest.set("image",Json::string("sprites.png"));
    if (!recipe.component.isNull()) {
        auto source = [&](const char* name,int w,int h) {
            if (painted) return paint::sprite(name,-1,w,h,2,variant,p.accent);
            Tile tile(p,w,h,2);
            tile.control(name);
            return tile.finish(2);
        };
        controls::Sources inputs{source("slot",128,128),source("button",160,64),
                                 p.accent,p.base,p.trim,painted,p.finish==Finish::Flat};
        controls::compose(sheet,inputs,recipe.component,s);
        return sheet;
    }
    sheet.image = branding::makeImage(640*s,height*s);
    Json sprites = Json::object();
    std::string rules;
    sheet.rcss = "@spritesheet kit {\n  src: sprites.png;\n  resolution: " + std::to_string(s) + "x;\n";
    auto add = [&](std::string name, int x, int y, int w, int h, int border, int resource=-1) {
        if (painted) {
            auto sprite = paint::sprite(name,resource,w,h,s,variant,p.accent);
            branding::blit(sheet.image,sprite,x*s,y*s);
        } else {
            Tile tile(p,w,h,s);
            if (border) tile.control(name);
            else icon(tile,name,rgb(resources[resource].hue));
            branding::blit(sheet.image,tile.finish(s),x*s,y*s);
        }
        const std::string id = "kit-" + name;
        auto rect = [&](std::string key, int inset) {
            sheet.rcss += "  " + key + ":";
            for (int value : {x+inset,y+inset,w-2*inset,h-2*inset})
                sheet.rcss += " " + std::to_string(value*s) + "px";
            sheet.rcss += ";\n";
        };
        rect(id,0);
        if (border) rect(id+"-inner",border);
        std::string selector = "." + id;
        if (name=="hover") selector += ", .kit-button:hover";
        if (name=="pressed") selector += ", .kit-button:active";
        if (name=="disabled") selector += ", .kit-button:disabled";
        rules += selector + " { decorator: " + (border ? "ninepatch("+id+", "+id+"-inner)" : "image("+id+" contain)") + "; }\n";
        Json entry = Json::object();
        entry.set("x",number(x*s));
        entry.set("y",number(y*s));
        entry.set("width",number(w*s));
        entry.set("height",number(h*s));
        entry.set("border",number(border*s));
        sprites.set(id,std::move(entry));
    };
    int x = 0;
    for (auto name : {"button","hover","pressed","disabled"}) {
        add(name,x,0,160,64,26);
        x += 160;
    }
    add("panel",0,64,160,96,26);
    add("slot",160,72,80,80,26);
    add("selected",240,72,80,80,26);
    add("track",320,64,320,48,22);
    add("fill",320,112,320,48,22);
    for (int i=0; i<count; ++i)
        add(resources[i].name,(i%columns)*64,160+(i/columns)*64,64,64,0,i);
    sheet.rcss += "}\n\n" + rules;
    if (recipe.expanded) sheet.manifest.set("expanded",Json::fromBool(true));
    sheet.manifest.set("sprites",std::move(sprites));
    return sheet;
}

Image bakeUiIllustratedGallery() {
    Image out = branding::makeImage(160*5,64*20);
    for (int i=0; i<100; ++i) {
        auto sprite = paint::sprite("button",-1,160,64,1,i+1,generatePalette(i+1).accent);
        branding::blit(out,sprite,(i%5)*160,(i/5)*64);
    }
    return out;
}

void exportUiSprites(const UiSheet& sheet, const std::filesystem::path& directory) {
    namespace fs = std::filesystem;
    const auto png = branding::encodePng(sheet.image);
    if (png.empty()) throw std::runtime_error("Cannot encode sprite sheet");
    auto write = [&](const char* name, const std::string& data) {
        std::ofstream out(directory/name,std::ios::binary);
        out.write(data.data(),std::streamsize(data.size()));
        out.close();
        if (!out) throw std::runtime_error("Cannot write sprite pack");
    };
    std::vector<std::string> names;
    for (const auto& [key,entry] : sheet.manifest["parts"].members()) {
        if (key.empty() || key.size()>64 || key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-")!=std::string::npos ||
            entry.getStr("file")!="part-"+key+".png")
            throw std::invalid_argument("Invalid component filename");
        names.push_back(entry.getStr("file"));
    }
    if (names.size()!=sheet.parts.size()) throw std::invalid_argument("Invalid part count");
    std::error_code ec;
    if (!fs::create_directory(directory,ec))
        throw std::runtime_error("Cannot create sprite pack. Choose a new name in a writable folder.");
    try {
        for (size_t i=0;i<names.size();++i) {
            auto bytes=branding::encodePng(sheet.parts[i]);
            if (bytes.empty()) throw std::runtime_error("Cannot encode component");
            write(names[i].c_str(),bytes);
        }
        if (sheet.patch.width) {
            auto source=branding::encodePng(sheet.patch);
            if (source.empty()) throw std::runtime_error("Cannot encode runtime patch");
            write("patch.png",source);
        }
        write("sprites.png",png);
        write("sprites.rcss",sheet.rcss);
        write("sprites.json",sheet.manifest.dump(2)+"\n");
    } catch (...) {
        for (const auto& name : names) fs::remove(directory/name,ec);
        for (auto name : {"sprites.png","sprites.rcss","sprites.json","patch.png"}) fs::remove(directory/name,ec);
        fs::remove(directory,ec);
        throw;
    }
}
} // namespace aiverse::art2d
