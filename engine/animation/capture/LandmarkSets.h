#pragma once
// MIMIC (video mocap) — keypoint formats of common pose estimators and their mapping to CaptureJoint.
//
// A canonical joint is the average of up to four source points (Pelvis = mid hips, Neck = mid shoulders, Head = mid
// ears). A joint the format lacks maps to nothing and stays absent (confidence 0). "Left" is the subject's left in
// every format below.
#include "CaptureSkeleton.h"
#include <algorithm>
#include <initializer_list>

namespace aiverse::animation::capture {

struct LandmarkSource {
    std::array<int16_t, 4> index{-1, -1, -1, -1};
    uint8_t count = 0;
};

struct LandmarkSet {
    std::string id;                          // "blazepose33", "coco17", "halpe26", "wholebody133", "body25"
    std::string name;
    size_t pointCount = 0;
    std::array<LandmarkSource, kCaptureJointCount> map{};
};

namespace landmark_detail {
inline void put(LandmarkSet& s, CaptureJoint j, std::initializer_list<int> src) {
    LandmarkSource m;
    for (int i : src) if (m.count < 4) m.index[m.count++] = int16_t(i);
    s.map[size_t(j)] = m;
}
// COCO 17 body layout, shared by COCO, Halpe and COCO-WholeBody (indices 0-16).
inline void coco17Body(LandmarkSet& s) {
    using J = CaptureJoint;
    put(s, J::Nose, {0}); put(s, J::LeftEye, {1}); put(s, J::RightEye, {2}); put(s, J::LeftEar, {3}); put(s, J::RightEar, {4});
    put(s, J::Head, {3, 4});
    put(s, J::LeftShoulder, {5}); put(s, J::RightShoulder, {6}); put(s, J::Neck, {5, 6});
    put(s, J::LeftElbow, {7}); put(s, J::RightElbow, {8}); put(s, J::LeftWrist, {9}); put(s, J::RightWrist, {10});
    put(s, J::LeftHip, {11}); put(s, J::RightHip, {12}); put(s, J::Pelvis, {11, 12});
    put(s, J::LeftKnee, {13}); put(s, J::RightKnee, {14}); put(s, J::LeftAnkle, {15}); put(s, J::RightAnkle, {16});
}
} // namespace landmark_detail

inline LandmarkSet blazePose33() {
    using J = CaptureJoint; using landmark_detail::put;
    LandmarkSet s{"blazepose33", "MediaPipe BlazePose (33)", 33, {}};
    put(s, J::Nose, {0}); put(s, J::LeftEye, {2}); put(s, J::RightEye, {5}); put(s, J::LeftEar, {7}); put(s, J::RightEar, {8});
    put(s, J::Head, {7, 8});
    put(s, J::LeftShoulder, {11}); put(s, J::RightShoulder, {12}); put(s, J::Neck, {11, 12});
    put(s, J::LeftElbow, {13}); put(s, J::RightElbow, {14}); put(s, J::LeftWrist, {15}); put(s, J::RightWrist, {16});
    put(s, J::LeftHand, {17, 19}); put(s, J::RightHand, {18, 20});
    put(s, J::LeftHip, {23}); put(s, J::RightHip, {24}); put(s, J::Pelvis, {23, 24});
    put(s, J::LeftKnee, {25}); put(s, J::RightKnee, {26}); put(s, J::LeftAnkle, {27}); put(s, J::RightAnkle, {28});
    put(s, J::LeftHeel, {29}); put(s, J::RightHeel, {30}); put(s, J::LeftToe, {31}); put(s, J::RightToe, {32});
    return s;
}
inline LandmarkSet coco17() {
    LandmarkSet s{"coco17", "COCO (17)", 17, {}};
    landmark_detail::coco17Body(s);
    return s;
}
inline LandmarkSet halpe26() {
    using J = CaptureJoint; using landmark_detail::put;
    LandmarkSet s{"halpe26", "Halpe (26)", 26, {}};
    landmark_detail::coco17Body(s);
    put(s, J::Neck, {18}); put(s, J::Pelvis, {19});
    put(s, J::LeftToe, {20, 22}); put(s, J::RightToe, {21, 23}); put(s, J::LeftHeel, {24}); put(s, J::RightHeel, {25});
    return s;
}
// COCO-WholeBody (RTMW / RTMW3D): body 0-16, feet 17-22, face 23-90, left hand 91-111, right hand 112-132.
inline LandmarkSet wholeBody133() {
    using J = CaptureJoint; using landmark_detail::put;
    LandmarkSet s{"wholebody133", "COCO-WholeBody / RTMW (133)", 133, {}};
    landmark_detail::coco17Body(s);
    put(s, J::LeftToe, {17, 18}); put(s, J::LeftHeel, {19}); put(s, J::RightToe, {20, 21}); put(s, J::RightHeel, {22});
    put(s, J::LeftHand, {91 + 9}); put(s, J::RightHand, {112 + 9});   // middle finger knuckle
    return s;
}
inline LandmarkSet openPoseBody25() {
    using J = CaptureJoint; using landmark_detail::put;
    LandmarkSet s{"body25", "OpenPose BODY_25", 25, {}};
    put(s, J::Nose, {0}); put(s, J::Neck, {1});
    put(s, J::RightShoulder, {2}); put(s, J::RightElbow, {3}); put(s, J::RightWrist, {4});
    put(s, J::LeftShoulder, {5}); put(s, J::LeftElbow, {6}); put(s, J::LeftWrist, {7});
    put(s, J::Pelvis, {8}); put(s, J::RightHip, {9}); put(s, J::RightKnee, {10}); put(s, J::RightAnkle, {11});
    put(s, J::LeftHip, {12}); put(s, J::LeftKnee, {13}); put(s, J::LeftAnkle, {14});
    put(s, J::RightEye, {15}); put(s, J::LeftEye, {16}); put(s, J::RightEar, {17}); put(s, J::LeftEar, {18});
    put(s, J::Head, {17, 18});
    put(s, J::LeftToe, {19, 20}); put(s, J::LeftHeel, {21}); put(s, J::RightToe, {22, 23}); put(s, J::RightHeel, {24});
    return s;
}

inline const std::vector<LandmarkSet>& landmarkSets() {
    static const std::vector<LandmarkSet> sets = {blazePose33(), coco17(), halpe26(), wholeBody133(), openPoseBody25()};
    return sets;
}
inline const LandmarkSet* findLandmarkSet(std::string_view id) {
    for (const auto& s : landmarkSets()) if (s.id == id) return &s;
    return nullptr;
}

// Raw estimator output for one frame, in the estimator's own convention.
struct LandmarkFrame {
    float time = 0;
    std::vector<float3> points;      // pointCount entries
    std::vector<float> confidence;   // pointCount entries, 0..1 (visibility / score)
};

// How raw coordinates turn into engine space.
struct LandmarkBasis {
    // Image tracks: rows grow downward in every estimator; Y is flipped with the image height so Y grows up.
    // World tracks: MediaPipe/RTMW3D use X right, Y down, Z away from the camera; engine space is X right, Y up,
    // Z toward the camera, so both Y and Z flip by default.
    bool flipY = true;
    bool flipZ = true;
    float scale = 1;                 // world tracks given in millimetres use 0.001
};

// Converts one raw frame to canonical joints. A canonical joint is present only when all of its source points are.
inline CaptureFrame toCaptureFrame(const LandmarkSet& set, const LandmarkFrame& raw, CaptureSpace space,
                                   int imageHeight = 0, const LandmarkBasis& basis = {}) {
    CaptureFrame f;
    f.time = raw.time;
    auto conv = [&](float3 p) {
        if (space == CaptureSpace::Image) {
            return float3{p.x, basis.flipY ? float(imageHeight) - p.y : p.y, p.z};
        }
        return float3{p.x * basis.scale, (basis.flipY ? -p.y : p.y) * basis.scale, (basis.flipZ ? -p.z : p.z) * basis.scale};
    };
    for (size_t j = 0; j < kCaptureJointCount; ++j) {
        const LandmarkSource& m = set.map[j];
        if (m.count == 0) continue;
        float3 sum{};
        float conf = 1;
        bool ok = true;
        for (uint8_t k = 0; k < m.count; ++k) {
            const size_t i = size_t(m.index[k]);
            if (i >= raw.points.size()) { ok = false; break; }
            sum += raw.points[i];
            conf = std::min(conf, i < raw.confidence.size() ? raw.confidence[i] : 1.f);
        }
        if (!ok) continue;
        f.position[j] = conv(sum * (1.f / float(m.count)));
        f.confidence[j] = std::max(0.f, conf);
    }
    return f;
}

} // namespace aiverse::animation::capture
