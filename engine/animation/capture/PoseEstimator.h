#pragma once
// MIMIC (video mocap) — pose estimators: pictures in, keypoints out.
//
// An estimator turns one picture into raw keypoints of its landmark set (LandmarkSets.h), plus optional 68-point face
// and 21-point hands. Backends register by name:
//   "neural"  on-device network through SYNAPSE (NeuralPoseEstimator.h: RTMPose / RTMW SimCC, HRNet / ViTPose
//             heatmaps; the model file is the project's own, nothing is downloaded);
//   hosts and plugins add their own (a platform tracker, a cloud service, a test double).
// Estimators that run outside the engine (MediaPipe in Python, OpenPose) are not backends: they write a keypoint file
// that parseLandmarkJson (LandmarkJson.h) imports; tools/mocap/mediapipe_landmarks.py is the reference sidecar.
// captureFromVideo (CaptureVideo.h) drives an estimator over a REEL video and returns an image-space CaptureTrack.
#include "FingerSolver.h"
#include "LandmarkSets.h"
#include "PoseImage.h"
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::animation::capture {

struct EstimateResult {
    bool person = false;                 // false: nobody found (points empty)
    LandmarkFrame body;                  // display pixels, rows top-down; time = picture time in seconds
    CropBox box;                         // crop used for this picture
    std::vector<float3> face68;          // empty when the backend has no face
    std::array<HandPose, 2> hands{};     // confidence 0 when absent
    bool hasHands = false;
};

class PoseEstimator {
public:
    virtual ~PoseEstimator() = default;
    virtual std::string_view name() const = 0;
    virtual const LandmarkSet& landmarkSet() const = 0;
    // One picture. False only on a backend error (a picture without a person returns true with person = false).
    virtual bool estimate(const ImageView& image, EstimateResult& out, std::string* error) = 0;
    // Forget tracking state (a cut, a seek).
    virtual void reset() {}
};

// Backend options as strings ("model", "preset", "set", "backend", ...), as they come from MCP / Studio / a project file.
using EstimatorOptions = std::map<std::string, std::string>;
using EstimatorFactory = std::function<std::unique_ptr<PoseEstimator>(const EstimatorOptions&, std::string* error)>;

struct EstimatorInfo {
    std::string name, description;
    EstimatorFactory create;
};

inline std::vector<EstimatorInfo>& poseEstimatorRegistry() {
    static std::vector<EstimatorInfo> r;
    return r;
}
// Registers (or replaces) a backend.
inline void registerPoseEstimator(std::string name, std::string description, EstimatorFactory f) {
    auto& r = poseEstimatorRegistry();
    for (auto& e : r)
        if (e.name == name) { e.description = std::move(description); e.create = std::move(f); return; }
    r.push_back({std::move(name), std::move(description), std::move(f)});
}
inline std::unique_ptr<PoseEstimator> createPoseEstimator(std::string_view name, const EstimatorOptions& options, std::string* error) {
    for (const auto& e : poseEstimatorRegistry())
        if (e.name == name) return e.create(options, error);
    if (error) {
        *error = "unknown pose estimator '" + std::string(name) + "'; registered:";
        for (const auto& e : poseEstimatorRegistry()) *error += " " + e.name;
    }
    return nullptr;
}

} // namespace aiverse::animation::capture
