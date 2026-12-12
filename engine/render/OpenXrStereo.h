#pragma once
#include "CameraXrViews.h"
#include "engine/gfx/Gfx.h"
#include <functional>
#include <memory>

namespace aiverse::lib::gameplay::enhanced { class XrInput; }
namespace aiverse::xr { class OpenXrInput; }

namespace aiverse::render {
// Optional native presentation host. Construct, pump and destroy on the
// GL owner thread, before the graphics device and its window are released.
class OpenXrStereo {
public:
    enum class Result { Idle, Submitted, Exit };
    using Pair = std::array<CameraCaptureView,2>;
    using Targets = std::array<gfx::TextureHandle,2>;
    // Replay one prepared epoch. Return two resolved, display-encoded
    // RGBA8 textures. End all passes but leave the RHI frame open.
    using Render = std::function<Targets(const Pair&,double predictedSeconds)>;
    explicit OpenXrStereo(gfx::Device&);
    ~OpenXrStereo();
    OpenXrStereo(const OpenXrStereo&)=delete;
    OpenXrStereo& operator=(const OpenXrStereo&)=delete;
    Result frame(const Camera&, const std::array<uint64_t,2>& targetKeys, const Render&);
    void requestExit();
    // InputFlow XR (roadmap xr-ar X2): controllers and hands are sampled after xrWaitFrame of every frame()
    // and submitted to `input` (nullptr detaches); losing XR focus calls input->focusLost() once.
    void attachInput(lib::gameplay::enhanced::XrInput* input);
    // Session input (vibration, current profiles); nullptr when the runtime refused the action set.
    xr::OpenXrInput* input();
private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace aiverse::render
