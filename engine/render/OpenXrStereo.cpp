#include "OpenXrStereo.h"
#include "engine/gfx/gl/WglWindow.h"
#include <unknwn.h> // IUnknown in OpenXR Win32 extension declarations
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_OPENGL
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include "engine/xr/OpenXrInput.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::render {
namespace {
void requireXr(XrResult result, const char* operation) {
    if (XR_FAILED(result))
        throw std::runtime_error(std::string("OpenXR ")+operation+" failed ("+std::to_string(result)+")");
}
constexpr auto stereo=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
constexpr auto validPose=XR_VIEW_STATE_POSITION_VALID_BIT|XR_VIEW_STATE_ORIENTATION_VALID_BIT;
}

struct OpenXrStereo::State {
    explicit State(gfx::Device& graphics) : device(graphics) {}
    gfx::Device& device;
    XrInstance instance=XR_NULL_HANDLE;
    XrSystemId system=XR_NULL_SYSTEM_ID;
    XrSession session=XR_NULL_HANDLE;
    XrSpace space=XR_NULL_HANDLE;
    HGLRC context=nullptr;
    XrEnvironmentBlendMode blend=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    bool running=false, exit=false;
    struct Eye {
        XrSwapchain chain=XR_NULL_HANDLE;
        int width=0,height=0;
        std::vector<XrSwapchainImageOpenGLKHR> images;
    };
    std::array<Eye,2> eyes{};
    std::unique_ptr<xr::OpenXrInput> input;
    lib::gameplay::enhanced::XrInput* sink=nullptr;
    bool inputFocused=false;
    ~State() {
        if(context)gfx::activateWglDevice(device);
        input.reset();
        if(viewSpace)xrDestroySpace(viewSpace);
        for (auto& eye:eyes) if(eye.chain)xrDestroySwapchain(eye.chain);
        if(space)xrDestroySpace(space);
        if(session)xrDestroySession(session);
        if(instance)xrDestroyInstance(instance);
    }
    void open() {
        if(!gfx::activateWglDevice(device))throw std::runtime_error("OpenXR requires the current GL33 device");
        context=wglGetCurrentContext();
        const std::vector<std::string> inputExtensions=xr::OpenXrInput::availableExtensions();
        std::vector<const char*> extensions{XR_KHR_OPENGL_ENABLE_EXTENSION_NAME};
        for(const auto& name:inputExtensions)extensions.push_back(name.c_str());
        XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
        std::memcpy(create.applicationInfo.applicationName,"AIVERSE LENS",sizeof("AIVERSE LENS"));
        std::memcpy(create.applicationInfo.engineName,"AIVERSE",sizeof("AIVERSE"));
        create.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
        create.enabledExtensionCount=uint32_t(extensions.size());
        create.enabledExtensionNames=extensions.data();
        requireXr(xrCreateInstance(&create,&instance),"create instance");
        XrSystemGetInfo systemInfo{XR_TYPE_SYSTEM_GET_INFO};
        systemInfo.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        requireXr(xrGetSystem(instance,&systemInfo,&system),"find headset");
        PFN_xrVoidFunction fn=nullptr;
        requireXr(xrGetInstanceProcAddr(instance,"xrGetOpenGLGraphicsRequirementsKHR",&fn),"graphics requirements entry");
        XrGraphicsRequirementsOpenGLKHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR};
        if(!fn)throw std::runtime_error("Missing OpenXR GL requirements function");
        requireXr(reinterpret_cast<PFN_xrGetOpenGLGraphicsRequirementsKHR>(fn)(instance,system,&req),"graphics requirements");
        GLint major=0,minor=0;
        glGetIntegerv(0x821B,&major);glGetIntegerv(0x821C,&minor);
        const auto version=XR_MAKE_VERSION(major,minor,0);
        if(version<req.minApiVersionSupported || version>req.maxApiVersionSupported)
            throw std::runtime_error("OpenXR runtime does not support this GL context version");
        XrGraphicsBindingOpenGLWin32KHR binding{XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR};
        binding.hDC=wglGetCurrentDC();binding.hGLRC=context;
        XrSessionCreateInfo info{XR_TYPE_SESSION_CREATE_INFO};
        info.next=&binding;info.systemId=system;
        requireXr(xrCreateSession(instance,&info,&session),"create session");
        try {
            input=std::make_unique<xr::OpenXrInput>(instance,system,session,inputExtensions);
        } catch(const std::exception&) {
            input.reset();  // stereo output keeps working without input
        }
        XrReferenceSpaceCreateInfo ref{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        ref.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;
        ref.poseInReferenceSpace.orientation.w=1.f;
        requireXr(xrCreateReferenceSpace(session,&ref,&space),"local space");
        uint32_t count=0;
        requireXr(xrEnumerateEnvironmentBlendModes(instance,system,stereo,0,&count,nullptr),"blend count");
        std::vector<XrEnvironmentBlendMode> modes(count);
        requireXr(xrEnumerateEnvironmentBlendModes(instance,system,stereo,count,&count,modes.data()),"blend modes");
        if(modes.empty())throw std::runtime_error("OpenXR runtime has no stereo blend mode");
        if(std::find(modes.begin(),modes.end(),blend)==modes.end())blend=modes.front();
        requireXr(xrEnumerateSwapchainFormats(session,0,&count,nullptr),"format count");
        std::vector<int64_t> formats(count);
        requireXr(xrEnumerateSwapchainFormats(session,count,&count,formats.data()),"formats");
        if(std::find(formats.begin(),formats.end(),GL_SRGB8_ALPHA8)==formats.end())
            throw std::runtime_error("OpenXR runtime requires a different colour format");
        XrViewConfigurationView views[2]={{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};
        requireXr(xrEnumerateViewConfigurationViews(instance,system,stereo,2,&count,views),"stereo views");
        if(count!=2)throw std::runtime_error("OpenXR requires two views");
        for(size_t i=0;i<2;++i) {
            auto& eye=eyes[i];
            XrSwapchainCreateInfo desc{XR_TYPE_SWAPCHAIN_CREATE_INFO};
            desc.width=views[i].recommendedImageRectWidth;
            desc.height=views[i].recommendedImageRectHeight;
            desc.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
            desc.format=GL_SRGB8_ALPHA8;
            desc.sampleCount=desc.faceCount=desc.arraySize=desc.mipCount=1;
            requireXr(xrCreateSwapchain(session,&desc,&eye.chain),"create eye swapchain");
            eye.width=int(desc.width);eye.height=int(desc.height);
            requireXr(xrEnumerateSwapchainImages(eye.chain,0,&count,nullptr),"image count");
            if(!count)throw std::runtime_error("No OpenXR eye images");
            eye.images.resize(count,{XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR});
            requireXr(xrEnumerateSwapchainImages(eye.chain,count,&count,
                reinterpret_cast<XrSwapchainImageBaseHeader*>(eye.images.data())),"eye images");
        }
    }

    void poll() {
        for(;;) {
            XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
            const auto status=xrPollEvent(instance,&event);
            if(status==XR_EVENT_UNAVAILABLE)return;
            requireXr(status,"poll");
            if(event.type==XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING){exit=true;return;}
            if(event.type==XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED && input){input->interactionProfileChanged();continue;}
            if(event.type!=XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)continue;
            const auto& change=reinterpret_cast<const XrEventDataSessionStateChanged&>(event);
            if(change.session!=session)continue;
            if(input)input->sessionStateChanged(change.state);
            if(change.state==XR_SESSION_STATE_READY && !running) {
                XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                begin.primaryViewConfigurationType=stereo;
                requireXr(xrBeginSession(session,&begin),"begin session");
                running=true;
            } else if(change.state==XR_SESSION_STATE_STOPPING && running) {
                running=false;
                requireXr(xrEndSession(session),"end session");
            } else if(change.state==XR_SESSION_STATE_EXITING || change.state==XR_SESSION_STATE_LOSS_PENDING) {
                exit=true;return;
            }
        }
    }

    void syncInput(XrTime time) {
        if(!sink)return;
        lib::gameplay::enhanced::XrFrame sample;
        if(input && input->sync(space,time,sample)) {
            // Head pose for the rig: the LOCAL view space at the same predicted time.
            sample.head=viewPose(time);
            sink->submit(sample);
            inputFocused=true;
        } else if(inputFocused) {
            sink->focusLost();
            inputFocused=false;
        }
    }
    lib::gameplay::enhanced::XrPose viewPose(XrTime time) {
        if(!viewSpace) {
            XrReferenceSpaceCreateInfo ref{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
            ref.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;
            ref.poseInReferenceSpace.orientation.w=1.f;
            if(XR_FAILED(xrCreateReferenceSpace(session,&ref,&viewSpace)))return {};
        }
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        constexpr XrSpaceLocationFlags need=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        if(XR_FAILED(xrLocateSpace(viewSpace,space,time,&loc)) || (loc.locationFlags&need)!=need)return {};
        const auto& p=loc.pose.position; const auto& q=loc.pose.orientation;
        return {{p.x,p.y,p.z},{q.x,q.y,q.z,q.w},true};
    }
    XrSpace viewSpace=XR_NULL_HANDLE;

    bool renderPair(const XrFrameState& frame,const Camera& camera,const std::array<uint64_t,2>& keys,
                    const Render& render,std::array<XrCompositionLayerProjectionView,2>& layers) {
        XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
        locate.viewConfigurationType=stereo;
        locate.space=space;locate.displayTime=frame.predictedDisplayTime;
        XrViewState state{XR_TYPE_VIEW_STATE};
        XrView views[2]={{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
        uint32_t count=0;
        requireXr(xrLocateViews(session,&locate,&state,2,&count,views),"locate eyes");
        if(count!=2 || (state.viewStateFlags&validPose)!=validPose)return false;
        CameraXrFrame predicted;
        predicted.predictedDisplayTime=double(frame.predictedDisplayTime)*1e-9;
        for(size_t i=0;i<2;++i) {
            const auto& v=views[i];
            const auto& p=v.pose.position;
            const auto& q=v.pose.orientation;
            auto& eye=predicted.eyes[i];
            eye.position={p.x,p.y,p.z};eye.orientation={q.x,q.y,q.z,q.w};
            eye.leftTan=std::tan(v.fov.angleLeft);eye.rightTan=std::tan(v.fov.angleRight);
            eye.downTan=std::tan(v.fov.angleDown);eye.upTan=std::tan(v.fov.angleUp);
            eye.width=eyes[i].width;eye.height=eyes[i].height;eye.targetAssetKey=keys[i];
            layers[i]={XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
            layers[i].pose=v.pose;layers[i].fov=v.fov;
            layers[i].subImage.swapchain=eyes[i].chain;
            layers[i].subImage.imageRect.extent={eye.width,eye.height};
        }
        Pair pair{};
        if(!makeXrCameraViews(predicted,camera,pair))return false;
        const auto targets=render(pair,predicted.predictedDisplayTime);
        if(!targets[0].valid() || !targets[1].valid() || targets[0]==targets[1])
            throw std::runtime_error("LENS needs two distinct eye targets");
        if(!gfx::activateWglDevice(device) || wglGetCurrentContext()!=context)
            throw std::runtime_error("OpenXR rendering context changed");
        for(size_t i=0;i<2;++i) {
            auto& eye=eyes[i];
            XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
            uint32_t index=0;
            requireXr(xrAcquireSwapchainImage(eye.chain,&acquire,&index),"acquire eye");
            XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
            wait.timeout=XR_INFINITE_DURATION;
            XrResult waited;
            do {waited=xrWaitSwapchainImage(eye.chain,&wait);} while(waited==XR_TIMEOUT_EXPIRED);
            requireXr(waited,"wait for eye");
            XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
            bool copied=false;
            try {
                copied=index<eye.images.size() && gfx::blitWglColor(device,targets[i],
                    eye.images[index].image,eye.width,eye.height);
            } catch(...) {
                xrReleaseSwapchainImage(eye.chain,&release);
                throw;
            }
            requireXr(xrReleaseSwapchainImage(eye.chain,&release),"release eye");
            if(!copied)throw std::runtime_error("OpenXR eye copy failed");
        }
        return true;
    }
};

OpenXrStereo::OpenXrStereo(gfx::Device& device):state_(std::make_unique<State>(device)) {
    state_->open();
}
OpenXrStereo::~OpenXrStereo()=default;
void OpenXrStereo::attachInput(lib::gameplay::enhanced::XrInput* input) {
    if(state_->sink && state_->inputFocused)state_->sink->focusLost();
    state_->sink=input;
    state_->inputFocused=false;
}
xr::OpenXrInput* OpenXrStereo::input() { return state_->input.get(); }
void OpenXrStereo::requestExit() {
    if(state_->running)requireXr(xrRequestExitSession(state_->session),"request exit");
    else state_->exit=true;
}
OpenXrStereo::Result OpenXrStereo::frame(const Camera& camera,const std::array<uint64_t,2>& keys,
                                         const Render& render) {
    auto& s=*state_;
    if(s.exit)return Result::Exit;
    if(!gfx::activateWglDevice(s.device) || wglGetCurrentContext()!=s.context)
        throw std::runtime_error("OpenXR frame must run on the original GL context");
    s.poll();
    if(s.exit)return Result::Exit;
    if(!s.running)return Result::Idle;
    XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState frame{XR_TYPE_FRAME_STATE};
    requireXr(xrWaitFrame(s.session,&wait,&frame),"wait frame");
    s.syncInput(frame.predictedDisplayTime);
    XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
    const auto started=xrBeginFrame(s.session,&begin);
    requireXr(started,"begin frame");
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
    end.displayTime=frame.predictedDisplayTime;
    end.environmentBlendMode=s.blend;
    std::array<XrCompositionLayerProjectionView,2> views{};
    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer.space=s.space;layer.viewCount=2;layer.views=views.data();
    const auto* projection=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer);
    try {
        if(frame.shouldRender && started!=XR_FRAME_DISCARDED && s.renderPair(frame,camera,keys,render,views)) {
            end.layerCount=1;end.layers=&projection;
        }
    } catch(...) {
        // Balance begin/end without submitting a half-rendered pair.
        xrEndFrame(s.session,&end);
        s.exit=true;
        throw;
    }
    requireXr(xrEndFrame(s.session,&end),"submit frame");
    return end.layerCount?Result::Submitted:Result::Idle;
}
} // namespace aiverse::render
