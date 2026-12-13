#include "UiControls.h"
#include "engine/ui/UiPatch.h"
#include <aiverselib/app/Theme.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace aiverse::art2d::controls {
namespace {
using branding::Image;
using branding::Color;
using std::string;

Json num(int n) { return Json::number(int64_t(n)); }

int integer(const Json& q,const string& key,int fallback,int lo,int hi) {
    if (!q.has(key)) return fallback;
    double v=q[key].toDouble(-1);
    if (!(v>=lo && v<=hi) || v!=int(v)) throw std::invalid_argument("Invalid component "+key);
    return int(v);
}
Color blend(Color a,Color b,float t) {
    return {std::lerp(a.r,b.r,t),std::lerp(a.g,b.g,t),std::lerp(a.b,b.b,t)};
}
const Color white{1,1,1}, black{.018f,.024f,.052f};
constexpr std::array states={"normal","hover","pressed","disabled"};

struct Options {
    string kind,state,horizontal,vertical,centerMode;
    int w,h,value;
    bool checked,transparent;
    std::optional<Color> border,ornament,surface,mark;

    Options(const Json& q,int scale) {
        if (!q.isObject()) throw std::invalid_argument("Expected component object");
        kind=q.getStr("kind");
        constexpr std::array kinds={"frame","button","buttons","checkbox","radio","switch","slider","progress"};
        if (std::find(kinds.begin(),kinds.end(),kind)==kinds.end())
            throw std::invalid_argument("Unknown component kind");
        auto readMode=[&](const char* key) {
            if (!q.has(key)) return string(kind=="frame" ? "mirror" : "stretch");
            auto value=q.getStr(key);
            if (ui::patch::mode(value)>=ui::patch::Mode::Hidden)
                throw std::invalid_argument("Invalid component mode "+string(key));
            return value;
        };
        horizontal=readMode("horizontal");
        vertical=readMode("vertical");
        centerMode=readMode("centerMode");
        for (auto& [k,v] : q.members()) {
            if ((kind=="frame" || kind=="button") &&
                (k=="horizontal" || k=="vertical" || k=="centerMode")) continue;
            if (k=="kind") continue;
            if (k=="border" || k=="ornament" || k=="surface" || k=="mark") {
                Color c;
                if (!lib::app::colorToken(v.str()) || !splash::parseColor(v.str(),c))
                    throw std::invalid_argument("Expected #RRGGBB for "+k);
                (k=="border" ? border : k=="surface" ? surface : k=="mark" ? mark : ornament)=c;
                continue;
            }
            if (kind!="buttons") {
                if (k=="width" || k=="height" || k=="state") continue;
                if (k=="value" && (kind=="slider" || kind=="progress")) continue;
                if (v.type()==Json::Type::Bool && ((k=="transparent" && kind=="frame") ||
                    (k=="checked" && (kind=="checkbox" || kind=="radio" || kind=="switch")))) continue;
            }
            throw std::invalid_argument("Unsupported component option "+k);
        }
        state=q.getStr("state",q.has("state") ? "" : "normal");
        if (std::find(states.begin(),states.end(),state)==states.end())
            throw std::invalid_argument("Invalid component state");
        const int dw=kind=="frame" ? 520 : kind=="button" ? 240 : kind=="radio" || kind=="checkbox" ? 64 :
                     kind=="switch" ? 112 : 360;
        w=integer(q,"width",dw,1,4096/scale)*scale;
        h=integer(q,"height",kind=="frame" ? 300 : kind=="button" ? 80 : 64,1,4096/scale)*scale;
        checked=q.getBool("checked",true);
        transparent=q.getBool("transparent");
        value=integer(q,"value",65,0,100);
    }
};

Image crop(const Image& src,int x,int y,int w,int h) {
    Image part=branding::makeImage(w,h);
    for (int j=0;j<h;++j) std::copy_n(src.px(x,y+j),w*4,part.px(0,j));
    return part;
}

// Keep painted shading and specular highlights when changing a material.
void tint(Image& part,const std::optional<Color>& color,bool solid,const string& state) {
    if (!color && state=="normal") return;
    for (size_t i=0;i<part.rgba.size();i+=4) {
        auto* p=part.rgba.data()+i;
        if (!p[3]) continue;
        Color c{p[0]/255.f,p[1]/255.f,p[2]/255.f};
        if (color) {
            float v=std::max({c.r,c.g,c.b});
            c=solid ? *color : v<.64f ? blend(black,*color,v/.64f) : blend(*color,white,(v-.64f)/.36f);
        }
        if (state=="hover") c=blend(c,white,.18f);
        if (state=="pressed") c=blend(c,black,.28f);
        if (state=="disabled") {
            float y=c.r*.3f+c.g*.59f+c.b*.11f;
            c=blend({y,y,y},black,.24f);
            p[3]=uint8_t(p[3]*.68f);
        }
        auto bits=c.rgba8();
        for (int k=0;k<3;++k) p[k]=uint8_t(bits>>(8*k));
    }
}

Json rect(int x,int y,int w,int h) {
    Json r=Json::object();
    r.set("x",num(x)); r.set("y",num(y)); r.set("width",num(w)); r.set("height",num(h));
    return r;
}

struct Builder {
    UiSheet& out;
    const Sources& src;
    int scale;
    Json parts=Json::object(), sprites=Json::object();
    Builder(UiSheet& sheet,const Sources& sources,int density) : out(sheet), src(sources), scale(density) {}
    bool record=true;
    string rules,runtime;

    void add(string id,Image part,int x,int y,int w,int h,string mode="fit",float unit=1) {
        if (record) {
            Json placement=rect(x,y,w,h);
            placement.set("index",num(int(out.parts.size())));
            placement.set("file",Json::string("part-"+id+".png"));
            placement.set("mode",Json::string(mode));
            placement.set("sourceWidth",num(part.width));
            placement.set("sourceHeight",num(part.height));
            placement.set("unit",Json::number(double(unit),7));
            parts.set(id,std::move(placement));
        }
        if (w>0 && h>0) {
            if (mode!="fit" && mode!="hidden") {
                const auto kind=ui::patch::mode(mode.substr(0,mode.find('-')));
                bool xAxis=mode.ends_with("-x") || mode.ends_with("-xy");
                bool yAxis=mode.ends_with("-y") || mode.ends_with("-xy");
                const ui::patch::Axis xs(kind,w,part.width,unit),ys(kind,h,part.height,unit);
                Image strip;
                if (!xAxis || !yAxis) strip=branding::resize(part,xAxis ? part.width : w,yAxis ? part.height : h);
                const Image& source=xAxis && yAxis ? part : strip;
                for (int row=0;row<h;++row) {
                    const int v=yAxis ? ys.sample(row,part.height) : row;
                    for (int col=0;col<w;++col) {
                        const int u=xAxis ? xs.sample(col,part.width) : col;
                        std::copy_n(source.px(u,v),4,out.image.px(x+col,y+row));
                    }
                }
            } else if (mode!="hidden") {
                if (part.width==w && part.height==h) branding::blit(out.image,part,x,y);
                else branding::blit(out.image,branding::resize(part,w,h),x,y);
            }
        }
        if (record) out.parts.push_back(std::move(part));
    }

    void registerSprite(const string& id,int x,int y,int w,int h,const string& selector) {
        Json r=rect(x,y,w,h);
        r.set("border",num(0));
        sprites.set(id,std::move(r));
        out.rcss+="  "+id+":";
        for (int v : {x,y,w,h}) out.rcss+=" "+std::to_string(v)+"px";
        out.rcss+=";\n";
        rules+=selector+" { decorator: image("+id+" contain); }\n";
    }

    // A material boundary is independent of the mechanical cut lines.
    // Blend near the transition to keep the engraved details continuous.
    Image material(const Options& o,bool panel) const {
        Image art=panel ? src.frame : src.button;
        if (o.border || o.surface || o.ornament) {
            for (int y=0;y<art.height;++y) for (int x=0;x<art.width;++x) {
                auto* p=art.px(x,y);
                if (!p[3]) continue;
                float dx=float(std::min(x,art.width-1-x));
                float dy=float(std::min(y,art.height-1-y));
                float edge=std::min(dx,dy);
                auto weight=[](float d) { return std::clamp(.5f+d,0.f,1.f); };
                float face,decor;
                if (src.illustrated) {
                    face=panel ? weight((edge-55)/15) :
                        weight(std::min((dx-112)/18,(dy-25)/13));
                    float mid=panel ? std::max(dx,dy) : dx;
                    decor=panel ? std::max(weight((mid-92)/16),weight((63-mid)/16)) :
                                  weight((103-dx)/27);
                } else {
                    face=weight((edge-(src.flat ? 9 : 12))/4);
                    decor=weight((panel ? 41-std::max(dx,dy) : 39-dx)/12);
                }
                Color c{p[0]/255.f,p[1]/255.f,p[2]/255.f};
                float v=std::max({c.r,c.g,c.b});
                auto dye=[&](std::optional<Color> target) {
                    if (!target) return c;
                    if (src.flat) return *target;
                    if (!src.illustrated)
                        return blend(*target,v>.92f ? white : black,std::min(.28f,std::abs(v-.92f)*.38f));
                    return v<.64f ? blend(black,*target,v/.64f) : blend(*target,white,(v-.64f)/.36f);
                };
                auto line=o.border;
                if (!line && !src.illustrated) line=o.surface;
                Color rim=blend(dye(line),dye(o.ornament ? o.ornament : line),decor);
                auto color=blend(rim,dye(o.surface),face).rgba8();
                for(int k=0;k<3;++k) p[k]=uint8_t(color>>(k*8));
            }
        }
        tint(art,{},src.flat,o.state);
        return art;
    }

    void patchControl(const Options& o,bool panel) {
        using ui::patch::Layout;
        using ui::patch::Rect;
        const int border=src.illustrated ? 68 : 48;
        const int crest=src.illustrated ? 84 : 48;
        const int offset=(256-crest)/2;
        const int side=src.illustrated ? 121 : 48;
        const int band=src.illustrated ? 36 : 20;
        const Layout layout=panel ?
            Layout{{0,0,256,256},{border,border,256-2*border,256-2*border},{offset,offset,crest,crest},{96,96,64,64}} :
            Layout{{0,0,320,128},{side,band,320-2*side,128-2*band}};
        const int resolution=panel || !src.illustrated ? 2 : 1;
        auto art=material(o,panel);
        const string center=o.transparent ? "hidden" : o.centerMode;
        layout.visit(o.w,o.h,float(scale)/resolution,[&](int i,int j,Rect s,Rect d,float unit) {
            const bool face=i==2 && j==2;
            string name;
            if (panel) {
                const char* cols[]={"left","west","crest","east","right"};
                const char* rows[]={"top","north","crest","south","bottom"};
                name=face ? "center" : (j==0 || j==4) ? string(rows[j])+"-"+cols[i] : string(cols[i])+"-"+rows[j];
            } else {
                name=string(j==0 ? "top" : j==4 ? "bottom" : "middle")+"-"+(i==0 ? "left" : i==4 ? "right" : "face");
            }
            string mode=face ? center : i%2 ? o.horizontal : j%2 ? o.vertical : "stretch";
            if (mode=="stretch") mode="fit";
            else if (mode!="hidden") mode+=face ? "-xy" : i%2 ? "-x" : "-y";
            add(name,crop(art,s.x,s.y,s.w,s.h),d.x,d.y,d.w,d.h,mode,unit);
        });
        if (!record) return;
        out.patch=std::move(art);
        const string id="kit-"+o.kind;
        runtime="@spritesheet "+id+"-patch {\n  src: patch.png;\n  resolution: "+std::to_string(resolution)+"x;\n";
        auto sprite=[&](const char* suffix,Rect r) {
            runtime+="  "+id+suffix+":";
            for (int v : {r.x,r.y,r.w,r.h}) runtime+=" "+std::to_string(v)+"px";
            runtime+=";\n";
        };
        sprite("-outer",layout.outer);
        sprite("-inner",layout.inner);
        if (panel) {
            sprite("-crest",layout.crest);
            sprite("-fill",layout.fill);
        }
        runtime+="}\n\n."+id+" { decorator: patch("+id+"-outer, "+id+"-inner, "+o.horizontal+", "+o.vertical+", "+center;
        if (panel) runtime+=", "+id+"-crest, "+id+"-fill";
        runtime+="); }\n";
        out.manifest.set("patch",Json::string("patch.png"));
    }

    // Rounded tracks and knobs are authored at their target resolution.
    // The alpha transition is one output pixel even for a fractional radius.
    Image plate(int w,int h,Color color,Color rim,const string& state) const {
        auto layer=branding::makeImage(w,h);
        float radius=.5f*std::min(w,h);
        for (int y=0;y<h;++y) for (int x=0;x<w;++x) {
            float dx=std::max(0.f,std::abs(x+.5f-w*.5f)-w*.5f+radius);
            float dy=std::max(0.f,std::abs(y+.5f-h*.5f)-h*.5f+radius);
            float d=radius-std::sqrt(dx*dx+dy*dy);
            if (d<-.5f) continue;
            const float edge=std::min(3.f*scale,radius*.14f);
            Color face=color;
            if (!src.flat) {
                const float t=(y+.5f)/h;
                face=t<.5f ? blend(color,white,(.5f-t)*.45f) : blend(color,black,(t-.5f)*.45f);
            }
            Color c=d<edge ? rim : face;
            c.a=std::clamp(d+.5f,0.f,1.f);
            const auto v=c.rgba8();
            for (int k=0;k<4;++k) layer.px(x,y)[k]=uint8_t(v>>(k*8));
        }
        tint(layer,{},src.flat,state);
        return layer;
    }

    void indicator(const Options& o) {
        const auto color=o.mark.value_or(src.accent);
        const auto rim=o.border.value_or(src.trim);
        const auto back=o.surface.value_or(src.base);
        const int d=std::min(o.w,o.h);
        if (o.kind=="checkbox" || o.kind=="radio") {
            if (o.kind=="radio") {
                add("ring",plate(d,d,back,rim,o.state),(o.w-d)/2,(o.h-d)/2,d,d);
            } else {
                Image base=material(o,true);
                add("box",std::move(base),(o.w-d)/2,(o.h-d)/2,d,d);
            }
            auto check=o.kind=="checkbox";
            auto id=check ? "tick" : "dot";
            Image mark=glyph(id,color);
            tint(mark,{},src.flat,o.state);
            const int size=std::max(1,d*(check ? 68 : 60)/100);
            add(id,std::move(mark),(o.w-size)/2,(o.h-size)/2,size,size,o.checked ? "fit" : "hidden");
            return;
        }
        const bool toggle=o.kind=="switch", bar=o.kind=="progress";
        const bool vertical=o.h>o.w;
        const int length=std::max(o.w,o.h);
        const int track=bar || toggle ? d : std::max(1,d*2/5);
        auto layer=[&](string name,int pos,int size,int thick,Color face,Color outline,bool visible=true) {
            int offset=(d-thick)/2;
            int x=vertical ? offset : pos, y=vertical ? pos : offset;
            int w=vertical ? thick : size, h=vertical ? size : thick;
            add(name,plate(w,h,face,outline,o.state),x,y,w,h,visible ? "fit" : "hidden");
        };
        layer("track",0,length,track,back,rim);
        const int pad=std::min(3*scale,(track-1)/2);
        int value=toggle ? (o.checked ? 100 : 0) : o.value;
        int filled=std::max(1,int(std::round((length-2*pad)*(value/100.))));
        layer("fill",vertical ? length-pad-filled : pad,filled,track-2*pad,color,
              src.flat ? color : blend(color,white,.15f),value>0);
        if (!bar) {
            const int thumb=toggle ? d-2*pad : d;
            const int pos=int(std::round((length-d)*(value/100.)))+(toggle ? pad : 0);
            layer("thumb",vertical ? length-thumb-pos : pos,thumb,thumb,o.ornament.value_or(white),rim);
        }
    }

    // Four columns share layout metrics per role. No text is baked into the
    // art, so labels can be localized and controls can be bound independently.
    void buttons(const Options& options) {
        struct Role { const char* id; int w,h; Color color; };
        const auto a=options.surface.value_or(src.accent);
        const auto base=src.base;
        const Role roles[]={
            {"primary",272,80,a},{"secondary",244,72,blend(a,base,.68f)},
            {"confirm",208,64,blend({.1f,.77f,.41f},a,.14f)},
            {"cancel",184,60,blend(base,white,.19f)},
            {"danger",216,68,blend({.92f,.12f,.18f},a,.1f)},
            {"buy",232,76,blend({1,.57f,.06f},a,.16f)},
            {"tab",176,52,blend(a,base,.32f)},{"compact",128,44,a},
            {"back",64,64,base},{"next",64,64,a},{"play",76,76,a},{"pause",76,76,base},
            {"plus",52,52,a},{"minus",52,52,base},{"menu",60,60,a},{"close",60,60,{.76f,.11f,.2f}}
        };
        int height=0;
        for (auto& role:roles) height+=(role.h+6)*scale;
        out.image=branding::makeImage(4*280*scale,height);
        int row=0;
        for (auto& role:roles) {
            for (int i=0;i<4;++i) {
                const int w=role.w*scale,h=role.h*scale;
                Image layer=branding::makeImage(w,h);
                Options o=options;
                o.state=states[i];
                o.w=w;
                o.h=h;
                o.surface=role.color;
                if (w!=h) {
                    UiSheet separate;
                    separate.image=std::move(layer);
                    Builder b{separate,src,scale};
                    b.record=false;
                    b.patchControl(o,false);
                    layer=std::move(separate.image);
                } else {
                    Image background=material(o,true);
                    layer=branding::resize(background,w,h);
                    int size=w*(src.illustrated ? 48 : 65)/100;
                    Image icon=glyph(role.id,o.mark.value_or(white));
                    tint(icon,{},src.flat,o.state);
                    branding::blit(layer,branding::resize(icon,size,size),(w-size)/2,(h-size)/2);
                }
                string id=string(role.id)+"-"+states[i];
                int x=(i*280+4)*scale,y=row+3*scale;
                add(id,std::move(layer),x,y,w,h);
                string baseClass=".kit-"+string(role.id);
                const char* suffix[]={"",":hover",":active",":disabled"};
                registerSprite("kit-"+id,x,y,w,h,".kit-"+id+", "+baseClass+suffix[i]);
            }
            row+=(role.h+6)*scale;
        }
    }
};
} // namespace

// GPU-TWIN: exempt — bounded offline authoring of individual UI assets.
void compose(UiSheet& sheet,const Sources& sources,const Json& q,int scale) {
    Options o(q,scale);
    Builder b{sheet,sources,scale};
    sheet.rcss="@spritesheet kit {\n  src: sprites.png;\n  resolution: "+std::to_string(scale)+"x;\n";
    if (o.kind=="buttons") b.buttons(o);
    else {
        sheet.image=branding::makeImage(o.w,o.h);
        if (o.kind=="frame" || o.kind=="button") b.patchControl(o,o.kind=="frame");
        else b.indicator(o);
        b.registerSprite("kit-"+o.kind,0,0,o.w,o.h,".kit-"+o.kind+(b.runtime.empty() ? "" : "-baked"));
    }
    sheet.rcss+="}\n\n"+b.runtime+b.rules;
    sheet.manifest.set("component",q);
    sheet.manifest.set("width",num(sheet.image.width));
    sheet.manifest.set("height",num(sheet.image.height));
    sheet.manifest.set("sprites",std::move(b.sprites));
    sheet.manifest.set("parts",std::move(b.parts));
}
} // namespace aiverse::art2d::controls
