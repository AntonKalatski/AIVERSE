// Included by ui_sprites.cpp. Exercise authored parts independently of the RmlUi renderer.
void testControls() {
    auto bake = [](const std::string& options, int scale = 1, const std::string& style = "flat") {
        art2d::UiRecipe recipe{style,{},scale};
        if (style=="illustrated") recipe.seed=17u;
        recipe.component=Json::parse(options);
        auto sheet=art2d::bakeUiSprites(recipe);
        const auto& meta=sheet.manifest;
        const auto& parts=meta["parts"];
        AIVERSE_TEST_CHECK(meta.getInt("width")==sheet.image.width && meta.getInt("height")==sheet.image.height);
        AIVERSE_TEST_CHECK(!sheet.parts.empty() && parts.members().size()==sheet.parts.size());
        std::set<int> indices;
        for (const auto& [id,part] : parts.members()) {
            int i=int(part.getInt("index",-1));
            AIVERSE_TEST_CHECK(i>=0 && size_t(i)<sheet.parts.size() && indices.insert(i).second);
            AIVERSE_TEST_CHECK(part.getStr("file")=="part-"+id+".png");
            const auto& image=sheet.parts[i];
            AIVERSE_TEST_CHECK(image.width>0 && image.width==part.getInt("sourceWidth"));
            AIVERSE_TEST_CHECK(image.height>0 && image.height==part.getInt("sourceHeight"));
            // Tiny destinations may collapse fixed bands to zero pixels.
            int x=int(part.getInt("x",-1)), y=int(part.getInt("y",-1));
            int w=int(part.getInt("width",-1)), h=int(part.getInt("height",-1));
            AIVERSE_TEST_CHECK(x>=0 && y>=0 && w>=0 && h>=0);
            AIVERSE_TEST_CHECK(x+w<=sheet.image.width && y+h<=sheet.image.height);
        }
        return sheet;
    };

    for (const std::string kind : {"frame","button"}) {
        const bool panel=kind=="frame";
        const std::string base="{\"kind\":\""+kind+"\"";
        for (auto [w,h] : {std::pair{1,1},{19,37},{487,123},{47,2048}}) {
            auto sheet=bake(base+",\"width\":"+std::to_string(w)+",\"height\":"+std::to_string(h)+"}",2);
            AIVERSE_TEST_CHECK(sheet.image.width==2*w && sheet.image.height==2*h);
            AIVERSE_TEST_CHECK(sheet.parts.size()==(panel ? 17u : 9u));
            AIVERSE_TEST_CHECK(sheet.patch.width==(panel ? 256 : 320) && sheet.patch.height==(panel ? 256 : 128));
            int area=0;
            for (const auto& entry : sheet.manifest["parts"].members()) {
                const auto& part=entry.second;
                area+=int(part.getInt("width")*part.getInt("height"));
            }
            AIVERSE_TEST_CHECK(area==sheet.image.width*sheet.image.height);
        }

        // Textured artwork makes addressing changes visible even in the middle of a rail.
        const std::string large=base+R"(,"width":713,"height":307)";
        const std::string mode=panel ? "mirror" : "stretch";
        auto original=bake(large+"}",1,"illustrated");
        auto explicitModes=bake(large+",\"horizontal\":\""+mode+"\",\"vertical\":\""+mode+
                                "\",\"centerMode\":\""+mode+"\"}",1,"illustrated");
        AIVERSE_TEST_CHECK(original.image.rgba==explicitModes.image.rgba);
        auto mixed=bake(large+R"(,"horizontal":"repeat","vertical":"round","centerMode":"stretch"})",1,"illustrated");
        AIVERSE_TEST_CHECK(original.patch.rgba==mixed.patch.rgba && original.image.rgba!=mixed.image.rgba);
    }

    auto dyed=bake(R"({"kind":"frame","surface":"#123456","border":"#ff0000","ornament":"#00ff00"})");
    auto center=dyed.image.px(dyed.image.width/2,dyed.image.height/2);
    AIVERSE_TEST_CHECK(center[0]==0x12 && center[1]==0x34 && center[2]==0x56 && center[3]==255);
    auto edge=dyed.patch.px(128,7), corner=dyed.patch.px(24,7);
    AIVERSE_TEST_CHECK(edge[0]>edge[1] && corner[1]>corner[0]);
    auto open=bake(R"({"kind":"frame","transparent":true})");
    AIVERSE_TEST_CHECK(open.image.px(open.image.width/2,open.image.height/2)[3]==0);

    auto buttons=bake(R"({"kind":"buttons"})",1,"modern");
    const auto& sprites=buttons.manifest["sprites"];
    AIVERSE_TEST_CHECK(buttons.parts.size()==64 && sprites.members().size()==64);
    for (const std::string role : {"primary","secondary","confirm","cancel","danger","buy","tab","compact",
                                   "back","next","play","pause","plus","minus","menu","close"}) {
        std::set<std::string> states;   // pixels as bytes: a set of vector<uint8_t> trips gcc 13 -O3 -Wstringop-overread
        for (auto state : {"normal","hover","pressed","disabled"}) {
            const std::string id=role+"-"+state;
            const auto& rect=sprites["kit-"+id];
            const auto& part=buttons.manifest["parts"][id];
            for (auto key : {"x","y","width","height"})
                AIVERSE_TEST_CHECK(rect.getInt(key,-1)==part.getInt(key));
            AIVERSE_TEST_CHECK(states.insert([&] { const auto& px = buttons.parts[part.getInt("index")].rgba; return std::string(px.begin(), px.end()); }()).second);
        }
    }

    for (const std::string kind : {"radio","checkbox","switch"}) {
        const std::string base="{\"kind\":\""+kind+"\",\"mark\":\"#ff0000\",\"checked\":";
        auto on=bake(base+"true}"), off=bake(base+"false}");
        const char* mark=kind=="radio" ? "dot" : kind=="checkbox" ? "tick" : "fill";
        AIVERSE_TEST_CHECK(off.manifest["parts"][mark].getStr("mode")=="hidden");
        AIVERSE_TEST_CHECK(on.manifest["parts"][mark].getStr("mode")!="hidden");
        AIVERSE_TEST_CHECK(on.image.rgba!=off.image.rgba);
        bool hasRed=false;
        for (size_t i=0;i<on.image.rgba.size();i+=4) {
            const auto* p=on.image.rgba.data()+i;
            if (p[0]==255 && !p[1] && !p[2] && p[3]==255) hasRed=true;
        }
        AIVERSE_TEST_CHECK(hasRed);
    }
    auto low=bake(R"({"kind":"slider","width":31,"height":247,"value":0})");
    auto high=bake(R"({"kind":"slider","width":31,"height":247,"value":100})");
    AIVERSE_TEST_CHECK(low.manifest["parts"]["thumb"].getInt("y")==216);
    AIVERSE_TEST_CHECK(high.manifest["parts"]["thumb"].getInt("y")==0);
    auto empty=bake(R"({"kind":"progress","value":0})");
    auto full=bake(R"({"kind":"progress","value":100})");
    AIVERSE_TEST_CHECK(empty.manifest["parts"]["fill"].getStr("mode")=="hidden");
    AIVERSE_TEST_CHECK(full.parts.size()==2 && empty.image.rgba!=full.image.rgba);

    for (auto bad : {
        R"([])", R"({"kind":"unknown"})", R"({"kind":"frame","width":0})",
        R"({"kind":"button","height":2049})", R"({"kind":"frame","width":3.5})",
        R"({"kind":"frame","border":"red"})", R"({"kind":"button","state":"unknown"})",
        R"({"kind":"buttons","width":40})", R"({"kind":"checkbox","checked":1})",
        R"({"kind":"slider","value":101})", R"({"kind":"progress","value":-1})",
        R"({"kind":"radio","horizontal":"mirror"})", R"({"kind":"buttons","vertical":"stretch"})",
        R"({"kind":"button","horizontal":42})", R"({"kind":"frame","vertical":"unknown"})",
        R"({"kind":"frame","centerMode":"tile"})"}) {
        bool rejected=false;
        try { (void)bake(bad,2); }
        catch (const std::invalid_argument&) { rejected=true; }
        AIVERSE_TEST_CHECK(rejected);
    }
}
