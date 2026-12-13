#include "HeadlessModelCapture.h"
#include "engine/render/HeadlessModelFrame.h"
#include "engine/render/CameraPng.h"
#include <cstdio>
#include <cstdlib>

namespace aiverse::modelview {
int captureHeadlessModel(const std::string& backend,const std::string& path,const std::string& output) {
    if(!render::headlessModelBackendAvailable(backend)) {
        std::fprintf(stderr,"Unavailable capture backend: %s\n",backend.c_str());
        return 2;
    }
    try {
        const auto model=render::loadHeadlessModel(path);
        // Optional review overrides: AIVERSE_CAPTURE_SIZE (pixels, 64-4096), AIVERSE_CAPTURE_YAW / _PITCH (radians).
        auto env=[](const char* k,double d){const char* v=std::getenv(k);return v&&*v?std::atof(v):d;};
        const double size=env("AIVERSE_CAPTURE_SIZE",512);
        const uint32_t side=uint32_t(size>=64&&size<=4096?size:512);
        const auto pixels=render::renderHeadlessModelFrame(*model,backend,side,side,float(env("AIVERSE_CAPTURE_YAW",.55)),float(env("AIVERSE_CAPTURE_PITCH",.3)));
        if(!render::cameraWritePngRgba8(output,side,side,pixels)) throw std::runtime_error("could not write model capture");
        return 0;
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
}
