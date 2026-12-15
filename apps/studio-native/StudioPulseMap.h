#pragma once
#include "StudioTerrainGeometry.h"
#include "apps/editor/core/PreviewMapReadScope.h"
#include "apps/editor/core/Workspace.h"
#include "engine/pulse/Identity.h"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace aiverse::studio {

// GPU-TWIN: exempt — bounded Studio projection of existing editor terrain colors
// and document coordinates for a read-only diagnostic snapshot.
inline Json studioPulseMap(const editor::Workspace& ws, const Json& report, uint64_t epoch) {
    const auto unavailable=[](const char* reason) {
        Json out=Json::object();
        out.set("status",Json::string(reason));
        return out;
    };
    const auto& project=ws.project;
    const auto& doc=ws.map;
    const auto& map=doc.data;
    const auto region=report.getStr("mapRegion");
    if (report.getStr("mapIdentity").empty() || report.getStr("projectIdentity").empty() ||
        !region.starts_with("map.") || region.size()<=4)
        return unavailable("unverified");
    if (doc.dirty || project.manifestDirty || project.rulesDirty) return unavailable("dirty");
    if (map.worldSpace || map.planet() || map.w<=0 || map.h<=0 ||
        map.cells.size()!=size_t(map.w)*size_t(map.h)) return unavailable("unsupported");
    unsigned index=0;
    const auto end=region.data()+region.size();
    const auto parsed=std::from_chars(region.data()+4,end,index);
    const auto& maps=project.manifest["maps"];
    if (parsed.ec!=std::errc{} || parsed.ptr!=end || region!="map."+std::to_string(index) ||
        index>=maps.size() || doc.path.empty() || !project.savedManifestText) return unavailable("mismatch");
    try {
        namespace fs=std::filesystem;
        // Only resolve the project owner's listed file. No capture-supplied path.
        editor::PreviewMapReadScope files(project.dir);
        const auto& item=maps[index];
        const auto path=files.mapPath(item.isString()?item.str():item.getStr("file"));
        if (fs::canonical(doc.path)!=path) return unavailable("mismatch");
        // PreviewMapReadScope deliberately accepts only maps/. Use the same
        // regular-file reader as Project::load for the fixed project manifest.
        const auto file=fs::canonical(project.dir)/"game.json";
        if (!fs::is_regular_file(fs::symlink_status(file)) ||
            fs::file_size(file)!=project.savedManifestText->size() ||
            project.savedManifestText->size()>editor::PreviewMapReadScope::maxBytes) return unavailable("mismatch");
        const auto manifest=editor::readProjectFileBytes(file);
        if (*project.savedManifestText!=manifest || pulse::identity(manifest)!=report.getStr("projectIdentity"))
            return unavailable("mismatch");
        const auto bytes=files.read(path);
        if (!doc.matchesSavedMap(bytes) || pulse::identity(bytes)!=report.getStr("mapIdentity"))
            return unavailable("mismatch");
    } catch (const std::exception&) {
        return unavailable("unverified");
    }

    auto out=Json::object();
    out.set("status",Json::string("ready"));
    out.set("epoch",Json::string(std::to_string(epoch)));
    out.set("revision",Json::string(std::to_string(doc.revision)));
    for (const char* key:{"captureSha256","mapRegion","mapIdentity","projectIdentity"})
        out.set(key,report[key]);
    out.set("width",Json::number(int64_t(map.w)));
    out.set("height",Json::number(int64_t(map.h)));
    // Same +X right, +Z down coordinate space and 96-sample cap as StudioOverlayPlan.
    const int stride=1+(std::max(map.w,map.h)-1)/96;
    out.set("stride",Json::number(int64_t(stride)));
    Json terrain=Json::array(), objects=Json::array(), roads=Json::array();
    for (int z=0;z<map.h;z+=stride)
        for (int x=0;x<map.w;x+=stride)
            terrain.push(Json::number(int64_t(terrainPreviewColor(map.cells[size_t(z)*map.w+x]) & 0x00ffffffu)));
    constexpr size_t limit=512;
    for (const auto& entity:map.entities) {
        if (objects.size()>=limit) break;
        if (!std::isfinite(entity.x) || !std::isfinite(entity.z)) return unavailable("unsupported");
        auto point=Json::array();
        point.push(Json::number(double(entity.x),6));
        point.push(Json::number(double(entity.z),6));
        objects.push(std::move(point));
    }
    const size_t count=std::min(map.roads.size(),limit);
    for (size_t i=0;i<count;++i) {
        const auto [a,b]=map.roads[i];
        if (size_t(a)>=objects.size() || size_t(b)>=objects.size()) continue;
        auto pair=Json::array();
        pair.push(Json::number(int64_t(a)));
        pair.push(Json::number(int64_t(b)));
        roads.push(std::move(pair));
    }
    out.set("partial",Json::fromBool(objects.size()<map.entities.size() || roads.size()<map.roads.size()));
    out.set("terrain",std::move(terrain));
    out.set("objects",std::move(objects));
    out.set("roads",std::move(roads));
    return out;
}
} // namespace aiverse::studio
