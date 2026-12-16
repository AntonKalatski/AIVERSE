#pragma once
#include "Model.h"
#include <span>
namespace aiverse::render {
bool headlessModelBackendAvailable(const std::string& backend);
std::unique_ptr<Model> loadHeadlessModel(const std::string& utf8Path);
// Optional offline inspection settings. vertexLight holds one nonnegative
// diffuse multiplier per model vertex, in the bind pose, for this call only.
// Empty uses the default directional light. Zero fovY keeps the camera default.
struct HeadlessModelLook {
    float fovY=0;
    std::span<const float> vertexLight{};
    // Extra scene units behind the framing volume, e.g. for studio receivers.
    float farPadding=0;
};
// Returns top-down RGBA8. Angles are in radians; the bind pose is framed automatically.
std::vector<uint8_t> renderHeadlessModelFrame(const Model& model,const std::string& backend,
                                              int width,int height,float yaw,float pitch,HeadlessModelLook look={});
// Same capture from an explicit camera (first-person or cinematic: Camera::setPose, fovY, zNear/zFar).
std::vector<uint8_t> renderHeadlessModelFrame(const Model& model,const std::string& backend,
                                              int width,int height,const Camera& camera,HeadlessModelLook look={});
}
