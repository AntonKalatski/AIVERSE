#pragma once
// AIVERSE XR · drawing in-world UI panels (roadmap xr-ar, stage X6b).
//
// XrWorldUi.h turns controller rays and fingertips into platform::Event for a panel. This header shows the panel:
//   * pure geometry: panelWorldMatrix() (unit quad -> panel rectangle), xrLaser() (laser segment + cursor from the
//     driver state), laserWorldMatrix() (unit beam box -> segment). No device, unit-tested.
//   * XrPanelView: draws the game's UiLayer into a render target sized by XrWorldPanel (pixelWidth/Height, density)
//     and shows that target on a quad through Renderer3D (borrowed texture, emissive so it reads unlit), with
//     optional laser and cursor models.
//
// RmlUi keeps one global state, so a process has one UiLayer: XrPanelView renders it into ONE live panel (the game's
// UI moves onto the panel in XR; there is no screen HUD in a headset). Several live panels need several RmlUi
// contexts in UiLayer (follow-up, docs/agents/xr.md).
//
// GPU-TWIN: exempt — presentation glue (render-target bookkeeping, a few matrices per frame); no bulk computation.

#include "engine/render/Model.h"
#include "engine/render/ProceduralMesh.h"
#include "engine/render/Renderer3D.h"
#include "engine/ui/UiLayer.h"
#include "engine/xr/XrWorldUi.h"

#include <cmath>
#include <memory>
#include <optional>
#include <span>

namespace aiverse::xr {

// ---- Pure geometry --------------------------------------------------------------------------------------
// Maps the unit quad (x, y in [-0.5, 0.5], z = 0, facing +Z) onto the panel rectangle.
inline render::mat4 panelWorldMatrix(const XrPanelFrame& f) {
    render::mat4 m;
    const XrVec3 c[4] = {{f.right.x * 2 * f.halfWidth, f.right.y * 2 * f.halfWidth, f.right.z * 2 * f.halfWidth},
                         {f.up.x * 2 * f.halfHeight, f.up.y * 2 * f.halfHeight, f.up.z * 2 * f.halfHeight},
                         f.normal, f.centre};
    for (int col = 0; col < 4; ++col) {
        m.at(0, col) = c[col].x;
        m.at(1, col) = c[col].y;
        m.at(2, col) = c[col].z;
        m.at(3, col) = col == 3 ? 1.0f : 0.0f;
    }
    return m;
}

struct XrLaser {
    bool beam = false;     // draw start -> end
    XrVec3 start{}, end{};
    bool cursor = false;   // draw a cursor dot at cursorPoint (just in front of the panel face)
    XrVec3 cursorPoint{};
    bool pressed = false;  // select held / fingertip touching
    Entity panel = kNullEntity;
};

// Laser for one hand: a beam to the hit while ray-pointing, only a cursor while poking, and with idleLength > 0 a
// short beam along the aim when pointing at nothing.
inline XrLaser xrLaser(const XrWorldUiDriver& driver, lib::gameplay::enhanced::XrHand hand,
                       const lib::gameplay::enhanced::XrPose& aim, std::span<const XrPanelFrame> panels,
                       float idleLength = 0.0f, float cursorLift = 0.002f) {
    XrLaser l;
    const XrUiMode mode = driver.mode(hand);
    if (mode == XrUiMode::None) {
        if (aim.valid && idleLength > 0) {
            const XrVec3 d = lib::gameplay::enhanced::xrRotate(aim.orientation, {0, 0, -1});
            l.beam = true;
            l.start = aim.position;
            l.end = detail::madd(aim.position, d, idleLength);
        }
        return l;
    }
    const XrPanelHit& hit = driver.hit(hand);
    l.panel = hit.panel;
    l.pressed = driver.pressed(hand);
    XrVec3 normal{0, 0, 1};
    for (const auto& f : panels)
        if (f.entity == hit.panel) normal = f.normal;
    l.cursor = true;
    l.cursorPoint = detail::madd(hit.point, normal, cursorLift);
    if (mode == XrUiMode::Ray && aim.valid) {
        l.beam = true;
        l.start = aim.position;
        l.end = hit.point;
    }
    return l;
}

// Maps a unit beam box (x, y in [-0.5, 0.5], z in [0, 1]) onto start -> end with the given thickness.
inline render::mat4 laserWorldMatrix(XrVec3 start, XrVec3 end, float thickness) {
    XrVec3 d = detail::sub(end, start);
    const float len = std::sqrt(detail::dot(d, d));
    render::mat4 m;
    if (len < 1e-6f) {
        m = render::mat4::scale({0, 0, 0});
        m.at(0, 3) = start.x; m.at(1, 3) = start.y; m.at(2, 3) = start.z;
        return m;
    }
    d = {d.x / len, d.y / len, d.z / len};
    const XrVec3 helper = std::abs(d.y) < 0.9f ? XrVec3{0, 1, 0} : XrVec3{1, 0, 0};
    XrVec3 u{helper.y * d.z - helper.z * d.y, helper.z * d.x - helper.x * d.z, helper.x * d.y - helper.y * d.x};
    const float ul = std::sqrt(detail::dot(u, u));
    u = {u.x / ul, u.y / ul, u.z / ul};
    const XrVec3 v{d.y * u.z - d.z * u.y, d.z * u.x - d.x * u.z, d.x * u.y - d.y * u.x};
    const XrVec3 c[4] = {{u.x * thickness, u.y * thickness, u.z * thickness},
                         {v.x * thickness, v.y * thickness, v.z * thickness},
                         {d.x * len, d.y * len, d.z * len}, start};
    for (int col = 0; col < 4; ++col) {
        m.at(0, col) = c[col].x;
        m.at(1, col) = c[col].y;
        m.at(2, col) = c[col].z;
        m.at(3, col) = col == 3 ? 1.0f : 0.0f;
    }
    return m;
}

// ---- GPU view -------------------------------------------------------------------------------------------
struct XrPanelViewOptions {
    float clearColor[4] = {0.06f, 0.07f, 0.09f, 1.0f};  // panel background behind the documents
    float laserThickness = 0.004f;
    float cursorRadius = 0.008f;
    render::float3 laserColor{0.55f, 0.8f, 1.0f};
    render::float3 pressedColor{1.0f, 0.75f, 0.3f};
};

class XrPanelView {
public:
    explicit XrPanelView(XrPanelViewOptions options = {}) : options_(options) {}
    ~XrPanelView() { shutdown(); }
    XrPanelView(const XrPanelView&) = delete;
    XrPanelView& operator=(const XrPanelView&) = delete;

    // Builds the laser and cursor models. The UiLayer stays owned by the caller and must outlive the attachment.
    bool init(gfx::Device& dev) {
        dev_ = &dev;
        beam_ = makeBox("XrLaser", options_.laserColor, {0.5f, 0.5f, 0.5f}, {0, 0, 0.5f});
        beamPressed_ = makeBox("XrLaserPressed", options_.pressedColor, {0.5f, 0.5f, 0.5f}, {0, 0, 0.5f});
        cursor_ = makeBox("XrCursor", {1, 1, 1}, {options_.cursorRadius, options_.cursorRadius, 0.001f}, {});
        cursorPressed_ = makeBox("XrCursorPressed", options_.pressedColor,
                                 {options_.cursorRadius * 1.4f, options_.cursorRadius * 1.4f, 0.001f}, {});
        for (auto* m : {beam_.get(), beamPressed_.get(), cursor_.get(), cursorPressed_.get()})
            if (!render::uploadModel(dev, *m)) return false;
        return true;
    }

    // Shows `layer` on `panel` (sizes from XrWorldPanel). Re-attaching resizes the target when the size changed.
    bool attach(ui::UiLayer& layer, Entity panel, const XrWorldPanel& spec) {
        if (!dev_) return false;
        layer_ = &layer;
        panel_ = panel;
        const int w = std::max(16, int(spec.pixelWidth)), h = std::max(16, int(spec.pixelHeight));
        density_ = std::max(0.25f, float(spec.density.toDouble()));
        if (!color_.valid() || w != width_ || h != height_) {
            releaseTarget();
            gfx::TextureDesc c;
            c.width = w; c.height = h; c.format = gfx::PixelFormat::RGBA8; c.renderTarget = true;
            c.label = "xr panel colour";
            color_ = dev_->createTexture(c);
            gfx::TextureDesc d = c;
            d.format = gfx::PixelFormat::Depth; d.filter = gfx::Filter::Nearest; d.label = "xr panel depth";
            depth_ = dev_->createTexture(d);
            width_ = w; height_ = h;
            if (!color_.valid() || !depth_.valid()) { releaseTarget(); return false; }
            buildQuad();
        }
        return true;
    }

    // Stops drawing into the panel and gives the layer back to the screen.
    void detach() {
        if (layer_) {
            layer_->setTarget({}, {});
            layer_->setViewport(0, 0, 0);
        }
        layer_ = nullptr;
        panel_ = kNullEntity;
    }

    Entity panel() const { return panel_; }
    gfx::TextureHandle texture() const { return color_; }

    // Events from XrWorldUiDriver for the attached panel go to the layer; the rest are ignored. Returns how many.
    int deliver(std::span<const XrUiEvent> events) {
        int n = 0;
        if (!layer_) return n;
        for (const auto& e : events)
            if (e.panel == panel_) { layer_->handleEvent(e.event); ++n; }
        return n;
    }

    // Outside any render pass: lays out the documents and draws them into the panel target.
    void renderPanel() {
        if (!layer_ || !color_.valid()) return;
        layer_->setViewport(width_, height_, density_);
        layer_->setTarget(color_, depth_);
        layer_->update();
        gfx::PassDesc pass;
        pass.colorTarget = color_;
        pass.depthTarget = depth_;
        for (int i = 0; i < 4; ++i) pass.clearColor[i] = options_.clearColor[i];
        dev_->beginPass(pass);
        dev_->setViewport({0, 0, width_, height_});
        layer_->render();
        dev_->endPass();
    }

    // Between Renderer3D::beginScene and render(): the panel quad (when `frame` is the attached panel) and lasers.
    void draw(render::Renderer3D& renderer, const XrPanelFrame* frame, std::span<const XrLaser> lasers = {}) const {
        if (frame && quad_ && frame->entity == panel_) {
            render::ModelDraw cmd;
            cmd.model = quad_.get();
            cmd.world = panelWorldMatrix(*frame);
            renderer.drawModel(cmd);
        }
        for (const auto& l : lasers) {
            if (l.beam) {
                render::ModelDraw cmd;
                cmd.model = l.pressed ? beamPressed_.get() : beam_.get();
                cmd.world = laserWorldMatrix(l.start, l.end, options_.laserThickness);
                renderer.drawModel(cmd);
            }
            if (l.cursor) {
                render::ModelDraw cmd;
                cmd.model = l.pressed ? cursorPressed_.get() : cursor_.get();
                cmd.world = render::mat4::translate({l.cursorPoint.x, l.cursorPoint.y, l.cursorPoint.z});
                renderer.drawModel(cmd);
            }
        }
    }

    void shutdown() {
        if (!dev_) return;
        detach();
        dev_->waitForResourceIdle();
        for (auto* m : {quad_.get(), beam_.get(), beamPressed_.get(), cursor_.get(), cursorPressed_.get()})
            if (m) render::releaseModel(*dev_, *m);
        quad_.reset(); beam_.reset(); beamPressed_.reset(); cursor_.reset(); cursorPressed_.reset();
        releaseTarget();
        dev_ = nullptr;
    }

private:
    static std::unique_ptr<render::Model> makeBox(const char* name, render::float3 colour, render::float3 half,
                                                  render::float3 centre) {
        auto m = std::make_unique<render::Model>();
        m->path = name;
        render::Node root; root.name = name; m->nodes.push_back(root);
        render::ProceduralMaterial mat{name, {colour.x, colour.y, colour.z, 1}, 0, 0.5f, colour, 1.5f, false};
        const int id = render::addProceduralMaterial(*m, mat);
        render::ProceduralMeshWriter w(*m, 0, name);
        w.setMaterial(id);
        w.box(centre, half);
        w.finish();
        m->finalize();
        return m;
    }

    // Unit quad facing +Z with the UI target as an emissive texture (reads the same under any lighting).
    void buildQuad() {
        if (quad_) render::releaseModel(*dev_, *quad_);
        auto m = std::make_unique<render::Model>();
        m->path = "XrPanel";
        render::Node root; root.name = "XrPanel"; root.mesh = 0; m->nodes.push_back(root);
        render::Image img;
        img.name = "#xr-panel";
        img.width = width_; img.height = height_;
        img.tex = color_;
        img.borrowedTexture = true;
        img.repeat = false;
        m->images.push_back(std::move(img));
        render::Material mat;
        mat.name = "XrPanel";
        mat.baseColor = {0, 0, 0, 1};
        mat.metallic = 0; mat.roughness = 1;
        mat.emissive = {1, 1, 1};
        mat.emissiveTex = 0;
        mat.castShadow = false;
        mat.vertexColors = false;
        m->materials.push_back(mat);
        // Texture v grows downward on a render target only where the device says so (Metal).
        const bool flip = dev_->info().renderTargetFlipY;
        const float top = flip ? 0.0f : 1.0f, bottom = flip ? 1.0f : 0.0f;
        const render::float2 uv[4] = {{0, bottom}, {1, bottom}, {1, top}, {0, top}};
        const render::float3 p[4] = {{-0.5f, -0.5f, 0}, {0.5f, -0.5f, 0}, {0.5f, 0.5f, 0}, {-0.5f, 0.5f, 0}};
        for (int i = 0; i < 4; ++i) {
            render::ModelVertex v;
            v.pos = p[i]; v.nrm = {0, 0, 1}; v.uv = uv[i]; v.tangent = {1, 0, 0, 1};
            m->vertices.push_back(v);
        }
        m->indices = {0, 1, 2, 0, 2, 3};
        render::Primitive prim;
        prim.material = 0;
        prim.firstIndex = 0; prim.indexCount = 6;
        prim.firstVertex = 0; prim.vertexCount = 4;
        render::MeshDef mesh;
        mesh.name = "XrPanel";
        mesh.primitives.push_back(prim);
        m->meshes.push_back(std::move(mesh));
        m->finalize();
        if (render::uploadModel(*dev_, *m)) quad_ = std::move(m);
    }

    void releaseTarget() {
        if (!dev_) return;
        if (quad_) { render::releaseModel(*dev_, *quad_); quad_.reset(); }
        if (color_.valid()) dev_->destroyTexture(color_);
        if (depth_.valid()) dev_->destroyTexture(depth_);
        color_ = depth_ = {};
        width_ = height_ = 0;
    }

    XrPanelViewOptions options_;
    gfx::Device* dev_ = nullptr;
    ui::UiLayer* layer_ = nullptr;
    Entity panel_ = kNullEntity;
    gfx::TextureHandle color_, depth_;
    int width_ = 0, height_ = 0;
    float density_ = 1;
    std::unique_ptr<render::Model> quad_, beam_, beamPressed_, cursor_, cursorPressed_;
};

} // namespace aiverse::xr
