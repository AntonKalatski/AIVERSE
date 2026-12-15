// Included by the texture bake fixture. All checks stay active under NDEBUG.
static void testFur() {
    const FurTile tile{128,32,8,7};
    const auto left = furPoint(tile, 0, .28f), right = furPoint(tile, float(tile.columns), .28f);
    check(std::abs(left.tone-right.tone)<.0001f && std::abs(left.coverage-right.coverage)<.0001f, "fur wrap");
    for (int pattern = 1; pattern <= 3; ++pattern) {
        auto patterned = tile;
        patterned.style = float(pattern);
        const auto a = furPoint(patterned, .23f, .17f);
        const auto b = furPoint(patterned, .23f+tile.columns, .17f+tile.rows);
        check(std::abs(a.tone-b.tone) < .0001f && std::abs(a.coverage-b.coverage) < .0001f, "pattern wrap");
    }
    auto open = tile;
    open.style = 1;
    auto shaded = open;
    shaded.occlusion = 1;
    float darkest = 0, slopeChange = 0;
    for (uint32_t i = 0; i < tile.size*tile.size; i += 13) {
        const auto lit = furTexel(open,i), ao = furTexel(shaded,i);
        check(lit.coverage == ao.coverage && ao.tone >= 0 && ao.tone <= lit.tone,
              "horizon attenuates only the light, not coverage");
        darkest = std::max(darkest,lit.tone-ao.tone);
        slopeChange = std::max(slopeChange,std::abs(ao.slopeX-lit.slopeX));
    }
    check(darkest > .05f && slopeChange > .05f, "locks block light and bend the normal");
    const auto lo = furPoint(shaded,.23f,.17f);
    const auto hi = furPoint(shaded,.23f+tile.columns,.17f+tile.rows);
    check(std::abs(lo.tone-hi.tone)<.0002f && std::abs(lo.slopeX-hi.slopeX)<.0002f &&
          std::abs(lo.slopeY-hi.slopeY)<.0002f, "horizon wraps along both axes");
    FurTile fine = tile;
    fine.size *= 2;
    double mean = 0, high = 0;
    for (uint32_t i = 0; i < tile.size*tile.size; ++i) {
        const auto texel = furTexel(tile, i);
        check(texel.coverage >= 0 && texel.coverage <= 1 && texel.tone >= 0 && texel.tone <= 1, "bounded resolve");
        mean += texel.tone;
    }
    for (uint32_t i = 0; i < fine.size*fine.size; ++i) high += furTexel(fine,i).tone;
    check(std::abs(mean - high / 4) / (tile.size*tile.size) < .003, "mean tone survives change of resolution");
    const auto small = parse(R"({"version":1,"nodes":[{"id":"patch","geometry":{"kind":"box"},"fur":{"size":64,"tufts":32,"select":{"normal":[0,1,0],"angle":1},"relief":0}}]})");
    const auto near = build(small);
    const auto& model = *near.model;
    const auto& levels = model.meshes[0].lods;
    check(levels.size()==2 && levels[0].maxPixels>levels[1].maxPixels, "ordered fur LODs");
    check(model.images.size()==1 && model.images[0].repeat && !model.images[0].nearest, "one filtered mobile map");
    for (size_t i=0; i<3; ++i) {
        const auto& p = model.meshes[i].primitives.at(0);
        const uint32_t count = i==0 ? 32 : i==1 ? 8 : 0;
        check(p.indexCount==36+9*count && p.vertexCount==36+4*count, "exact triangle and vertex budgets");
        check(model.materials[p.material].alpha==AlphaMode::Opaque && model.materials[p.material].baseTex==0, "opaque shared undercoat");
        for (size_t k=0; k<p.indexCount; ++k)
            check(model.indices[p.firstIndex+k]<p.firstVertex+p.vertexCount, "LOD index in range");
    }
    auto reduced = small;
    reduced.member("nodes").at(0).member("fur").set("tufts",Json::number(int64_t(8)));
    const auto mid = build(reduced);
    for (size_t i=36; i<mid.model->vertices.size(); ++i) {
        const auto& v = model.vertices[i];
        check(length(v.pos-mid.model->vertices[i].pos)==0 && v.pos.y>.49f, "stable prefix on top faces");
    }
    check(mid.model->images[0].rgba==model.images[0].rgba, "tuft count does not change undercoat");
    auto gradient = reduced;
    gradient.member("nodes").at(0).member("fur").set("taper", Json::number(.8));
    gradient.member("nodes").at(0).member("fur").set("along", Json::number(3.0));
    const auto tapered = build(gradient);
    for (size_t i = 36; i < mid.model->vertices.size(); i += 4) {
        auto extent = [i](const Model& m) {
            const auto& v = m.vertices;
            return length(v[i+3].pos - (v[i].pos+v[i+1].pos+v[i+2].pos)*(1.f/3.f));
        };
        const auto t = mid.model->vertices[i].uv.y;
        check(std::abs(extent(*tapered.model)/extent(*mid.model) - (.2f+.8f*t)) < .0001f, "continuous length gradient");
        check(std::abs(tapered.model->vertices[i].uv.y-3*t)<.0001f, "independent repeat along growth");
    }
    auto changed = reduced;
    changed.member("nodes").at(0).member("fur").set("seed",Json::number(int64_t(16)));
    check(build(changed).model->images[0].rgba!=model.images[0].rgba, "seed changes pattern");
    for (const char* invalid : {R"({"splitTips":1})",R"({"lockWidth":-0.01})",R"({"length":0.04,"lockWidth":0.05})",R"({"tufts":2049})",R"({"size":129})",R"({"length":0})",R"({"density":1.1})",
                                R"({"occlusion":-0.1})",R"({"occlusion":1.1})",
                                R"({"shadowDiffusion":-0.1})",R"({"shadowDiffusion":1.1})",R"({"guard":1.1})",R"({"guard":-0.1})",
                                R"({"clump":1.1})",R"({"clump":-0.1})",R"({"exposure":2.1})",R"({"exposure":-2.1})",
                                R"({"softness":1.1})",R"({"softness":-0.1})",R"({"fade":-1.1})",R"({"along":0})",R"({"style":"bad"})",R"({"lay":4})",R"({"taper":1})",R"({"comb":-2})",R"({"tufts":0.5})",R"({"rows":0})",R"({"select":{"min":[2,2,2]}})"}) {
        auto bad = small;
        bad.member("nodes").at(0).set("fur",parse(invalid));
        bool threw = false;
        try { build(bad); } catch (const std::runtime_error&) { threw = true; }
        check(threw, std::string("reject invalid fur ") + invalid);
    }
    auto receivers = small;
    auto diffusePatch = small["nodes"][0];
    diffusePatch.set("id",Json::string("soft"));
    diffusePatch.member("fur").set("shadowDiffusion",Json::number(.003));
    receivers.member("nodes").push(diffusePatch);
    const auto shadedPair = build(receivers);
    const auto& pair = *shadedPair.model;
    const auto& hardMat = pair.materials.at(pair.meshes.at(pair.nodes.at(0).mesh).primitives.at(0).material);
    const auto& softMat = pair.materials.at(pair.meshes.at(pair.nodes.at(1).mesh).primitives.at(0).material);
    check(hardMat.shadowDiffusion == 0 && std::abs(softMat.shadowDiffusion-.003f)<1e-7f,
          "distinct shadow receivers preserve radius");
    check(hardMat.baseTex == softMat.baseTex && pair.images.size()==model.images.size(),
          "shadow diffusion shares the original coat tile");
    auto locks = reduced;
    auto& bladeSpec = locks.member("nodes").at(0).member("fur");
    bladeSpec.set("style",Json::string("natural"));
    const auto sharp = build(locks);
    bladeSpec.set("softness",Json::number(1.0));
    const auto soft = build(locks);
    const auto& original = sharp.model->vertices;
    const auto& filtered = soft.model->vertices;
    check(original.size()==filtered.size() && sharp.model->indices==soft.model->indices &&
          sharp.model->images[0].rgba==soft.model->images[0].rgba, "softness preserves coverage and topology");
    const auto firstBlade = filtered.size()-8*9;
    for (size_t j=firstBlade; j<filtered.size(); j+=3) {
        check(length(filtered[j].pos-original[j].pos)==0 && length(filtered[j+2].pos-original[j+2].pos)==0,
              "softness keeps the silhouette");
        check(filtered[j+1].uv.x-filtered[j].uv.x > original[j+1].uv.x-original[j].uv.x &&
              filtered[j+2].uv.y-filtered[j].uv.y > original[j+2].uv.y-original[j].uv.y,
              "broader sampling footprint");
        check(dot(filtered[j].nrm,filtered[j+2].nrm)>.999f &&
              (filtered[j].color&255)>(original[j].color&255), "soft root normal and pigment");
    }
    bladeSpec.set("clump", Json::number(0.0));
    bladeSpec.set("guard", Json::number(0.0));
    bladeSpec.set("occlusion", Json::number(0.0));
    bladeSpec.set("exposure", Json::number(0.0));
    check(exportGlb(*build(locks).model)==exportGlb(*soft.model), "zero controls preserve the exact previous export");
    bladeSpec.set("clump", Json::number(1.0));
    const auto grouped = build(locks);
    check(grouped.model->images[0].rgba==soft.model->images[0].rgba &&
          grouped.model->indices==soft.model->indices, "grouping only edits blade attributes");
    bladeSpec.set("tufts", Json::number(int64_t(32)));
    const auto moreLocks = build(locks);
    bool differentTip = false, differentTint = false;
    for (size_t j=firstBlade; j<filtered.size(); ++j) {
        const auto& v = grouped.model->vertices[j];
        const auto& w = moreLocks.model->vertices[j];
        check(length(v.pos-w.pos)==0 && v.color==w.color, "clumps preserve the lower LOD prefix");
        if ((j-firstBlade)%3==2) differentTip |= length(v.pos-filtered[j].pos)>.00001f;
        differentTint |= v.color!=filtered[j].color;
    }
    check(differentTip && differentTint, "grouped hair varies tip direction and pigment");
    bladeSpec.set("guard", Json::number(1.0));
    const auto raised = build(locks);
    bladeSpec.set("tufts", Json::number(int64_t(8)));
    const auto fewerRaised = build(locks);
    check(raised.model->images[0].rgba == moreLocks.model->images[0].rgba &&
          raised.model->vertices.size() == moreLocks.model->vertices.size() &&
          raised.model->indices.size() == moreLocks.model->indices.size(), "guard reuses maps and triangle budget");
    bool lifted = false;
    for (size_t j=firstBlade; j<filtered.size(); ++j) {
        const auto& base = grouped.model->vertices[j];
        const auto& v = raised.model->vertices[j];
        const auto& w = fewerRaised.model->vertices[j];
        check(length(v.pos-w.pos)==0 && v.color==w.color, "guard hairs preserve LOD prefix");
        if ((j-firstBlade)%3==2) {
            lifted |= v.pos.y > base.pos.y+.00001f;
            check((v.color&255)>=(base.color&255), "guard tips never darken");
        } else {
            check((v.color&255)<=(base.color&255), "guard roots never brighten");
        }
        check((v.color>>24)==255, "guard stays opaque");
    }
    check(lifted,"guard lifts long tips from the selected top face");
    auto bentSpec = locks;
    auto& bentFur = bentSpec.member("nodes").at(0).member("fur");
    bentFur.set("lockWidth",Json::number(0.0));
    check(exportGlb(*build(bentSpec).model)==exportGlb(*fewerRaised.model), "zero width preserves the export");
    bentFur.set("lockWidth",Json::number(.006));
    const auto bent = build(bentSpec);
    const auto& blades = bent.model->vertices;
    check(blades.size()==fewerRaised.model->vertices.size() && bent.model->indices.size()==fewerRaised.model->indices.size()
          && bent.model->images[0].rgba==fewerRaised.model->images[0].rgba, "bent locks use existing faces and maps");
    const auto firstLock=firstBlade+2*9;
    for (size_t j=firstBlade; j<firstLock; ++j) {
        const auto& old=fewerRaised.model->vertices[j];
        check(length(blades[j].pos-old.pos)==0 && blades[j].color==old.color, "middle coat prefix stays unchanged");
    }
    for (size_t j=firstLock; j<blades.size(); j+=18) {
        const auto* v=blades.data()+j;
        check(length(v[1].pos-v[3].pos)==0 && length(v[2].pos-v[5].pos)==0 &&
              length(v[2].pos-v[6].pos)==0 && length(v[4].pos-v[7].pos)==0, "continuous lock edges");
        check(length(v[2].pos-v[4].pos)<length(v[0].pos-v[1].pos) &&
              (v[8].color&255)>(v[0].color&255), "locks narrow and brighten towards tip");
        check(v[2].pos.y > .5f*(v[0].pos.y+v[8].pos.y), "lock arches away from the top surface");
    }
    bentFur.set("splitTips",Json::fromBool(false));
    check(exportGlb(*build(bentSpec).model)==exportGlb(*bent.model), "default lock topology stays byte identical");
    bentFur.set("splitTips",Json::fromBool(true));
    const auto forked = build(bentSpec);
    const auto& fork = *forked.model;
    check(fork.vertices.size()==blades.size() && fork.indices.size()==bent.model->indices.size()+3*12 &&
          forked.report["fur"][0].getInt("extraTriangles")==36, "three split locks reuse nine vertices each");
    check(fork.images[0].rgba==bent.model->images[0].rgba &&
          exportGlb(fork)==exportGlb(*build(bentSpec).model), "split tips share the tile and repeat by seed");
    for (size_t j=firstLock; j<fork.vertices.size(); j+=18) {
        const auto* v=fork.vertices.data()+j;
        check(v[7].pos.y>v[6].pos.y && v[7].pos.y>v[8].pos.y &&
              length(v[8].pos-v[6].pos)>.0001f, "distinct shorter side tips");
        const auto index=36+18+((j-firstLock)/18)*30;
        for (size_t k=index; k<index+21; k+=3) {
            const auto a=fork.indices.at(k), b=fork.indices.at(k+1), c=fork.indices.at(k+2);
            check(a>=j && b>=j && c>=j && a<j+9 && b<j+9 && c<j+9, "shared arch stays within tuft");
            check(cross(fork.vertices[b].pos-fork.vertices[a].pos,
                        fork.vertices[c].pos-fork.vertices[a].pos).y>0, "outward nondegenerate fork face");
        }
    }
    bentFur.set("lockWidth",Json::number(0.0));
    check(exportGlb(*build(bentSpec).model)==exportGlb(*fewerRaised.model), "zero width ignores split tips");
    bentFur.set("lockWidth",Json::number(.006));
    bentFur.set("tufts",Json::number(int64_t(1)));
    const auto singleFork=build(bentSpec);
    check(singleFork.model->indices.size()==36+21 && singleFork.model->meshes[0].lods.size()==1 &&
          singleFork.model->meshes[1].primitives[0].indexCount==36, "one fork falls back to the bare surface");
    bentFur.set("splitTips",Json::fromBool(false));
    check(build(bentSpec).model->vertices.size()==firstBlade+9, "single lock without mid LOD");
    const auto legacy = build(small);
    auto shortGuard = small;
    shortGuard.member("nodes").at(0).member("fur").set("guard",Json::number(1.0));
    shortGuard.member("nodes").at(0).member("fur").set("lockWidth",Json::number(.006));
    shortGuard.member("nodes").at(0).member("fur").set("splitTips",Json::fromBool(true));
    check(exportGlb(*build(shortGuard).model)==exportGlb(*legacy.model), "short coat ignores guard");
    const auto occludedSet = build(parse(R"({"version":1,"nodes":[
        {"id":"a","geometry":{"kind":"box"},"fur":{"size":64,"style":"natural","tufts":0}},
        {"id":"b","geometry":{"kind":"box"},"fur":{"size":64,"style":"natural","tufts":0,"occlusion":0.8}},
        {"id":"c","geometry":{"kind":"box"},"fur":{"size":64,"style":"natural","tufts":8,"occlusion":0.8}}]})"));
    const auto& occluded = occludedSet.model->images;
    check(occluded.size()==4 && occluded[0].rgba!=occluded[2].rgba && occluded[1].rgba!=occluded[3].rgba,
          "horizon changes both maps and reuses them across blade budgets");
    const auto exposureSet = build(parse(R"({"version":1,"nodes":[
        {"id":"base","geometry":{"kind":"box"},"fur":{"size":64,"tufts":0}},
        {"id":"zero","geometry":{"kind":"box"},"fur":{"size":64,"tufts":0,"exposure":0}},
        {"id":"bright","geometry":{"kind":"box"},"fur":{"size":64,"tufts":0,"exposure":2}},
        {"id":"dim","geometry":{"kind":"box"},"fur":{"size":64,"tufts":0,"exposure":-2}}]})"));
    const auto& maps = exposureSet.model->images;
    check(maps.size()==6 && maps[1].rgba==maps[3].rgba && maps[1].rgba==maps[5].rgba,
          "default and zero reuse a tile, exposure leaves normal data alone");
    check(maps[2].rgba!=maps[0].rgba && maps[4].rgba!=maps[0].rgba, "exposure affects colour");
    for (size_t j=0; j<maps[0].rgba.size(); j+=4)
        check(maps[4].rgba[j]<=maps[0].rgba[j] && maps[0].rgba[j]<=maps[2].rgba[j] &&
              maps[2].rgba[j+3]==255 && maps[4].rgba[j+3]==255, "ordered exposure and opaque alpha");
    const auto painted = parse(R"({"version":1,"nodes":[{"id":"coat","geometry":{"kind":"mesh",
        "vertices":[[0,0,0],[1,0,0],[0,1,0]],"indices":[0,1,2],"normals":[[0,0,1],[0,0,1],[0,0,1]],
        "colors":[[1,0,0],[1,0,0],[1,0,0]],"uvs":[[0,0],[1,0],[0,1]]},"fur":{"size":64,"fade":0.5,"tufts":8}}]})");
    const auto red = build(painted);
    check(red.model->vertices[0].color==0xff0000ffu && red.model->vertices[2].color==0xff000080u,"painted fade");
    for (const auto& v : red.model->vertices) check((v.color&0x00ffff00u)==0 && (v.color&255)>0, "root pigment");
    for (auto key : {"colors","normals","uvs"}) {
        auto bad = painted;
        bad.member("nodes").at(0).member("geometry").set(key, Json::array());
        bool threw = false;
        try { build(bad); } catch (const std::runtime_error&) { threw = true; }
        check(threw,"attribute count validation");
    }
    std::ifstream in(std::string(AIVERSE_MODELING_EXAMPLES)+"/fur.json");
    std::stringstream source;
    source << in.rdbuf();
    auto doc = Json::parse(source.str());
    const auto start = std::chrono::steady_clock::now();
    auto coat = build(doc);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
    check(coat.report["fur"].size()==3 && coat.model->images.size()==2, "three nodes share two maps");
    const auto glb = exportGlb(*coat.model);
    check(glb.find("aiverseLods")!=std::string::npos && glb.find("normalTexture")!=std::string::npos &&
          glb.find("baseColorTexture")!=std::string::npos && glb.find("BLEND")==std::string::npos, "opaque GLB maps and LODs");
    std::cout << "FUR 256x256, 1024 tufts, build " << ms << " ms, GLB " << glb.size() << " bytes\n";
    std::ifstream ballFile(std::string(AIVERSE_MODELING_EXAMPLES)+"/fur-ball.json");
    std::stringstream ballSource;
    ballSource << ballFile.rdbuf();
    auto ball = Json::parse(ballSource.str());
    const auto natural = build(ball);
    check(natural.report["fur"][0].getInt("extraTriangles") == 6144, "maximum sphere budget");
    const auto& sphere = natural.model->meshes;
    check(sphere[0].primitives[0].vertexCount-sphere[2].primitives[0].vertexCount==2048*9 &&
          sphere[1].primitives[0].vertexCount-sphere[2].primitives[0].vertexCount==512*9, "split tuft prefixes");
    const auto bearExample = [](const char* name) {
        std::ifstream file(std::string(AIVERSE_MODELING_EXAMPLES) + "/" + name);
        std::stringstream input;
        input << file.rdbuf();
        return Json::parse(input.str());
    };
    auto bear = bearExample("fur-bear.json");
    const auto full = build(bear);
    check(full.report["fur"].size()==9 && full.model->images.size()==2, "bear shares one coat texture pair across nine regions");
    size_t nearTriangles = 0, midTriangles = 0;
    for (const auto& entry : full.report["fur"].items()) {
        nearTriangles += entry.getInt("extraTriangles");
        midTriangles += (entry.getInt("tufts") / 4)*3;
    }
    for (size_t i = 0; i < bear["nodes"].size(); ++i) {
        auto& node = bear.member("nodes").at(i);
        if (node.has("fur")) node.member("fur").set("tufts",Json::number(int64_t(0)));
    }
    const auto bare = build(bear);
    check(bare.model->indices.size()+nearTriangles*3 == full.model->indices.size(), "bear triangle budget");
    check(bare.model->images[0].rgba == full.model->images[0].rgba, "bear undercoat survives LOD");
    const auto desktop = build(bearExample("fur-bear-pc.json"));
    const auto& pc = *desktop.model;
    check(pc.images.size() == 2 && pc.images[0].rgba != full.model->images[0].rgba &&
          pc.images[1].rgba != full.model->images[1].rgba,
          "PC occlusion changes colour and normals and keeps one shared map pair per asset");
    size_t pcTips = 0, pcMid = 0, pcPatches = 0;
    for (const auto& mesh : pc.meshes) {
        if (mesh.lods.empty()) continue;
        ++pcPatches;
        check(mesh.lods.size() == 2, "desktop coat has two fallbacks");
        const auto& p = mesh.primitives.at(0);
        const auto& midPatch = pc.meshes.at(mesh.lods[0].mesh).primitives.at(0);
        const auto& basePatch = pc.meshes.at(mesh.lods[1].mesh).primitives.at(0);
        check(p.indexCount > midPatch.indexCount && midPatch.indexCount > basePatch.indexCount,
              "desktop coat detail decreases with distance");
        check(p.firstIndex == midPatch.firstIndex && p.firstIndex == basePatch.firstIndex,
              "desktop lower levels reuse the same roots");
        pcTips += (p.indexCount - basePatch.indexCount)/3;
        pcMid += (midPatch.indexCount - basePatch.indexCount)/3;
    }
    const size_t pcSurface = pc.indices.size()/3 - pcTips;
    check(pcPatches == desktop.report["fur"].size() && pcTips > 5*nearTriangles,
          "PC LOD0 has denser fur geometry");
    check(pcSurface > 2*bare.model->indices.size()/3 && pc.vertices.size() <= 500000,
          "PC LOD0 has a denser sculpt within the modeling budget");
    for (const auto& node : pc.nodes) {
        if (node.name != "clawDetail") continue;
        const auto& claws = pc.meshes.at(node.mesh).primitives.at(0);
        for (size_t j=0; j<claws.vertexCount; ++j)
            check(pc.vertices[claws.firstVertex+j].pos.y >= 0, "claws above floor");
    }
    std::cout << "PC bear " << pcSurface << " surface triangles, additional "
              << pcTips << "/" << pcMid << "/0, " << pc.vertices.size() << " vertices\n";
    const auto asset = exportGlb(*full.model);
    check(asset.find("COLOR_0") != std::string::npos && asset.find("BLEND")==std::string::npos, "painted opaque bear");
    std::cout << "Bear " << bare.model->indices.size()/3 << " surface triangles, additional "
              << nearTriangles << "/" << midTriangles << "/0, GLB " << asset.size() << " bytes\n";
    if (const char* dir=std::getenv("AIVERSE_MODELING_DUMP_DIR")) {
        std::ofstream(std::string(dir)+"/BrownBearPC.glb",std::ios::binary) << exportGlb(pc);
        // Isolate curved locks without changing the groom, lighting or surface.
        auto straight = bearExample("fur-bear-pc.json");
        size_t splitLocks=0;
        for (size_t i=0; i<straight["nodes"].size(); ++i) {
            auto& node=straight.member("nodes").at(i);
            if (!node.has("fur")) continue;
            auto& coat=node.member("fur");
            if (coat.getBool("splitTips") && coat["lockWidth"].toDouble()>0 && coat.getStr("style","short")!="short") {
                const auto count=coat.getInt("tufts");
                splitLocks+=(count-count/4+1)/2;
            }
            coat.set("lockWidth",Json::number(0.0));
        }
        const auto control=build(straight);
        check(pc.vertices.size()==control.model->vertices.size() && pc.indices.size()==control.model->indices.size()+12*splitLocks
              && pc.images[0].rgba==control.model->images[0].rgba && pc.images[1].rgba==control.model->images[1].rgba,
              "PC control shares maps and vertices, four additional triangles per split lock");
        for (const auto& mesh : pc.meshes) {
            for (const auto& lod : mesh.lods) {
                const auto& part=pc.meshes.at(lod.mesh).primitives.at(0);
                const auto& ref=control.model->meshes.at(lod.mesh).primitives.at(0);
                check(part.indexCount==ref.indexCount && part.vertexCount==ref.vertexCount &&
                      std::equal(pc.indices.begin()+part.firstIndex,pc.indices.begin()+part.firstIndex+part.indexCount,
                                 control.model->indices.begin()+ref.firstIndex), "PC lock fallback indices");
                for (uint32_t j=0; j<part.vertexCount; ++j) {
                    const auto& a=pc.vertices.at(part.firstVertex+j);
                    const auto& b=control.model->vertices.at(ref.firstVertex+j);
                    check(length(a.pos-b.pos)==0 && length(a.nrm-b.nrm)==0 && a.color==b.color &&
                          a.uv.x==b.uv.x && a.uv.y==b.uv.y, "PC lock fallback vertices");
                }
            }
        }
        std::cout << "PC split locks " << splitLocks << ", extra tips " << 2*splitLocks << "\n";
        std::ofstream(std::string(dir)+"/BrownBearPCStraight.glb",std::ios::binary) << exportGlb(*control.model);
        auto mobile = bearExample("fur-bear.json");
        for (size_t i = 0; i < mobile["nodes"].size(); ++i) {
            auto& node = mobile.member("nodes").at(i);
            if (!node.has("fur")) continue;
            const int count = node["fur"].getInt("tufts");
            node.member("fur").set("tufts",Json::number(int64_t(count/4)));
            node.set("lod",Json::parse("false"));
        }
        const auto compact = build(mobile);
        check(compact.model->indices.size() == bare.model->indices.size()+3*midTriangles,
              "standalone mobile export omits the detailed coat");
        std::ofstream(std::string(dir)+"/BrownBearMobile.glb",std::ios::binary) << exportGlb(*compact.model);
        std::ofstream(std::string(dir)+"/BrownBear.glb",std::ios::binary) << asset;
        std::ofstream(std::string(dir)+"/BrownBearBase.glb",std::ios::binary) << exportGlb(*bare.model);
        std::ofstream(std::string(dir)+"/natural.glb",std::ios::binary) << exportGlb(*natural.model);
        for (auto style : {"spotted", "wavy"}) {
            ball.member("nodes").at(0).member("fur").set("style",Json::string(style));
            const bool spotted = std::string(style) == "spotted";
            ball.member("nodes").at(0).set("rotation",parse(spotted ? "[0.49,0,0,0.87172]" : "[0.24,0,0,0.97077]"));
            ball.member("nodes").at(0).member("fur").set("along",Json::number(spotted ? 3.25 : 2.65));
            ball.member("materials").at(0).set("color",parse(spotted ? "[0.92,0.59,0.32]" : "[0.84,0.89,1]"));
            std::ofstream(std::string(dir)+"/"+style+".glb",std::ios::binary) << exportGlb(*build(ball).model);
        }
        std::ofstream(std::string(dir)+"/fur.glb",std::ios::binary) << glb;
        for (size_t i=0;i<3;++i) doc.member("nodes").at(i).member("fur").set("tufts",Json::number(int64_t(0)));
        std::ofstream(std::string(dir)+"/undercoat.glb",std::ios::binary) << exportGlb(*build(doc).model);
        for (size_t i=0;i<3;++i) doc.member("nodes").at(i).erase("fur");
        std::ofstream(std::string(dir)+"/plain.glb",std::ios::binary) << exportGlb(*build(doc).model);
    }
}
