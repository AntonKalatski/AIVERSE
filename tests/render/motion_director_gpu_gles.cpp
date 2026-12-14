// Motion Director GPU twin on GLES 3.1 (surfaceless EGL; SKIP 77 without it).
#include "motion_director_gpu_fixture.h"
#include <EGL/egl.h>
#include <GLES3/gl3.h>
namespace {
struct Context {
    EGLDisplay display=EGL_NO_DISPLAY;
    EGLSurface surface=EGL_NO_SURFACE;
    EGLContext context=EGL_NO_CONTEXT;
    bool init() {
        display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if(display==EGL_NO_DISPLAY||!eglInitialize(display,nullptr,nullptr)||
           !eglBindAPI(EGL_OPENGL_ES_API))return false;
        const EGLint attr[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,0x40,EGL_NONE};
        EGLConfig config=nullptr;EGLint count=0;
        if(!eglChooseConfig(display,attr,&config,1,&count)||count<1)return false;
        const EGLint size[]={EGL_WIDTH,8,EGL_HEIGHT,8,EGL_NONE};
        const EGLint version[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
        surface=eglCreatePbufferSurface(display,config,size);
        context=eglCreateContext(display,config,EGL_NO_CONTEXT,version);
        return surface!=EGL_NO_SURFACE&&context!=EGL_NO_CONTEXT&&
            eglMakeCurrent(display,surface,surface,context);
    }
    ~Context(){
        if(display==EGL_NO_DISPLAY)return;
        eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        if(context!=EGL_NO_CONTEXT)eglDestroyContext(display,context);
        if(surface!=EGL_NO_SURFACE)eglDestroySurface(display,surface);
        eglTerminate(display);
    }
};
}
namespace aiverse::platform { bool readContentFile(const std::string&, std::string& out) { out.clear(); return false; } }
int main() {
    Context context;
    if(!context.init())return 77;
    GLint major=0,minor=0;
    glGetIntegerv(GL_MAJOR_VERSION,&major);glGetIntegerv(GL_MINOR_VERSION,&minor);
    if(major<3||(major==3&&minor<1))return 77;
    auto d=aiverse::gfx::createGLDevice(aiverse::gfx::Backend::GLES3);
    if(!d)return 1;
    if(!aiverse::spatial::GpuFlatQuery::supported(*d))return 77;
    return aiverse::computegpu::test::runMotionDirectorGpu(*d);
}
