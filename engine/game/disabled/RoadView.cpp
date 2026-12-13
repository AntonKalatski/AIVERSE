// Spline road view adapter for packaged clients built without the "roads" engine module
// (packaging.engineModules, CMake AIVERSE_GAME_WITH_ROADS=OFF). The view stays inactive: maps without a
// "roadNetwork" draw unchanged; a map with one reports a readable warning and draws no roads. Roads are
// presentation only here: the simulation's road data (engine/roads/RoadNet.h) is linked as before.
#include "../../roads/RoadView.h"
#include <cstdio>

namespace aiverse::roads {

void RoadView::init(gfx::Device&, const Json&, render::FileReader) {}
void RoadView::inheritRuntimeStateForReload(const RoadView&) {}
void RoadView::shutdown(gfx::Device&) {}
void RoadView::setMap(const Json& map) {
    ++stateRevision_;
    dirty_ = true;   // as the real view: the next draw (an empty one) clears it
    if (!map["roadNetwork"].isObject()) return;
    const char* msg = "map roadNetwork: this client was built without the roads module; "
                      "add \"roads\" (or \"auto\") to packaging.engineModules in game.json";
    warnings_.assign(1, msg);
    std::fprintf(stderr, "[roads] %s\n", msg);
}
void RoadView::draw(render::Renderer3D& r, const std::function<float(float, float)>&) {
    dirty_ = false;
    drawPrepared(r);
}
std::shared_ptr<RoadView::PreparedRebuild> RoadView::prepareRebuild(gfx::Device&, const std::function<float(float, float)>&, bool) {
    return {};
}
void RoadView::drawCandidate(const std::shared_ptr<PreparedRebuild>&, render::Renderer3D& r) { drawPrepared(r); }
// The real view without a road network has no shadow-surface receipt either and rejects the caster source.
void RoadView::drawPrepared(render::Renderer3D& r) {
    if (r.wantsSunVsmCasterSources()) r.rejectSunVsmCasterSource();
}
bool RoadView::appendSunVsmBounds(render::SunVsmEnvelopeBuilder& envelope, const render::Renderer3D&,
                                  const std::shared_ptr<PreparedRebuild>&) const {
    return envelope.reject();
}
float RoadView::candidateSurfaceAt(const std::shared_ptr<PreparedRebuild>&, float, float, float terrain) const { return terrain; }
void RoadView::commitRebuild(std::shared_ptr<PreparedRebuild>) noexcept {}
void RoadView::setWeather(float wet, float puddles) { wet_ = wet; puddles_ = puddles; weatherSet_ = true; }
float RoadView::puddleScale(const PuddleSpot&, float) { return 0; }
float RoadView::surfaceAt(float, float, float terrain) const { return terrain; }

} // namespace aiverse::roads
