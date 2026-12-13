#include "engine/ui/UiPatch.h"
#include "tools/art2d/UiSprites.h"
#include "tools/aiversebuild/UiSpriteSheets.h"
#include "tests/AlwaysCheck.h"
#include <RmlUi/Core.h>
#include <RmlUi/Core/FontEngineInterface.h>
#include <RmlUi/Core/Spritesheet.h>
#include <iostream>
#include <set>

using namespace aiverse;
namespace {
// Observe actual decorator submissions. No GPU or app session is required.
struct Sheets : Rml::RenderInterface {
    int scale = 1, height = 224, draws = 0;
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> v, Rml::Span<const int> i) override {
        AIVERSE_TEST_CHECK(v.size() && i.size());
        return 1;
    }
    void RenderGeometry(Rml::CompiledGeometryHandle, Rml::Vector2f, Rml::TextureHandle texture) override {
        if (texture) ++draws;
    }
    void ReleaseGeometry(Rml::CompiledGeometryHandle) override {}
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size, const Rml::String& source) override {
        AIVERSE_TEST_CHECK(source.ends_with("sprites.png"));
        size = {640*scale,height*scale};
        return 1;
    }
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>, Rml::Vector2i) override { return 0; }
    void ReleaseTexture(Rml::TextureHandle) override {}
    void EnableScissorRegion(bool) override {}
    void SetScissorRegion(Rml::Rectanglei) override {}
};

// Capture the mesh submitted by a real RmlUi document before and after resize.
void testRuntimePatch(bool panel,bool transparent) {
    art2d::UiRecipe recipe{"illustrated",{},1,7u,1};
    const std::string kind=panel ? "frame" : "button";
    recipe.component=Json::parse("{\"kind\":\""+kind+"\",\"horizontal\":\"repeat\",\"vertical\":\"mirror\",\"centerMode\":\"round\""+
                                  (transparent ? ",\"transparent\":true}" : "}"));
    auto sheet=art2d::bakeUiSprites(recipe);
    auto paths=build::uiSpriteSheetImages(sheet.rcss,"ui/example/sprites.rcss");
    AIVERSE_TEST_CHECK(paths.size()==2 && paths[1]=="ui/example/patch.png");
    struct Renderer : Sheets {
        Rml::Vector2i dimensions;
        std::vector<Rml::Vertex> mesh;
        int compiles=0;
        Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> v,Rml::Span<const int> idx) override {
            AIVERSE_TEST_CHECK(v.size()%4==0 && idx.size()==v.size()/4*6 && v.size()<=18500);
            mesh.assign(v.begin(),v.end());
            ++compiles;
            return 1;
        }
        Rml::TextureHandle LoadTexture(Rml::Vector2i& size,const Rml::String& source) override {
            AIVERSE_TEST_CHECK(source.ends_with("patch.png"));
            size=dimensions;
            return 1;
        }
    } renderer;
    renderer.dimensions={sheet.patch.width,sheet.patch.height};
    Rml::FontEngineInterface font;
    Rml::SetFontEngineInterface(&font);
    Rml::SetRenderInterface(&renderer);
    AIVERSE_TEST_CHECK(Rml::Initialise());
    ui::registerUiPatch();
    auto* context=Rml::CreateContext("patch",{1200,900});
    auto* doc=context->LoadDocumentFromMemory("<rml><head><style>"+sheet.rcss+
        "div { display: block; height: 407px; }</style></head><body><div id='p' class='kit-"+kind+"'></div></body></rml>");
    AIVERSE_TEST_CHECK(doc && doc->GetElementById("p"));
    doc->Show();
    for (int width : {713,945,21}) {
        doc->GetElementById("p")->SetProperty("width",std::to_string(width)+"px");
        context->Update();
        int prev=renderer.draws;
        context->Render();
        AIVERSE_TEST_CHECK(renderer.draws==prev+1);
        auto& mesh=renderer.mesh;
        double area=0;
        bool mirrored=false,partial=false;
        for (size_t i=0;i<mesh.size();i+=4) {
            auto a=mesh[i], b=mesh[i+3];
            AIVERSE_TEST_CHECK(a.position.x>=0 && a.position.y>=0 && b.position.x<=width && b.position.y<=407);
            for (auto uv : {a.tex_coord,b.tex_coord})
                AIVERSE_TEST_CHECK(uv.x>=0 && uv.x<=1 && uv.y>=0 && uv.y<=1);
            area+=(b.position.x-a.position.x)*(b.position.y-a.position.y);
            mirrored|=b.tex_coord.y<a.tex_coord.y;
            if (a.position.y==0 && a.position.x>0 && b.position.x<width) {
                float texels=(b.tex_coord.x-a.tex_coord.x)*sheet.patch.width;
                if (texels>0 && texels<(panel ? 18 : 78)-.01) partial=true;
            }
        }
        const int cap=std::min(34,int(std::round(width*68./256)));
        int expected=width*407-(transparent ? (width-2*cap)*(407-2*cap) : 0);
        AIVERSE_TEST_CHECK(std::abs(area-expected)<1.);
        if (width==713) AIVERSE_TEST_CHECK(mirrored && partial);
        int compiled=renderer.compiles;
        context->Render();
        AIVERSE_TEST_CHECK(renderer.compiles==compiled && renderer.draws==prev+2);
    }
    if (panel && !transparent) {
        context->SetDensityIndependentPixelRatio(2.f);
        auto* target=doc->GetElementById("p");
        target->SetProperty("width","600px");
        target->SetProperty("decorator","patch(kit-frame-outer, kit-frame-inner)");
        context->Update();
        int before=renderer.draws;
        context->Render();
        AIVERSE_TEST_CHECK(renderer.draws==before+1 && renderer.mesh.size()==9*4);
        AIVERSE_TEST_CHECK(renderer.mesh[0].position.x==68 && renderer.mesh[0].position.y==68);
    }
    Rml::Shutdown();
    std::cout << kind << " transparent=" << transparent << " resize, UVs, coverage, one cached draw PASS\n";
}

void exercise(const art2d::UiSheet& sheet, int scale) {
    const auto& sprites = sheet.manifest["sprites"];
    const bool expanded = sheet.manifest.getBool("expanded");
    const int count = expanded ? 59 : 19;
    const int height = expanded ? 480 : 224;
    AIVERSE_TEST_CHECK(sprites.size()==size_t(count) && sprites.has("kit-coin") && sprites.has("kit-disabled"));
    AIVERSE_TEST_CHECK(sheet.image.width==640*scale && sheet.image.height==height*scale);
    auto paths = build::uiSpriteSheetImages(sheet.rcss,"ui/example/sprites.rcss");
    AIVERSE_TEST_CHECK(paths.size()==1 && paths.front()=="ui/example/sprites.png");
    Sheets renderer;
    renderer.scale = scale;
    renderer.height = height;
    Rml::FontEngineInterface font;
    Rml::SetFontEngineInterface(&font);
    Rml::SetRenderInterface(&renderer);
    AIVERSE_TEST_CHECK(Rml::Initialise());
    auto* context = Rml::CreateContext("sprites",{800,72*count+100});
    AIVERSE_TEST_CHECK(context);
    std::string html = "<rml><head><style>"+sheet.rcss+"div { display: block; width: 120px; height: 72px; }</style></head><body>";
    for (const auto& entry : sprites.members()) html += "<div class=\""+entry.first+"\"></div>";
    auto* doc = context->LoadDocumentFromMemory(html+"</body></rml>");
    AIVERSE_TEST_CHECK(doc && doc->GetStyleSheet());
    doc->Show();
    context->Update();
    context->Render();
    AIVERSE_TEST_CHECK(renderer.draws==count);
    std::set<std::string> tiles;
    for (const auto& [id,rect] : sprites.members()) {
        auto sprite = doc->GetStyleSheet()->GetSprite(id);
        AIVERSE_TEST_CHECK(sprite && sprite->sprite_sheet->display_scale==1.f/scale);
        int x = int(rect.getInt("x")), y = int(rect.getInt("y"));
        int w = int(rect.getInt("width")), h = int(rect.getInt("height")), b = int(rect.getInt("border"));
        AIVERSE_TEST_CHECK(x>=0 && y>=0 && w>2*b && h>2*b && x+w<=sheet.image.width && y+h<=sheet.image.height);
        auto r = sprite->rectangle;
        AIVERSE_TEST_CHECK(r.Left()==x && r.Top()==y && r.Width()==w && r.Height()==h);
        if (b) {
            auto inner = doc->GetStyleSheet()->GetSprite(id+"-inner");
            AIVERSE_TEST_CHECK(inner && inner->rectangle.Left()==x+b && inner->rectangle.Top()==y+b);
            AIVERSE_TEST_CHECK(inner->rectangle.Width()==w-2*b && inner->rectangle.Height()==h-2*b);
        }
        AIVERSE_TEST_CHECK(sheet.image.px(x,y)[3]==0);
        if (sheet.manifest.has("seed")) {
            for (int i=x; i<x+w; ++i)
                AIVERSE_TEST_CHECK(!sheet.image.px(i,y)[3] && !sheet.image.px(i,y+h-1)[3]);
            for (int j=y; j<y+h; ++j)
                AIVERSE_TEST_CHECK(!sheet.image.px(x,j)[3] && !sheet.image.px(x+w-1,j)[3]);
        }
        std::string bytes;
        int filled = 0;
        for (int j=y; j<y+h; ++j) {
            bytes.append(reinterpret_cast<const char*>(sheet.image.px(x,j)),size_t(w)*4);
            for (int i=x; i<x+w; ++i) filled += sheet.image.px(i,j)[3]>0;
        }
        AIVERSE_TEST_CHECK(filled>w*h/10 && tiles.insert(bytes).second);
    }
    Rml::Shutdown();
}
} // namespace

#include "ui_controls.inc"

int main() {
    using namespace ui::patch;
    // Whole copies, natural cropped tail, mirrored endpoints, bounded worst case.
    Axis fitted(Mode::Round,23,8,1), repeated(Mode::Repeat,23,8,1), mirrored(Mode::Mirror,23,8,1);
    AIVERSE_TEST_CHECK(fitted.count==3 && fitted.span(2).end==23 && fitted.span(2).uv1>.999f);
    AIVERSE_TEST_CHECK(repeated.span(2).uv1==.875f && repeated.sample(22,8)==6);
    AIVERSE_TEST_CHECK(mirrored.span(1).uv0==1 && mirrored.span(1).uv1<.001f);
    for (Mode mode : {Mode::Repeat,Mode::Mirror,Mode::Round}) {
        Axis axis(mode,100000,1,.5f);
        AIVERSE_TEST_CHECK(axis.count<=64 && axis.span(axis.count-1).end==100000);
    }
    testRuntimePatch(true,false);
    testRuntimePatch(true,true);
    testRuntimePatch(false,false);
    testControls();
    std::set<std::string> pngs;
    for (auto style : {"candy","pixel","relic","neon"}) {
        for (int scale : {1,2}) {
            art2d::UiRecipe recipe{style,{},scale};
            auto sheet = art2d::bakeUiSprites(recipe);
            exercise(sheet,scale);
            AIVERSE_TEST_CHECK(pngs.insert(branding::encodePng(sheet.image)).second);
            AIVERSE_TEST_CHECK(art2d::bakeUiSprites(recipe).image.rgba==sheet.image.rgba);
            std::cout << style << " " << scale << "x: 19 RmlUi decorator draws\n";
        }
    }
    std::set<std::string> silhouettes, designs;
    for (uint32_t seed : {0u,1u,2u,3u,4u,5u,6u,7u,UINT32_MAX}) {
        auto sheet = art2d::bakeUiSprites({"auto","#3377ab",1,seed});
        const auto& meta = sheet.manifest;
        AIVERSE_TEST_CHECK(meta.getInt("seed",-1)==seed && meta.getStr("accent")=="#3377ab");
        AIVERSE_TEST_CHECK(designs.insert(meta["design"].dump()).second);
        std::string alpha;
        for (size_t i=3; i<sheet.image.rgba.size(); i+=4) alpha.push_back(char(sheet.image.rgba[i]));
        silhouettes.insert(alpha);
        exercise(sheet,1);
    }
    AIVERSE_TEST_CHECK(silhouettes.size()>=5);
    auto fresh = art2d::bakeUiSprites({"auto",{},2});
    exercise(fresh,2);
    auto replay = art2d::bakeUiSprites({"auto",fresh.manifest.getStr("accent"),2,
                                       uint32_t(fresh.manifest.getInt("seed"))});
    AIVERSE_TEST_CHECK(replay.image.rgba==fresh.image.rgba && replay.rcss==fresh.rcss && replay.manifest==fresh.manifest);
    auto small = art2d::bakeUiSprites({"auto",{},1,uint32_t(fresh.manifest.getInt("seed"))});
    AIVERSE_TEST_CHECK(small.manifest["design"]==fresh.manifest["design"]);
    std::cout << "Auto: " << silhouettes.size() << " distinct alpha masks at one accent, exact seed replay and scale stability\n";
    for (auto style : {"auto","candy","neon","relic","pixel","modern","flat","illustrated"}) {
        art2d::UiRecipe recipe{style,{},1};
        if (recipe.style=="auto" || recipe.style=="illustrated") recipe.seed=7;
        auto basic=art2d::bakeUiSprites(recipe);
        recipe.expanded=true;
        auto full=art2d::bakeUiSprites(recipe);
        exercise(full,1);
        AIVERSE_TEST_CHECK(std::equal(basic.image.rgba.begin(),basic.image.rgba.end(),full.image.rgba.begin()));
        for (auto id : {"kit-coal","kit-iron-ore","kit-apple","kit-gear","kit-orb"})
            AIVERSE_TEST_CHECK(full.manifest["sprites"].has(id));
        if (recipe.style=="illustrated") {
            AIVERSE_TEST_CHECK(pngs.insert(branding::encodePng(full.image)).second);
            AIVERSE_TEST_CHECK(art2d::bakeUiSprites(recipe).image.rgba==full.image.rgba);
            recipe.scale=2;
            exercise(art2d::bakeUiSprites(recipe),2);
        }
        std::cout << style << " expanded: 59 distinct RmlUi draws, basic cells preserved\n";
    }
    auto gallery=art2d::bakeUiIllustratedGallery();
    std::set<std::string> designsRgba;
    for (int i=0;i<100;++i) {
        std::string bytes;
        for (int y=0;y<64;++y) {
            auto* row=gallery.px((i%5)*160,(i/5)*64+y);
            bytes.append(reinterpret_cast<const char*>(row),160*4);
        }
        AIVERSE_TEST_CHECK(designsRgba.insert(bytes).second);
        AIVERSE_TEST_CHECK(gallery.px((i%5)*160+80,(i/5)*64+32)[3]>128);
        if (i%5==0 || i==99) {
            auto pack=art2d::bakeUiSprites({"illustrated",{},1,uint32_t(i+1),i+1});
            AIVERSE_TEST_CHECK(pack.manifest.getInt("variant")==i+1);
            for (int y=0;y<64;++y)
                AIVERSE_TEST_CHECK(std::equal(pack.image.px(0,y),pack.image.px(160,y),gallery.px((i%5)*160,(i/5)*64+y)));
        }
    }
    std::cout << "100 unique designs, gallery matches atlas across 20 families\n";
    auto tinted = art2d::bakeUiSprites({"candy","#1faacd",1});
    AIVERSE_TEST_CHECK(tinted.manifest.getStr("accent")=="#1faacd");
    AIVERSE_TEST_CHECK(tinted.image.rgba!=art2d::bakeUiSprites({}).image.rgba);
    for (auto invalid : {art2d::UiRecipe{"other",{},1}, {"pixel","blue",1}, {"relic",{},3}, {"candy",{},1,0u}, {"illustrated",{},1,0u,101}, {"auto",{},1,0u,7}}) {
        bool rejected = false;
        try { art2d::bakeUiSprites(invalid); }
        catch (const std::invalid_argument&) { rejected = true; }
        AIVERSE_TEST_CHECK(rejected);
    }
}
