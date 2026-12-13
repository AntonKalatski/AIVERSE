#pragma once
// MIMIC (video mocap) — the "neural" pose estimator: a top-down keypoint network run on the device through SYNAPSE
// (engine/neural, CPU reference or GPU kernels). Needs the AIVERSE::neural target.
//
// The model is the project's own ONNX file (nothing is downloaded or shipped). Presets cover the common exports:
//   rtmpose-coco17     RTMPose (mmpose / mmdeploy), SimCC, 192x256, split ratio 2, outputs simcc_x / simcc_y
//   rtmpose-halpe26    RTMPose Halpe 26 (body + feet), same layout
//   rtmw-wholebody133  RTMW whole body (body, feet, 68-point face, 2 x 21 hands), SimCC, 288x384
//   vitpose-coco17     ViTPose / HRNet heatmaps (1, 17, 64, 48), 192x256
// Any other model works with explicit options (set, decoder, input size, mean / std, BGR).
// Person crop: the whole picture on the first frame, then the box of the previous frame's confident keypoints
// (padding 1.25), back to the whole picture when the person is lost. One person per estimator.
// The image side (crop tensor, decoding) is PoseImage.h, with GPU twins in GpuPoseImage.h.
#include "PoseEstimator.h"
#include "engine/neural/OnnxReader.h"
#include "engine/neural/NeuralSession.h"
#include <cstdlib>
#include <sstream>

namespace aiverse::animation::capture {

enum class PoseDecoder : uint8_t { SimCC, Heatmap };

struct NeuralPoseSettings {
    std::string model;                   // ONNX path
    LandmarkSet set = coco17();
    PoseDecoder decoder = PoseDecoder::SimCC;
    TensorSpec tensor{};                 // width / height 0 = take the model's input shape
    float simccRatio = 2.f;
    float padding = 1.25f;
    float minScore = 0.3f;               // keypoint confidence for tracking and "person found"
    int minTrackPoints = 6;
    bool track = true;
    neural::Backend backend = neural::Backend::Cpu;
    gfx::Device* device = nullptr;       // for Backend::Gpu / Auto
};

inline bool neuralPosePreset(std::string_view preset, NeuralPoseSettings& s) {
    if (preset == "rtmpose-coco17") { s.set = coco17(); s.decoder = PoseDecoder::SimCC; s.tensor.width = 192; s.tensor.height = 256; s.simccRatio = 2; return true; }
    if (preset == "rtmpose-halpe26") { s.set = halpe26(); s.decoder = PoseDecoder::SimCC; s.tensor.width = 192; s.tensor.height = 256; s.simccRatio = 2; return true; }
    if (preset == "rtmw-wholebody133") { s.set = wholeBody133(); s.decoder = PoseDecoder::SimCC; s.tensor.width = 288; s.tensor.height = 384; s.simccRatio = 2; return true; }
    if (preset == "vitpose-coco17") { s.set = coco17(); s.decoder = PoseDecoder::Heatmap; s.tensor.width = 192; s.tensor.height = 256; return true; }
    return false;
}

class NeuralPoseEstimator final : public PoseEstimator {
    NeuralPoseSettings s_;
    neural::NeuralSession session_;
    std::string input_, outX_, outY_;
    CropBox next_;
    int K_ = 0, outW_ = 0, outH_ = 0;

public:
    bool open(const NeuralPoseSettings& settings, std::string* error) {
        s_ = settings;
        neural::NeuralModel model;
        std::string err;
        if (!neural::loadOnnxFile(s_.model, model, err)) { if (error) *error = "pose model: " + err; return false; }
        return open(model, settings, error);
    }
    bool open(const neural::NeuralModel& model, const NeuralPoseSettings& settings, std::string* error) {
        s_ = settings;
        auto fail = [&](const std::string& e) { if (error) *error = e; return false; };
        if (model.inputs.empty()) return fail("pose model has no input");
        input_ = model.inputs[0].name;
        const neural::Shape& in = model.inputs[0].shape;
        if (in.size() != 4) return fail("pose model input must be NCHW (rank 4)");
        if (in[1] > 0 && in[1] != 3) return fail("pose model input must have 3 channels");
        if (in[3] > 0) s_.tensor.width = int(in[3]);
        if (in[2] > 0) s_.tensor.height = int(in[2]);
        if (s_.tensor.width <= 0 || s_.tensor.height <= 0) return fail("pose model input size unknown: give input_width / input_height");
        neural::SessionOptions opt;
        opt.backend = s_.backend;
        opt.device = s_.device;
        opt.inputShapes = {{input_, {1, 3, s_.tensor.height, s_.tensor.width}}};
        std::string err;
        if (!session_.create(model, opt, err)) return fail("pose model: " + err);
        const auto& outs = session_.plan().outputs;
        auto find = [&](std::string_view n) { for (const auto& o : outs) if (o.name == n) return o.name; return std::string(); };
        if (s_.decoder == PoseDecoder::SimCC) {
            outX_ = find("simcc_x"); outY_ = find("simcc_y");
            if (outX_.empty() || outY_.empty()) {
                if (outs.size() < 2) return fail("SimCC model needs two outputs (simcc_x, simcc_y)");
                outX_ = outs[0].name; outY_ = outs[1].name;
            }
            const neural::Shape* sx = session_.outputShape(outX_);
            const neural::Shape* sy = session_.outputShape(outY_);
            if (!sx || !sy || sx->size() != 3 || sy->size() != 3 || (*sx)[1] != (*sy)[1]) return fail("SimCC outputs must be (1, K, W*r) and (1, K, H*r)");
            K_ = int((*sx)[1]); outW_ = int((*sx)[2]); outH_ = int((*sy)[2]);
        } else {
            if (outs.empty()) return fail("heatmap model has no output");
            outX_ = outs[0].name;
            const neural::Shape* sh = session_.outputShape(outX_);
            if (!sh || sh->size() != 4) return fail("heatmap output must be (1, K, H, W)");
            K_ = int((*sh)[1]); outH_ = int((*sh)[2]); outW_ = int((*sh)[3]);
        }
        if (size_t(K_) < s_.set.pointCount) return fail("model gives " + std::to_string(K_) + " keypoints, set '" + s_.set.id + "' needs " + std::to_string(s_.set.pointCount));
        next_ = {};
        return true;
    }

    std::string_view name() const override { return "neural"; }
    const LandmarkSet& landmarkSet() const override { return s_.set; }
    const NeuralPoseSettings& settings() const { return s_; }
    bool onGpu() const { return session_.onGpu(); }
    void reset() override { next_ = {}; }

    bool estimate(const ImageView& img, EstimateResult& out, std::string* error) override {
        out = {};
        if (!session_.valid()) { if (error) *error = "pose estimator not open"; return false; }
        if (!img.rgba || img.width <= 0 || img.height <= 0) { if (error) *error = "empty picture"; return false; }
        const CropBox box = s_.track && next_.valid() ? next_ : fullFrameBox(img, s_.tensor);
        auto in = session_.input(input_);
        cropToTensor(img, box, s_.tensor, in.data());
        if (!session_.run()) { if (error) *error = "pose model run: " + session_.lastError(); return false; }
        std::vector<DecodedKeypoint> kp;
        if (s_.decoder == PoseDecoder::SimCC) kp = decodeSimcc(session_.output(outX_).data(), session_.output(outY_).data(), K_, outW_, outH_, s_.simccRatio);
        else kp = decodeHeatmaps(session_.output(outX_).data(), K_, outH_, outW_, s_.tensor);
        out.box = box;
        out.body.time = float(double(img.ptsUs) * 1e-6);
        int confident = 0;
        for (const auto& k : kp) {
            out.body.points.push_back({tensorToDisplayX(box, s_.tensor, k.u), tensorToDisplayY(box, s_.tensor, k.v), 0.f});
            const float c = std::clamp(k.score, 0.f, 1.f);
            out.body.confidence.push_back(c);
            if (c >= s_.minScore) ++confident;
        }
        out.person = confident >= std::min(s_.minTrackPoints, K_);
        if (s_.set.id == "wholebody133" && K_ >= 133) {
            out.face68.assign(out.body.points.begin() + 23, out.body.points.begin() + 91);
            for (int h = 0; h < 2; ++h)
                for (size_t k = 0; k < kHandPoints; ++k) {
                    const size_t i = (h ? 112 : 91) + k;
                    out.hands[size_t(h)].point[k] = out.body.points[i];
                    out.hands[size_t(h)].confidence[k] = out.body.confidence[i];
                }
            out.hasHands = true;
        }
        if (s_.track) {
            next_ = out.person ? boxFromKeypoints(out.body.points, out.body.confidence, s_.minScore, s_.minTrackPoints, s_.tensor, s_.padding) : CropBox{};
        }
        if (!out.person) { out.body.points.clear(); out.body.confidence.clear(); out.face68.clear(); out.hands = {}; out.hasHands = false; }
        return true;
    }
};

namespace neural_pose_detail {
inline bool floats3(const std::string& v, std::array<float, 3>& out) {
    std::stringstream ss(v);
    std::string item;
    for (size_t i = 0; i < 3; ++i) {
        if (!std::getline(ss, item, ',')) return false;
        out[i] = std::strtof(item.c_str(), nullptr);
    }
    return true;
}
} // namespace neural_pose_detail

// Options → settings: model, preset, set, decoder (simcc | heatmap), input_width, input_height, simcc_ratio, padding,
// min_score, track (0 / 1), bgr (0 / 1), mean / std ("r,g,b"), backend (cpu | gpu | auto; GPU needs a device given
// in code, the options path stays on the CPU).
inline bool neuralPoseSettingsFromOptions(const EstimatorOptions& o, NeuralPoseSettings& s, std::string* error) {
    auto get = [&](const char* k) -> const std::string* { auto it = o.find(k); return it == o.end() ? nullptr : &it->second; };
    if (auto v = get("preset"); v && !neuralPosePreset(*v, s)) { if (error) *error = "unknown preset '" + *v + "'"; return false; }
    if (auto v = get("model")) s.model = *v;
    if (s.model.empty()) { if (error) *error = "neural pose estimator needs a model (ONNX path)"; return false; }
    if (auto v = get("set")) {
        const LandmarkSet* set = findLandmarkSet(*v);
        if (!set) { if (error) *error = "unknown landmark set '" + *v + "'"; return false; }
        s.set = *set;
    }
    if (auto v = get("decoder")) {
        if (*v == "simcc") s.decoder = PoseDecoder::SimCC;
        else if (*v == "heatmap") s.decoder = PoseDecoder::Heatmap;
        else { if (error) *error = "decoder must be simcc or heatmap"; return false; }
    }
    if (auto v = get("input_width")) s.tensor.width = std::atoi(v->c_str());
    if (auto v = get("input_height")) s.tensor.height = std::atoi(v->c_str());
    if (auto v = get("simcc_ratio")) s.simccRatio = std::strtof(v->c_str(), nullptr);
    if (auto v = get("padding")) s.padding = std::strtof(v->c_str(), nullptr);
    if (auto v = get("min_score")) s.minScore = std::strtof(v->c_str(), nullptr);
    if (auto v = get("track")) s.track = *v != "0";
    if (auto v = get("bgr")) s.tensor.bgr = *v == "1";
    if (auto v = get("mean"); v && !neural_pose_detail::floats3(*v, s.tensor.mean)) { if (error) *error = "mean must be r,g,b"; return false; }
    if (auto v = get("std"); v && !neural_pose_detail::floats3(*v, s.tensor.stdev)) { if (error) *error = "std must be r,g,b"; return false; }
    if (auto v = get("backend")) s.backend = *v == "gpu" ? neural::Backend::Gpu : (*v == "auto" ? neural::Backend::Auto : neural::Backend::Cpu);
    if (s.simccRatio <= 0 || s.padding <= 0) { if (error) *error = "simcc_ratio and padding must be positive"; return false; }
    return true;
}

// Registers the "neural" backend (call once at startup in hosts that link AIVERSE::neural).
inline void registerNeuralPoseEstimator() {
    registerPoseEstimator("neural", "on-device keypoint network (ONNX through SYNAPSE): RTMPose / RTMW SimCC, ViTPose / HRNet heatmaps",
                          [](const EstimatorOptions& o, std::string* error) -> std::unique_ptr<PoseEstimator> {
                              NeuralPoseSettings s;
                              if (!neuralPoseSettingsFromOptions(o, s, error)) return nullptr;
                              auto e = std::make_unique<NeuralPoseEstimator>();
                              if (!e->open(s, error)) return nullptr;
                              return e;
                          });
}

} // namespace aiverse::animation::capture
