#include "UiPatch.h"
#include <RmlUi/Core.h>
#include <RmlUi/Core/Decorator.h>
#include <RmlUi/Core/ComputedValues.h>
#include <RmlUi/Core/PropertyDefinition.h>
#include <RmlUi/Core/Spritesheet.h>

namespace aiverse::ui {
namespace {
using namespace patch;

struct Patch final : Rml::Decorator {
    Layout layout;
    Mode horizontal,vertical,center;
    float scale;

    Rml::DecoratorDataHandle GenerateElementData(Rml::Element* element,Rml::BoxArea area) const override {
        const auto texture=GetTexture().GetDimensions();
        const auto& outer=layout.outer;
        if (outer.x+outer.w>texture.x || outer.y+outer.h>texture.y) return 0;
        const auto box=element->GetRenderBox(area);
        const auto offset=box.GetFillOffset();
        const auto size=box.GetFillSize().Round();
        if (!(size.x>0 && size.y>0 && size.x<=1e7f && size.y<=1e7f)) return 0;
        const auto& computed=element->GetComputedValues();
        auto color=computed.image_color().ToPremultiplied(computed.opacity());
        const float density=scale*Rml::ElementUtilities::GetDensityIndependentPixelRatio(element);
        Rml::Mesh mesh;
        layout.visit(int(size.x),int(size.y),density,[&](int i,int j,Rect s,Rect d,float unit) {
            if (!s.w || !s.h || !d.w || !d.h) return;
            bool face=i==2 && j==2;
            if (face && center==Mode::Hidden) return;
            Axis x(face ? center : i%2 ? horizontal : Mode::Stretch,d.w,s.w,unit);
            Axis y(face ? center : j%2 ? vertical : Mode::Stretch,d.h,s.h,unit);
            for (int row=0;row<y.count;++row) for (int col=0;col<x.count;++col) {
                auto u=x.span(col),v=y.span(row);
                const int index=int(mesh.vertices.size());
                auto vertex=[&](float px,float py,float a,float b) {
                    Rml::Vertex vert;
                    vert.colour=color;
                    vert.position=offset+Rml::Vector2f(d.x+px,d.y+py);
                    vert.tex_coord={(s.x+a*s.w)/texture.x,(s.y+b*s.h)/texture.y};
                    mesh.vertices.push_back(vert);
                };
                vertex(u.start,v.start,u.uv0,v.uv0);
                vertex(u.end,v.start,u.uv1,v.uv0);
                vertex(u.start,v.end,u.uv0,v.uv1);
                vertex(u.end,v.end,u.uv1,v.uv1);
                for (int k : {0,2,1,1,2,3}) mesh.indices.push_back(index+k);
            }
        });
        if (mesh.indices.empty()) return 0;
        auto* geometry=new Rml::Geometry(element->GetRenderManager()->MakeGeometry(std::move(mesh)));
        return reinterpret_cast<Rml::DecoratorDataHandle>(geometry);
    }
    void ReleaseElementData(Rml::DecoratorDataHandle h) const override {
        delete reinterpret_cast<Rml::Geometry*>(h);
    }
    void RenderElement(Rml::Element* element,Rml::DecoratorDataHandle h) const override {
        if (h) reinterpret_cast<Rml::Geometry*>(h)->Render(element->GetAbsoluteOffset(Rml::BoxArea::Border),GetTexture());
    }
    bool bind(const Rml::Spritesheet& sheet,Rml::RenderManager& renderer) {
        scale=sheet.display_scale;
        return AddTexture(sheet.texture_source.GetTexture(renderer))>=0;
    }
};

struct PatchInstancer final : Rml::DecoratorInstancer {
    Rml::PropertyId ids[7];
    PatchInstancer() {
        int i=0;
        for (auto key : {"outer","inner","horizontal","vertical","center","crest","fill"}) {
            ids[i]=RegisterProperty(key,i>=2 && i<=4 ? "stretch" : "").AddParser("string").GetId();
            ++i;
        }
        RegisterShorthand("decorator","outer, inner, horizontal?, vertical?, center?, crest?, fill?",
                          Rml::ShorthandType::RecursiveCommaSeparated);
    }

    Rml::SharedPtr<Rml::Decorator> InstanceDecorator(const Rml::String&,const Rml::PropertyDictionary& properties,
                                                     const Rml::DecoratorInstancerInterface& sheets) override {
        auto get=[&](int i) { return properties.GetProperty(ids[i])->Get<Rml::String>(); };
        auto patch=Rml::MakeShared<Patch>();
        patch->horizontal=mode(get(2));
        patch->vertical=mode(get(3));
        patch->center=mode(get(4));
        if (patch->horizontal>=Mode::Hidden || patch->vertical>=Mode::Hidden || patch->center==Mode::Invalid)
            return nullptr;

        const auto* outer=sheets.GetSprite(get(0));
        if (!outer) return nullptr;
        auto read=[&](int i,Rect& result) {
            const auto name=get(i);
            if (i>=5 && name.empty()) return true;
            const auto* sprite=sheets.GetSprite(name);
            if (!sprite || sprite->sprite_sheet!=outer->sprite_sheet) return false;
            const auto& r=sprite->rectangle;
            for (float v : {r.Left(),r.Top(),r.Width(),r.Height()})
                if (!(v>=0 && v<=1e7f && v==std::floor(v))) return false;
            result={int(r.Left()),int(r.Top()),int(r.Width()),int(r.Height())};
            return result.w>0 && result.h>0;
        };
        auto& layout=patch->layout;
        if (!read(0,layout.outer) || !read(1,layout.inner) || !read(5,layout.crest) ||
            !read(6,layout.fill) || !layout.valid() || !patch->bind(*outer->sprite_sheet,sheets.GetRenderManager()))
            return nullptr;
        // Each side of an ornament must have a nonempty rail to extend.
        const auto& c=layout.crest;
        const auto& r=layout.inner;
        if (c.w && (c.x==r.x || c.y==r.y || c.x+c.w==r.x+r.w || c.y+c.h==r.y+r.h))
            return nullptr;
        return patch;
    }
};
} // namespace

void registerUiPatch() {
    // The property parsers belong to this particular RmlUi initialization.
    static std::unique_ptr<PatchInstancer> instancer;
    instancer=std::make_unique<PatchInstancer>();
    Rml::Factory::RegisterDecoratorInstancer("patch",instancer.get());
}
} // namespace aiverse::ui
