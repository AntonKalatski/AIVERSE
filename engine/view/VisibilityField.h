// Generic View visibility field and visual fog overlay.
// The host supplies the visibility mask; this does NOT authorize gameplay.
#pragma once
#include <cstdint>
#include <string>
#include <functional>
#include <memory>
#include <stdexcept>
#include <span>
#include <utility>
#include <vector>
#include "engine/data/Json.h"
#include "engine/gfx/Gfx.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/NativePresentationRetirement.h"
#include "engine/render/GpuOwnedMemory.h"
#include "engine/view/FogStyle.h"

namespace aiverse::view {

// Fog of war has no end: the sheet and the 3D layer run this many world units past every map edge, and out
// there everything reads as never explored (docs/fog-of-war.md "Past the map edge").
inline constexpr float kFogOfWarMargin = 4096.0f;

struct VisibilityLook {
    enum Style : int { Smooth = 0, Cells = 1, Grid = 2, Pattern = 3 };
    bool show = true;                // false: the view draws no fog (the simulation still hides enemies)
    float color[3] = {8 / 255.0f, 10 / 255.0f, 14 / 255.0f};
    float unexplored = 0.92f, explored = 0.47f;   // opacity of the fog over never-seen / seen-before ground
    Style style = Smooth;
    int softness = 2;                // blur radius in cells (smooth, pattern)
    float fade = 0.3f;               // seconds for a cell to clear or fog over again
    float noise = 0;                 // 0..1: cloudy, moving edges
    float height = 1.3f;             // sheet height above the ground (covers units and low buildings)
    float gridColor[3] = {1, 1, 1};
    float gridAlpha = 0;             // cell grid lines (0 = none)
    bool gridEverywhere = false;     // grid over the whole map, not only under the fog
    // Styles (engine/view/FogStyle.h; "preset" fills these, explicit keys override). Shared by the Fog Sheet,
    // heightfield terrain and planets.
    enum CoverPattern : int { Flat = 0, Clouds = 1, Paper = 2, Tactical = 3, Pixel = 4 };
    CoverPattern pattern = Flat;     // cover over never-seen ground
    float patternScale = 1;          // cells per pattern unit
    float cover2[3] = {0.55f, 0.58f, 0.66f};      // second cover colour: cloud shade, ink hatching, grid lines
    float patternContrast = 1;       // 0..1
    float exploredColor[3] = {8 / 255.0f, 10 / 255.0f, 14 / 255.0f};   // wash over explored ground (default: color)
    bool exploredColorSet = false;
    float edgeColor[3] = {1, 1, 1};
    float edge = 0;                  // 0..1 rim on the sight / explored boundaries
    float edgeWidth = 0.08f;         // 0..1 of the field ramp
    float desaturate = 0;            // 0..1 grade of remembered ground (terrain / planets; the sheet: a wash)
    float darken = 0;                // 0..1
    float gradeTint[3] = {1, 1, 1};
    float scanlines = 0;             // 0..1 on remembered ground
    std::string preset = "classic";
    // Remembered objects (fog memory, rules fogOfWar.memory): drawn as ghosts of their last seen state.
    float memoryTint[3] = {0.78f, 0.82f, 0.92f};   // multiplies the ghost's colour
    float memoryOpacity = 0.85f;                   // 0..1
    float memoryDesaturate = 0.6f;                 // 0..1: team colour and tint towards grey
    // 3D fog (optional, off by default): a volumetric cloud layer over the map shaped by the same field, drawn by
    // PRISMA LocalFog (HDR frames). Without HDR or on the low tier the flat look above is all that draws.
    struct Volume {
        bool enabled = false;
        // "clouds": a lit cloud bank (wall at the sight edge); "shroud": a low dark layer hugging the ground that
        // darkens remembered ground and blacks out the unknown, with drifting smoke on the sight edge.
        enum Style : int { Clouds = 0, Shroud = 1 } style = Clouds;
        float edge = 0;                            // shroud: smoke strength on the sight edge (0..10)
        float height = 6;                          // layer top above never-seen ground, world units (cells)
        float density = 2.5f;                      // extinction per unit inside the bank
        float explored = 0.12f;                    // 0..1: layer height and density over remembered ground (0: clear)
        float color[3] = {0.8f, 0.82f, 0.86f};     // scattering albedo
        float scale = 5;                           // cloud cell size, world units
        float coverage = 0.7f;                     // 0..1: fuller banks
        float softness = 0.3f;                     // 0.01..1
        float wind[2] = {0.35f, 0.15f};            // drift, world units per second (x, z)
        float selfShadow = 1;                      // 0..1 sun shadowing inside the clouds (dark bases)
        float ambient = 0.3f;                      // 0..10 ambient fill
    } volume;
};

// Host-defined base styling followed by optional view-specific overrides. "preset" (classic, memory, clouds,
// paper, tactical, pixel) starts the look; every other key overrides it.
VisibilityLook parseVisibilityLook(const Json& rulesFog, const Json& gameFog);
// Reset `look` to a named preset; false (and classic) for an unknown name.
bool applyFogPreset(VisibilityLook& look, const std::string& name);


class VisibilityField {
public:
    // Shader and pipeline are staged first; partial creation errors never
    // publish GPU handles into a live field.
    bool init(gfx::Device& dev);
    // Safe for hosts without a prior full-device completion proof. A refused
    // idle barrier leaves all published handles owned and retryable.
    bool shutdownAfterGpuIdle();
    // Caller must already have established GPU idle (GameView::shutdown does).
    void shutdown();
    bool ready() const { return pipe_.valid(); }
    void setLook(const VisibilityLook& look) { look_ = look; dirty_ = true; ++revision_; }
    const VisibilityLook& look() const { return look_; }

    // Sheet draped over the ground. Creates replacement buffers/texture
    // before replacing the live set; on failure throws and preserves old
    // texture, buffers, visibility data and indices. Replacing live handles
    // requires a successful full-device idle boundary.
    void build(gfx::Device& dev, int w, int h, const std::function<float(float, float)>& height);
    // Per frame: vision of the viewer (0/1/2 per cell) -> faded + blurred field, uploaded when it changed.
    // Returns true when the field changed this frame.
    // Staged sheet mesh: GPU VB/IB and optional new map-sized CPU field are
    // private until the owner cohort commits. Unlike legacy build(), this
    // path never waits for full GPU idle or modifies live presentation state.
    class PreparedSheet final {
        friend class VisibilityField;
    public:
        PreparedSheet()=default;
        PreparedSheet(const PreparedSheet&)=delete;
        PreparedSheet& operator=(const PreparedSheet&)=delete;
        ~PreparedSheet() noexcept {
            if(!dev_)return;
            if(ib_.valid())try {dev_->destroyBuffer(ib_);}catch(...) {}
            if(vb_.valid())try {dev_->destroyBuffer(vb_);}catch(...) {}
        }
    private:
        VisibilityField* owner_=nullptr;
        gfx::Device* dev_=nullptr;
        uint64_t revision_=0;
        gfx::BufferHandle vb_{},ib_{};
        uint32_t indexCount_=0;
        int width_=0,height_=0;
        bool resize_=false;
        std::vector<uint8_t> target_,cur_,field_;
    };
    bool sheetMatches(int w,int h) const noexcept {
        return vb_.valid() && ib_.valid() && w_==w && h_==h;
    }
    bool needsSheetRebuild(int w,int h) const noexcept {
        return !sheetMatches(w,h);
    }
    std::unique_ptr<PreparedSheet> prepareSheet(gfx::Device& dev,int w,int h,
        const std::function<float(float,float)>& height);
    // Phase 1 stages a new faded/blurred field and private R8 GPU texture,
    // with no mutation to the currently sampled fog texture or clock.
    // Phase 2 publishes the prepared result after all dependent owners have
    // prepared successfully; abandoned candidates destroy only private RHI.
    class PreparedUpdate final {
        friend class VisibilityField;
    public:
        PreparedUpdate()=default;
        PreparedUpdate(const PreparedUpdate&)=delete;
        PreparedUpdate& operator=(const PreparedUpdate&)=delete;
        ~PreparedUpdate() noexcept {
            if(dev_ && tex_.valid()) {
                try {dev_->destroyTexture(tex_);} catch(...) {}
            }
        }
        bool changed() const noexcept{return changed_;}
        const std::vector<uint8_t>& field() const noexcept{return field_;}
    private:
        gfx::Device* dev_=nullptr;
        gfx::TextureHandle tex_{};
        VisibilityField* owner_=nullptr;
        uint64_t revision_=0;
        std::vector<uint8_t> target_,cur_,field_;
        std::vector<uint16_t> tmp_;
        double lastTime_=-1;
        bool dirty_=false,fading_=false,changed_=false,unchangedOnly_=false;
    };
    std::unique_ptr<PreparedUpdate> prepareUpdate(
        std::span<const uint8_t> vision,int w,int h,double time,
        const PreparedSheet* stagedSheet=nullptr);
    // Publish BOTH sheet and field after the whole owner cohort prepares.
    // Never allocates GPU resources or waits for idle during commit.
    // Invariant violations are fatal because no partial publication may escape.
    bool commitPreparedFrame(std::unique_ptr<PreparedSheet> sheet,
                             std::unique_ptr<PreparedUpdate> field) noexcept;
    // Same-size editor sculpt: update only the height-draped Fog Sheet.
    // Retains the R8 GPU texture, all target/cur/blur pixels, animation
    // clock and viewer memory. A map-size change must still use
    // commitPreparedFrame(sheet,field) to install a new sized R8 image.
    bool commitPreparedSheet(std::unique_ptr<PreparedSheet> sheet) noexcept;
    bool commitPreparedUpdate(std::unique_ptr<PreparedUpdate> candidate);
    bool update(std::span<const uint8_t> vision,int w,int h,double time);
    // Existing vector callers remain source-compatible; host buffers
    // can now be passed as a non-owning span without a temporary vector.
    bool update(const std::vector<uint8_t>& vision,int w,int h,double time) {
        return update(std::span<const uint8_t>(vision.data(),vision.size()),
                      w,h,time);
    }
    const std::vector<uint8_t>& field() const { return field_; }
    // Optional blur replacing the box blur over the grid rectangle (planets: stacked face rows need a
    // seam-aware neighbourhood). Called with the faded field and the blur radius in cells; null = box blur.
    void setBlur(std::function<void(std::vector<uint8_t>& field, int radius)> fn) { blur_ = std::move(fn); dirty_ = true; ++revision_; }
    gfx::TextureHandle texture() const { return tex_; }
    int width() const { return w_; }
    int height() const { return h_; }
    size_t pendingGpuRetirements() const noexcept {return retired_.pending();}
    uint64_t stateRevision() const noexcept {return revision_;}
    bool collectRetired(gfx::Device& dev) {
        if(!dev_)return true;
        if(dev_!=&dev)throw std::logic_error("VisibilityField retirement: wrong device");
        return retired_.collect(dev);
    }
    render::GpuOwnedMemoryStats ownedGpuMemoryStats() const {
        if (!dev_) return {};
        render::GpuOwnedMemoryCounter c(*dev_);
        c.buffer(vb_);c.buffer(ib_);c.texture(tex_);
        return c.stats();
    }
    // Draws the sheet (Renderer3D custom draw after the scene). `cells`: weak tier forces Cells.
    void drawCandidate(PreparedSheet*,PreparedUpdate*,render::Renderer3D&,double,bool);
    // outsideOnly: draw only past the map edge (heightfield maps grade their own ground in the terrain shader)
    void draw(render::Renderer3D& r, double time, bool lowTier, bool outsideOnly = false);

private:
    gfx::Device* dev_ = nullptr;
    render::NativePresentationRetirement retired_;
    uint64_t revision_=1;
    gfx::ShaderHandle shader_;
    gfx::PipelineHandle pipe_;
    gfx::BufferHandle vb_, ib_;
    gfx::TextureHandle tex_;
    uint32_t indexCount_ = 0;
    int w_ = 0, h_ = 0;
    VisibilityLook look_;
    std::vector<uint8_t> target_, cur_, field_;
    std::vector<uint16_t> tmp_;
    double lastTime_ = -1;
    bool dirty_ = true, fading_ = false;
    std::function<void(std::vector<uint8_t>&, int)> blur_;
};

} // namespace aiverse::game
