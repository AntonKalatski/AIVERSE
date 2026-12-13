// MIMIC (video mocap) — GPU twins of the capture pipeline, Vulkan / GLES 3.1 / Metal from one kernel body each.
//
//   kernel            CPU reference                                   threads
//   loess             TrackCleanup.h loessPoint / smoothJoint (offline) frame x joint
//   boneNormalize     TrackCleanup.h normalizeBoneLengths              frame
//   frameScale        Lifting.h frameScale                             frame
//   poseSolve         PoseSolver.h solveFrame (roles, limbs, FK, hips)  frame
//   fingers           FingerSolver.h solveFingers                      frame x hand
//   faceChannels      FaceCapture.h measureFace68 + channelsFromMeasures frame
//   faceSmooth        FaceCapture.h smoothFace                         frame x 4 channels
//   footLock          FootContacts.h lockFootFrame (target, ground, IK) frame x foot
//
// Check: Tolerance. Everything here is presentation data (animation poses, blendshape weights), float, never
// simulation state. Differences come from float vs the CPU's double sums (LOESS, face smoothing), the GPU math
// library (acos, sin, sqrt) and contraction. The LOESS kernel solves the fit in window-normalised time (tau / h, same
// value at tau = 0) so float keeps the precision the CPU gets from double; near-singular windows (fewer than 4 distinct
// samples) may pick the weighted-mean fallback on one side only. Stated bounds, checked by
// tests/render/video_mocap_gpu_fixture.h: positions <= 1e-4 m (world) / 2e-2 px (image), rotations <= 0.01 deg,
// hips translation <= 1e-4 m, face channels <= 1e-4, frame scale relative <= 1e-5.
// The sequential parts stay on the CPU (see docs/agents/motionweave.md, MIMIC twin table): outlier medians and gap
// runs, the live One Euro recurrence, contact hysteresis and root integration, the lifting near/far search (each frame
// depends on the previous one) and the clip calibrations (percentiles). Rig and hand bind data are packed once per
// solve on the CPU (gpuPackRig, gpuPackFingerRig).
// Large clips are dispatched in chunks of at most kMaxGpuQueryEntries threads (`first`).
#pragma once
#include "FingerSolver.h"
#include "FootContacts.h"
#include "FaceCapture.h"
#include "Lifting.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::animation::capture {

using GpuVec4 = std::array<float, 4>;
using GpuUVec4 = std::array<uint32_t, 4>;

struct alignas(16) GpuCaptureParams {
    GpuUVec4 info{};   // first thread, thread count, per-kernel count, per-kernel mode
    GpuVec4 vals{};
    GpuVec4 extra{};
};
static_assert(sizeof(GpuCaptureParams) == 48);

// ---- packing (CPU side)

// Track positions as (x, y, z, confidence), frame-major, kCaptureJointCount per frame; times per frame.
inline std::vector<GpuVec4> gpuPackTrack(const CaptureTrack& t) {
    std::vector<GpuVec4> v;
    v.reserve(t.frames.size() * kCaptureJointCount);
    for (const auto& f : t.frames)
        for (size_t j = 0; j < kCaptureJointCount; ++j) v.push_back({f.position[j].x, f.position[j].y, f.position[j].z, f.confidence[j]});
    if (v.empty()) v.push_back({});
    return v;
}
inline std::vector<float> gpuPackTimes(const CaptureTrack& t) {
    std::vector<float> v;
    for (const auto& f : t.frames) v.push_back(f.time);
    if (v.empty()) v.push_back(0.f);
    return v;
}
inline void gpuUnpackTrack(CaptureTrack& t, const std::vector<GpuVec4>& v) {
    for (size_t i = 0; i < t.frames.size(); ++i)
        for (size_t j = 0; j < kCaptureJointCount; ++j) {
            const auto& p = v[i * kCaptureJointCount + j];
            t.frames[i].position[j] = {p[0], p[1], p[2]};
        }
}
// Bone lengths and parents: (length, parent or -1, 0, 0) per canonical joint.
inline std::vector<GpuVec4> gpuPackBones(const std::array<float, kCaptureJointCount>& len) {
    std::vector<GpuVec4> v;
    for (size_t j = 0; j < kCaptureJointCount; ++j) v.push_back({len[j], float(captureJointParent(j)), 0.f, 0.f});
    return v;
}

// Rig binding for poseSolve: role bind positions and frames, limb table, hips parent, nodes in topological order.
inline constexpr uint32_t kGpuCaptureMaxNodes = 256;   // solved-bone bit mask in the kernel
struct GpuCaptureRig {
    std::vector<GpuVec4> rig;        // 36 entries, layout in gpu_capture_detail::kPoseBody
    std::vector<GpuUVec4> nodes;     // (node, parent + 1, 0, 0) in topological order
    std::vector<GpuVec4> nodeRot;    // per node: bind local rotation, bind world rotation
    uint32_t nodeCount = 0;
};
inline GpuCaptureRig gpuPackRig(const RigBinding& b) {
    using R = SolveRole;
    using J = CaptureJoint;
    GpuCaptureRig g;
    const render::Model& m = *b.model;
    g.nodeCount = uint32_t(m.nodes.size());
    g.rig.assign(36, GpuVec4{});
    for (size_t r = 0; r < size_t(R::Count); ++r) {
        const int n = b.node[r];
        const float3 p = n >= 0 ? solve_detail::positionOf(b.bindWorld[size_t(n)]) : float3{};
        g.rig[r] = {p.x, p.y, p.z, float(n)};
    }
    g.rig[22] = {b.pelvisFrame.x, b.pelvisFrame.y, b.pelvisFrame.z, b.pelvisFrame.w};
    g.rig[23] = {b.chestFrame.x, b.chestFrame.y, b.chestFrame.z, b.chestFrame.w};
    const int hips = b.at(R::Hips);
    const int hp = m.nodes[size_t(hips)].parent;
    if (hp >= 0) {
        const render::mat4& pw = b.bindWorld[size_t(hp)];
        const quat pr = b.bindWorldRot[size_t(hp)];
        const float3 pp = solve_detail::positionOf(pw);
        g.rig[24] = {pp.x, pp.y, pp.z, 1.f};
        g.rig[25] = {pr.x, pr.y, pr.z, pr.w};
        g.rig[26] = {std::max(render::length(float3{pw.at(0, 0), pw.at(1, 0), pw.at(2, 0)}), 1e-6f),
                     std::max(render::length(float3{pw.at(0, 1), pw.at(1, 1), pw.at(2, 1)}), 1e-6f),
                     std::max(render::length(float3{pw.at(0, 2), pw.at(1, 2), pw.at(2, 2)}), 1e-6f), 0.f};
    }
    const R lr[4][4] = {{R::LeftUpperArm, R::LeftLowerArm, R::LeftHand, R::Count},
                        {R::RightUpperArm, R::RightLowerArm, R::RightHand, R::Count},
                        {R::LeftUpperLeg, R::LeftLowerLeg, R::LeftFoot, R::LeftToes},
                        {R::RightUpperLeg, R::RightLowerLeg, R::RightFoot, R::RightToes}};
    const J lj[4][4] = {{J::LeftShoulder, J::LeftElbow, J::LeftWrist, J::LeftHand},
                        {J::RightShoulder, J::RightElbow, J::RightWrist, J::RightHand},
                        {J::LeftHip, J::LeftKnee, J::LeftAnkle, J::LeftToe},
                        {J::RightHip, J::RightKnee, J::RightAnkle, J::RightToe}};
    for (int l = 0; l < 4; ++l) {
        auto role = [](R r) { return r == R::Count ? -1.f : float(int(r)); };
        g.rig[size_t(28 + l)] = {role(lr[l][0]), role(lr[l][1]), role(lr[l][2]), role(lr[l][3])};
        g.rig[size_t(32 + l)] = {float(int(lj[l][0])), float(int(lj[l][1])), float(int(lj[l][2])), float(int(lj[l][3]))};
    }
    for (int n : b.order) g.nodes.push_back({uint32_t(n), uint32_t(m.nodes[size_t(n)].parent + 1), 0u, 0u});
    g.nodeRot.resize(size_t(g.nodeCount) * 2);
    for (size_t n = 0; n < m.nodes.size(); ++n) {
        const quat l = b.bind[n].r, w = b.bindWorldRot[n];
        g.nodeRot[n * 2] = {l.x, l.y, l.z, l.w};
        g.nodeRot[n * 2 + 1] = {w.x, w.y, w.z, w.w};
    }
    if (g.nodes.empty()) g.nodes.push_back({});
    if (g.nodeRot.empty()) g.nodeRot.push_back({});
    return g;
}

// poseSolve output: per frame nodeCount local rotations and one hips translation (w = 1 when set).
inline std::vector<render::Pose> gpuUnpackPoses(const RigBinding& b, const std::vector<GpuVec4>& out, size_t frames) {
    const size_t n = b.model->nodes.size(), stride = n + 1;
    const int hips = b.at(SolveRole::Hips);
    std::vector<render::Pose> poses(frames, b.bind);
    for (size_t f = 0; f < frames; ++f) {
        for (size_t k = 0; k < n; ++k) {
            const auto& q = out[f * stride + k];
            poses[f][k].r = {q[0], q[1], q[2], q[3]};
        }
        const auto& t = out[f * stride + n];
        if (t[3] > 0.5f) poses[f][size_t(hips)].t = {t[0], t[1], t[2]};
    }
    return poses;
}

// Finger bind data, 64 entries per hand (layout in gpu_capture_detail::kFingerBody).
inline std::vector<GpuVec4> gpuPackFingerRig(const render::Model& m, const FingerChains& chains, int leftHand, int rightHand) {
    using namespace solve_detail;
    std::vector<GpuVec4> v(128, GpuVec4{});
    render::Pose bind; render::bindPose(m, bind);
    std::vector<render::mat4> bindWorld; render::worldMatrices(m, bind, bindWorld);
    auto P0 = [&](int n) { return positionOf(bindWorld[size_t(n)]); };
    auto q4 = [](quat q) { return GpuVec4{q.x, q.y, q.z, q.w}; };
    for (int s = 0; s < 2; ++s) {
        const int hand = s ? rightHand : leftHand;
        const size_t rb = size_t(s) * 64;
        if (hand < 0 || size_t(hand) >= m.nodes.size() || !chains.any(s)) continue;
        const auto& F = chains.node[size_t(s)];
        if (F[1][0] < 0 || F[2][0] < 0 || F[4][0] < 0) continue;
        auto bindFrame = frameOf(P0(F[2][0]) - P0(hand), P0(F[1][0]) - P0(F[4][0]));
        if (!bindFrame) continue;
        v[rb] = q4(*bindFrame);
        v[rb + 1] = q4(render::rotationOf(bindWorld[size_t(hand)]));
        v[rb + 2] = {float(hand), 1.f, 0.f, 0.f};
        for (int f = 0; f < 5; ++f) {
            const auto& chain = F[size_t(f)];
            for (int k = 0; k < 3; ++k) {
                const int node = chain[size_t(k)];
                if (node < 0) break;
                const int parent = m.nodes[size_t(node)].parent;
                const int next = k < 2 ? chain[size_t(k + 1)] : -1;
                const float3 bindDir = next >= 0 ? P0(next) - P0(node) : (k > 0 ? P0(node) - P0(chain[size_t(k - 1)]) : P0(node) - P0(hand));
                const size_t e = rb + 3 + size_t(f * 3 + k) * 4;
                v[e] = {float(node), float(parent), 1.f, 0.f};
                v[e + 1] = {bindDir.x, bindDir.y, bindDir.z, 0.f};
                v[e + 2] = q4(render::rotationOf(bindWorld[size_t(node)]));
                v[e + 3] = parent >= 0 ? q4(render::rotationOf(bindWorld[size_t(parent)])) : GpuVec4{0, 0, 0, 1};
            }
        }
    }
    return v;
}

// Hands per frame: 2 x 21 points (x, y, z, confidence); absent hands have confidence 0.
inline void gpuPackHands(std::vector<GpuVec4>& v, const std::array<const HandPose*, 2>& hands) {
    for (int s = 0; s < 2; ++s)
        for (size_t k = 0; k < kHandPoints; ++k) {
            const HandPose* h = hands[size_t(s)];
            v.push_back(h ? GpuVec4{h->point[k].x, h->point[k].y, h->point[k].z, h->confidence[k]} : GpuVec4{});
        }
}

// Face: 68 points per frame (x, y, z, 1 when the frame has a face); output 14 vec4 per frame: 52 channels and
// (confidence, 0, 0, 0).
inline constexpr size_t kGpuFaceStride = 14;
inline std::vector<GpuVec4> gpuPackFace68(const std::vector<std::vector<render::float3>>& frames) {
    std::vector<GpuVec4> v;
    v.reserve(frames.size() * 68);
    for (const auto& p : frames) {
        const bool ok = p.size() >= 68;
        for (size_t k = 0; k < 68; ++k) v.push_back(ok ? GpuVec4{p[k].x, p[k].y, p[k].z, 1.f} : GpuVec4{});
    }
    if (v.empty()) v.push_back({});
    return v;
}
inline std::vector<GpuVec4> gpuPackFaceTrack(const FaceTrack& t) {
    std::vector<GpuVec4> v(std::max<size_t>(1, t.frames.size() * kGpuFaceStride), GpuVec4{});
    for (size_t i = 0; i < t.frames.size(); ++i) {
        for (size_t c = 0; c < kFaceChannelCount; ++c) v[i * kGpuFaceStride + c / 4][c % 4] = t.frames[i].value[c];
        v[i * kGpuFaceStride + 13][0] = t.frames[i].confidence;
    }
    return v;
}
inline void gpuUnpackFaceTrack(FaceTrack& t, const std::vector<GpuVec4>& v) {
    for (size_t i = 0; i < t.frames.size(); ++i) {
        for (size_t c = 0; c < kFaceChannelCount; ++c) t.frames[i].value[c] = v[i * kGpuFaceStride + c / 4][c % 4];
        t.frames[i].confidence = v[i * kGpuFaceStride + 13][0];
    }
}

// Foot lock targets: per frame two (x, y, z, weight), from footLockTargets.
inline std::vector<GpuVec4> gpuPackFootTargets(const CaptureTrack& t, const FootContacts& c, const ContactSettings& cs) {
    std::vector<GpuVec4> v(std::max<size_t>(1, t.frames.size() * 2), GpuVec4{});
    std::vector<float3> target;
    std::vector<float> w;
    for (int s = 0; s < 2; ++s) {
        footLockTargets(t, c, s, cs, target, w);
        for (size_t k = 0; k < t.frames.size(); ++k) v[k * 2 + size_t(s)] = {target[k].x, target[k].y, target[k].z, w[k]};
    }
    return v;
}

// ---- kernels

namespace gpu_capture_detail {

inline std::string defines() {
    std::string s;
    for (size_t j = 0; j < kCaptureJointCount; ++j) {
        std::string n = kCaptureJointNames[j];
        n[0] = char(std::toupper(static_cast<unsigned char>(n[0])));
        s += "#define J_" + n + " " + std::to_string(j) + "u\n";
    }
    s += "#define NJ " + std::to_string(kCaptureJointCount) + "u\n";
    for (size_t r = 0; r < size_t(SolveRole::Count); ++r) s += std::string("#define R_") + kSolveRoleNames[r] + " " + std::to_string(r) + "\n";
    for (size_t c = 0; c < kFaceChannelCount; ++c) s += std::string("#define FC_") + kFaceChannelNames[c] + " " + std::to_string(c) + "\n";
    return s;
}

// Quaternion (x, y, z, w) helpers mirroring render::quat, normalize, slerp and solve_detail frames.
inline constexpr char kMath[] = R"S(
vec4 qmul(vec4 a,vec4 b){
    return vec4(a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
                a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z);
}
vec4 qconj(vec4 q){return vec4(-q.x,-q.y,-q.z,q.w);}
vec3 qrot(vec4 q,vec3 v){vec3 u=q.xyz;vec3 t=cross(u,v)*2.0;return v+t*q.w+cross(u,t);}
vec4 qnorm(vec4 q){float l=sqrt(dot(q,q));return l>1e-8?q*(1.0/l):vec4(0.0,0.0,0.0,1.0);}
vec3 cnorm(vec3 a){float l=length(a);return l>1e-8?a*(1.0/l):vec3(0.0,1.0,0.0);}
vec4 qaxis(vec3 axis,float a){vec3 n=cnorm(axis);float s=sin(a*0.5);return vec4(n*s,cos(a*0.5));}
vec4 qslerp(vec4 a,vec4 b,float t){
    float d=dot(a,b);
    if(d<0.0){b=-b;d=-d;}
    if(d>0.9995)return qnorm(a+(b-a)*t);
    float th=acos(d);float s=sin(th);
    float wa=sin((1.0-t)*th)/s;float wb=sin(t*th)/s;
    return a*wa+b*wb;
}
vec4 quatFromBasis(vec3 x,vec3 y,vec3 z){
    float m00=x.x;float m11=y.y;float m22=z.z;float tr=m00+m11+m22;
    vec4 q;
    if(tr>0.0){float s=sqrt(tr+1.0)*2.0;q=vec4((y.z-z.y)/s,(z.x-x.z)/s,(x.y-y.x)/s,0.25*s);}
    else if(m00>m11&&m00>m22){float s=sqrt(1.0+m00-m11-m22)*2.0;q=vec4(0.25*s,(y.x+x.y)/s,(z.x+x.z)/s,(y.z-z.y)/s);}
    else if(m11>m22){float s=sqrt(1.0+m11-m00-m22)*2.0;q=vec4((y.x+x.y)/s,0.25*s,(z.y+y.z)/s,(z.x-x.z)/s);}
    else{float s=sqrt(1.0+m22-m00-m11)*2.0;q=vec4((z.x+x.z)/s,(z.y+y.z)/s,0.25*s,(x.y-y.x)/s);}
    return qnorm(q);
}
bool frameOf(vec3 a,vec3 b,OUT(vec4) q){
    float la=length(a);
    if(la<1e-6)return false;
    a=a*(1.0/la);
    b=b-a*dot(a,b);
    float lb=length(b);
    if(lb<1e-6)return false;
    b=b*(1.0/lb);
    q=quatFromBasis(a,b,cross(a,b));
    return true;
}
bool bodyFrame(vec3 left,vec3 up,OUT(vec4) q){
    float ll=length(left);
    if(ll<1e-6)return false;
    left=left*(1.0/ll);
    up=up-left*dot(left,up);
    float lu=length(up);
    if(lu<1e-6)return false;
    up=up*(1.0/lu);
    q=quatFromBasis(left,up,cross(left,up));
    return true;
}
float det3(vec3 r0,vec3 r1,vec3 r2){
    return r0.x*(r1.y*r2.z-r1.z*r2.y)-r0.y*(r1.x*r2.z-r1.z*r2.x)+r0.z*(r1.x*r2.y-r1.y*r2.x);
}
)S";

// LOESS: thread = frame * NJ + joint. Fit in s = tau / h (value at s = 0 equals the CPU's c0).
inline constexpr char kLoessBody[] = R"S(
    if(i>=p.info.y)return;
    uint t=p.info.x+i;
    uint n=p.info.z;
    uint fi=t/NJ;
    if(fi>=n)return;
    vec4 me=pos[t];
    float h=p.vals.x;float mc=p.vals.y;
    if(me.w<mc){outp[t]=me;return;}
    uint j=t-fi*NJ;
    float ti=times[fi];
    uint lo=fi;uint hi=fi;
    while(lo>0u&&ti-times[lo-1u]<=h)--lo;
    while(hi+1u<n&&times[hi+1u]-ti<=h)++hi;
    float s0=0.0;float s1=0.0;float s2=0.0;float s3=0.0;float s4=0.0;
    vec3 b0=vec3(0.0);vec3 b1=vec3(0.0);vec3 b2=vec3(0.0);
    int used=0;
    for(uint k=lo;k<=hi;++k){
        vec4 q=pos[k*NJ+j];
        if(q.w<mc)continue;
        float tau=times[k]-ti;
        float u=min(1.0,abs(tau)/h*(1.0/1.0001));
        float tri=1.0-u*u*u;
        float w=tri*tri*tri*q.w;
        if(w<=0.0)continue;
        float s=tau/h;
        float ws=w*s;float wss=ws*s;
        s0+=w;s1+=ws;s2+=wss;s3+=wss*s;s4+=wss*s*s;
        b0+=q.xyz*w;b1+=q.xyz*ws;b2+=q.xyz*wss;
        ++used;
    }
    if(used==0||s0<=0.0){outp[t]=me;return;}
    if(used>=4){
        vec3 r0=vec3(s0,s1,s2);vec3 r1=vec3(s1,s2,s3);vec3 r2=vec3(s2,s3,s4);
        float d=det3(r0,r1,r2);
        float prod=s0*s2*s4;
        float hm6=1.0/(h*h*h*h*h*h);
        float thr=max(1e-12*max(hm6,prod),1e-5*prod);
        if(abs(d)>thr){
            float vx=det3(vec3(b0.x,s1,s2),vec3(b1.x,s2,s3),vec3(b2.x,s3,s4));
            float vy=det3(vec3(b0.y,s1,s2),vec3(b1.y,s2,s3),vec3(b2.y,s3,s4));
            float vz=det3(vec3(b0.z,s1,s2),vec3(b1.z,s2,s3),vec3(b2.z,s3,s4));
            outp[t]=vec4(vx/d,vy/d,vz/d,me.w);
            return;
        }
    }
    outp[t]=vec4(b0/s0,me.w);
)S";

// Bone-length normalisation: thread = frame; parents come before children.
inline constexpr char kBoneBody[] = R"S(
    if(i>=p.info.y)return;
    uint f=p.info.x+i;
    if(f>=p.info.z)return;
    float mc=p.vals.y;
    uint fb=f*NJ;
    for(uint j=0u;j<NJ;++j)outp[fb+j]=pos[fb+j];
    for(uint j=0u;j<NJ;++j){
        vec4 bi=bones[j];
        int par=int(bi.y);
        if(par<0||bi.x<=0.0)continue;
        vec4 a=pos[fb+j];vec4 b=pos[fb+uint(par)];
        if(a.w<mc||b.w<mc)continue;
        vec3 d=a.xyz-b.xyz;
        float l=length(d);
        if(l<1e-6)continue;
        outp[fb+j]=vec4(outp[fb+uint(par)].xyz+d*(bi.x/l),a.w);
    }
)S";

// Lifting frame scale (pixels per metre): thread = frame.
inline constexpr char kScaleBody[] = R"S(
    if(i>=p.info.y)return;
    uint f=p.info.x+i;
    if(f>=p.info.z)return;
    float mc=p.vals.y;float slack=p.vals.z;
    uint fb=f*NJ;
    uint js[7];
    js[0]=J_LeftKnee;js[1]=J_RightKnee;js[2]=J_LeftAnkle;js[3]=J_RightAnkle;js[4]=J_LeftElbow;js[5]=J_RightElbow;js[6]=J_Neck;
    float r[7];
    for(int k=0;k<7;++k){
        uint j=js[k];
        vec4 bi=bones[j];
        int par=int(bi.y);
        r[k]=0.0;
        if(par<0)continue;
        vec4 a=pos[fb+j];vec4 b=pos[fb+uint(par)];
        if(a.w<mc||b.w<mc||bi.x<=0.0)continue;
        vec3 d=a.xyz-b.xyz;
        r[k]=sqrt(d.x*d.x+d.y*d.y)/bi.x;
    }
    float limbs=0.0;
    for(int k=0;k<6;++k)limbs=max(limbs,r[k]);
    float torso=r[6];
    outp[f]=torso<=0.0?limbs:max(torso,limbs/slack);
)S";

// Pose solve: thread = frame. rig layout: [0..21] role bind position + node (w, -1 absent); [22] pelvis frame;
// [23] chest frame; [24] hips parent world position (w = has parent); [25] its rotation; [26] its scale;
// [28..31] limb roles (up, lo, end, tip); [32..35] limb joints (a, b, c, d). world: scratch world rotations per
// frame and node; outp: nodeCount local rotations + hips translation per frame.
inline constexpr char kPoseBody[] = R"S(
#define OKJ(jj) (frames[fb+(jj)].w>=mc)
#define PJ(jj) frames[fb+(jj)].xyz
#define SETDELTA(rr,dq) { int nd_=int(rig[(rr)].w); if(nd_>=0){ world[wb+uint(nd_)]=qnorm(qmul((dq),nodeRot[uint(nd_)*2u+1u])); mask[uint(nd_)>>5u]|=1u<<(uint(nd_)&31u);} }
#define ALIGNQ(rr,dc,db,n1,n2) { vec4 fc_=vec4(0.0,0.0,0.0,1.0); vec4 fb_=vec4(0.0,0.0,0.0,1.0); bool a_=frameOf((dc),(n1),fc_); bool b_=frameOf((db),(n2),fb_); if(a_&&b_) SETDELTA((rr),qmul(fc_,qconj(fb_))); }
    if(i>=p.info.y)return;
    uint f=p.info.x+i;
    uint N=p.info.z;
    uint fb=f*NJ;uint wb=f*N;uint ob=f*(N+1u);
    float mc=p.vals.y;float scale=p.vals.x;
    uint mask[8];
    for(int k=0;k<8;++k)mask[k]=0u;
    vec4 idq=vec4(0.0,0.0,0.0,1.0);
    vec4 pelvisD=idq;vec4 chestD=idq;vec4 headD=idq;
    bool hasP=false;bool hasC=false;bool hasH=false;
    vec4 fr=idq;
    if(OKJ(J_LeftHip)&&OKJ(J_RightHip)&&OKJ(J_Neck)&&OKJ(J_Pelvis))
        if(bodyFrame(PJ(J_LeftHip)-PJ(J_RightHip),PJ(J_Neck)-PJ(J_Pelvis),fr)){pelvisD=qmul(fr,qconj(rig[22]));hasP=true;}
    if(OKJ(J_LeftShoulder)&&OKJ(J_RightShoulder)&&OKJ(J_Neck)&&OKJ(J_Pelvis))
        if(bodyFrame(PJ(J_LeftShoulder)-PJ(J_RightShoulder),PJ(J_Neck)-PJ(J_Pelvis),fr)){chestD=qmul(fr,qconj(rig[23]));hasC=true;}
    if(OKJ(J_LeftEar)&&OKJ(J_RightEar)&&OKJ(J_Nose)&&OKJ(J_Head)){
        vec3 left=PJ(J_LeftEar)-PJ(J_RightEar);vec3 fwd=PJ(J_Nose)-PJ(J_Head);
        if(bodyFrame(left,cross(fwd,left),fr)){headD=qmul(fr,qconj(rig[23]));hasH=true;}
    }
    if(!hasC){chestD=pelvisD;hasC=hasP;}
    if(!hasH){headD=chestD;hasH=hasC;}
    if(hasP){
        SETDELTA(R_Hips,pelvisD);
        SETDELTA(R_Spine,qslerp(pelvisD,chestD,0.5));
        bool hasUpper=rig[R_UpperChest].w>=0.0;
        SETDELTA(R_Chest,hasUpper?qslerp(pelvisD,chestD,0.8):chestD);
        SETDELTA(R_UpperChest,chestD);
        SETDELTA(R_Neck,qslerp(chestD,headD,0.5));
        SETDELTA(R_Head,headD);
    }
    for(int L=0;L<4;++L){
        vec4 lr=rig[28+L];vec4 lj=rig[32+L];
        int rUp=int(lr.x);int rLo=int(lr.y);int rEnd=int(lr.z);int rTip=int(lr.w);
        uint ja=uint(lj.x);uint jb=uint(lj.y);uint jc=uint(lj.z);uint jd=uint(lj.w);
        bool arm=L<2;
        if(rig[rUp].w<0.0||rig[rLo].w<0.0||rig[rEnd].w<0.0)continue;
        if(!OKJ(ja)||!OKJ(jb)||!OKJ(jc))continue;
        vec4 bindBody=arm?rig[23]:rig[22];
        vec4 delta=arm?chestD:pelvisD;
        float sgn=arm?1.0:-1.0;
        vec3 fwdB=qrot(bindBody,vec3(0.0,0.0,1.0))*sgn;
        vec3 fwdC=qrot(qmul(delta,bindBody),vec3(0.0,0.0,1.0))*sgn;
        vec3 dUb=rig[rLo].xyz-rig[rUp].xyz;vec3 dLb=rig[rEnd].xyz-rig[rLo].xyz;
        vec3 dU=PJ(jb)-PJ(ja);vec3 dL=PJ(jc)-PJ(jb);
        vec3 nB=cross(dUb,dLb);
        float bendB=length(nB)/max(1e-6,length(dUb)*length(dLb));
        if(bendB<=0.25)nB=cross(dUb,fwdB);
        nB=cnorm(nB);
        vec3 conv=cross(dU,fwdC);
        float wConv=clamp((length(conv)/max(1e-6,length(dU))-0.2)/0.3,0.0,1.0);
        vec3 nFb=cnorm(cnorm(conv)*wConv+qrot(delta,nB)*(1.0-wConv));
        vec3 nCap=cross(dU,dL);
        float bend=length(nCap)/max(1e-6,length(dU)*length(dL));
        float wPlane=clamp((bend-0.05)/0.2,0.0,1.0);
        vec3 nn=cnorm(nFb*(1.0-wPlane)+cnorm(nCap)*wPlane);
        ALIGNQ(rUp,dU,dUb,nn,nB);
        ALIGNQ(rLo,dL,dLb,nn,nB);
        bool hasTip=OKJ(jd)&&(arm||OKJ(jc));
        if(hasTip){
            vec3 dTb=vec3(0.0);
            if(arm)dTb=dLb;
            else if(rTip>=0&&rig[rTip].w>=0.0)dTb=rig[rTip].xyz-rig[rEnd].xyz;
            if(length(dTb)>1e-6)ALIGNQ(rEnd,PJ(jd)-PJ(jc),dTb,nn,nB);
        }
    }
    for(uint k=0u;k<N;++k){
        uvec4 nd=nodes[k];
        uint node=nd.x;
        vec4 parentWorld=nd.y>0u?world[wb+nd.y-1u]:idq;
        vec4 loc=nodeRot[node*2u];
        if((mask[node>>5u]&(1u<<(node&31u)))!=0u){
            loc=qnorm(qmul(qconj(parentWorld),world[wb+node]));
        }else{
            world[wb+node]=qnorm(qmul(parentWorld,loc));
        }
        outp[ob+node]=loc;
    }
    vec4 ht=vec4(0.0);
    if(p.info.w!=2u&&OKJ(J_Pelvis)){
        vec3 d=(PJ(J_Pelvis)-p.extra.xyz)*scale;
        if(p.info.w==1u){d.x=0.0;d.z=0.0;}
        vec3 tw=rig[R_Hips].xyz+d;
        if(rig[24].w<0.5){ht=vec4(tw,1.0);}
        else{vec3 lc=qrot(qconj(rig[25]),tw-rig[24].xyz);ht=vec4(lc.x/rig[26].x,lc.y/rig[26].y,lc.z/rig[26].z,1.0);}
    }
    outp[ob+N]=ht;
)S";

// Fingers: thread = frame * 2 + hand. fr per hand (64 entries): [0] bind hand frame; [1] hand bind world rotation;
// [2] (hand node, valid); [3 + (finger * 3 + bone) * 4]: (node, parent, valid), bind direction, bone bind world
// rotation, parent bind world rotation. world / outp as written by poseSolve.
inline constexpr char kFingerBody[] = R"S(
    if(i>=p.info.y)return;
    uint t=p.info.x+i;
    uint f=t/2u;uint s=t-f*2u;
    uint N=p.info.z;
    float mc=p.vals.y;
    uint hb=t*21u;uint rb=s*64u;uint wb=f*N;uint ob=f*(N+1u);
    if(fr[rb+2u].y<0.5)return;
    for(uint k=0u;k<21u;++k)if(hands[hb+k].w<mc)return;
    vec4 capF=vec4(0.0,0.0,0.0,1.0);
    if(!frameOf(hands[hb+9u].xyz-hands[hb].xyz,hands[hb+5u].xyz-hands[hb+17u].xyz,capF))return;
    vec4 idq=vec4(0.0,0.0,0.0,1.0);
    uint hand=uint(fr[rb+2u].x);
    vec4 capToRig=qmul(qmul(qmul(world[wb+hand],qconj(fr[rb+1u])),fr[rb]),qconj(capF));
    for(uint fi=0u;fi<5u;++fi){
        uint base=fi==0u?1u:1u+4u*fi;
        for(uint k=0u;k<3u;++k){
            uint e=rb+3u+(fi*3u+k)*4u;
            vec4 ent=fr[e];
            if(ent.z<0.5)break;
            uint node=uint(ent.x);int parent=int(ent.y);
            vec3 bindDir=fr[e+1u].xyz;vec4 boneBW=fr[e+2u];vec4 parentBW=fr[e+3u];
            vec3 capDir=qrot(capToRig,hands[hb+base+k+1u].xyz-hands[hb+base+k].xyz);
            vec4 parentWorld=parent>=0?world[wb+uint(parent)]:idq;
            vec4 fk=qmul(qmul(parentWorld,qconj(parentBW)),boneBW);
            vec3 dirNow=qrot(qmul(fk,qconj(boneBW)),bindDir);
            vec3 a=cnorm(dirNow);vec3 b=cnorm(capDir);
            float d=dot(a,b);
            vec4 swing=idq;
            if(d<0.99999){
                vec3 cr=cross(a,b);
                if(length(cr)<1e-6)swing=qaxis(abs(a.x)<0.9?cross(a,vec3(1.0,0.0,0.0)):cross(a,vec3(0.0,1.0,0.0)),3.14159265);
                else swing=qnorm(vec4(cr,1.0+d));
            }
            vec4 target=qnorm(qmul(swing,fk));
            outp[ob+node]=qnorm(qmul(qconj(parentWorld),target));
            world[wb+node]=target;
        }
    }
)S";

// Face channels from 68 landmarks: thread = frame. vals = neutral (earOpen, lipGap, mouthWidth, browLeft),
// extra.x = browRight.
inline constexpr char kFaceBody[] = R"S(
#define FP(k) pts[pb+(k)].xyz
    if(i>=p.info.y)return;
    uint f=p.info.x+i;
    if(f>=p.info.z)return;
    uint pb=f*68u;uint ob=f*14u;
    float v[52];
    for(int c=0;c<52;++c)v[c]=0.0;
    bool ok=pts[pb].w>0.5;
    float earL=0.0;float earR=0.0;float lipGap=0.0;float mouthW=0.0;float browL=0.0;float browR=0.0;
    if(ok){
        vec3 eyeR=vec3(0.0);vec3 eyeL=vec3(0.0);
        for(uint k=0u;k<6u;++k){eyeR+=FP(36u+k);eyeL+=FP(42u+k);}
        eyeR=eyeR*(1.0/6.0);eyeL=eyeL*(1.0/6.0);
        float iod=sqrt((eyeL.x-eyeR.x)*(eyeL.x-eyeR.x)+(eyeL.y-eyeR.y)*(eyeL.y-eyeR.y));
        if(iod<1e-6)ok=false;
        else{
            for(int e=0;e<2;++e){
                uint a=e==0?36u:42u;
                vec2 w=(FP(a)-FP(a+3u)).xy;vec2 p15=(FP(a+1u)-FP(a+5u)).xy;vec2 p24=(FP(a+2u)-FP(a+4u)).xy;
                float wl=sqrt(w.x*w.x+w.y*w.y);
                float ear=wl>1e-6?(sqrt(p15.x*p15.x+p15.y*p15.y)+sqrt(p24.x*p24.x+p24.y*p24.y))/(2.0*wl):0.0;
                if(e==0)earR=ear;else earL=ear;
            }
            vec2 g1=(FP(61u)-FP(67u)).xy;vec2 g2=(FP(62u)-FP(66u)).xy;vec2 g3=(FP(63u)-FP(65u)).xy;
            lipGap=(sqrt(g1.x*g1.x+g1.y*g1.y)+sqrt(g2.x*g2.x+g2.y*g2.y)+sqrt(g3.x*g3.x+g3.y*g3.y))/(3.0*iod);
            vec2 mw=(FP(48u)-FP(54u)).xy;mouthW=sqrt(mw.x*mw.x+mw.y*mw.y)/iod;
            vec2 br=(FP(21u)-FP(39u)).xy;browR=sqrt(br.x*br.x+br.y*br.y)/iod;
            vec2 bl=(FP(22u)-FP(42u)).xy;browL=sqrt(bl.x*bl.x+bl.y*bl.y)/iod;
        }
    }
    if(ok){
        float earOpen=p.vals.x;float nLip=p.vals.y;float nMouth=p.vals.z;float nBrowL=p.vals.w;float nBrowR=p.extra.x;
        v[FC_eyeBlinkLeft]=clamp((earOpen-earL)/max(1e-4,earOpen*0.75),0.0,1.0);
        v[FC_eyeBlinkRight]=clamp((earOpen-earR)/max(1e-4,earOpen*0.75),0.0,1.0);
        v[FC_eyeWideLeft]=clamp((earL/max(1e-4,earOpen)-1.0)/0.3,0.0,1.0);
        v[FC_eyeWideRight]=clamp((earR/max(1e-4,earOpen)-1.0)/0.3,0.0,1.0);
        v[FC_jawOpen]=clamp((lipGap-nLip)/0.5,0.0,1.0);
        float w=mouthW/max(1e-4,nMouth);
        v[FC_mouthSmileLeft]=clamp((w-1.0)/0.25,0.0,1.0);
        v[FC_mouthSmileRight]=clamp((w-1.0)/0.25,0.0,1.0);
        v[FC_mouthPucker]=clamp((1.0-w)/0.2,0.0,1.0);
        float bl=browL/max(1e-4,nBrowL);float br=browR/max(1e-4,nBrowR);
        v[FC_browInnerUp]=clamp((0.5*(bl+br)-1.0)/0.25,0.0,1.0);
        v[FC_browDownLeft]=clamp((1.0-bl)/0.2,0.0,1.0);
        v[FC_browDownRight]=clamp((1.0-br)/0.2,0.0,1.0);
    }
    for(uint g=0u;g<13u;++g)outp[ob+g]=vec4(v[g*4u],v[g*4u+1u],v[g*4u+2u],v[g*4u+3u]);
    outp[ob+13u]=vec4(ok?1.0:0.0,0.0,0.0,0.0);
)S";

// Face smoothing: thread = frame * 13 + channel group; group 0 also writes the confidence. vals.x = half window.
inline constexpr char kFaceSmoothBody[] = R"S(
    if(i>=p.info.y)return;
    uint t=p.info.x+i;
    uint n=p.info.z;
    uint fi=t/13u;uint g=t-fi*13u;
    if(fi>=n)return;
    float hw=p.vals.x;
    float ti=times[fi];
    vec4 sum=vec4(0.0);float wsum=0.0;
    for(uint k=fi;k<=fi;--k){
        if(ti-times[k]>hw)break;
        float w=(1.0-(ti-times[k])/(hw*1.0001))*face[k*14u+13u].x;
        if(w>0.0){sum+=face[k*14u+g]*w;wsum+=w;}
        if(k==0u)break;
    }
    for(uint k=fi+1u;k<n&&times[k]-ti<=hw;++k){
        float w=(1.0-(times[k]-ti)/(hw*1.0001))*face[k*14u+13u].x;
        if(w>0.0){sum+=face[k*14u+g]*w;wsum+=w;}
    }
    vec4 conf=face[fi*14u+13u];
    if(wsum>0.0){
        outp[fi*14u+g]=sum*(1.0/wsum);
        conf.x=max(conf.x,0.5);
    }else{
        outp[fi*14u+g]=face[fi*14u+g];
    }
    if(g==0u)outp[fi*14u+13u]=conf;
)S";

// Foot lock: thread = frame * 2 + foot, in place on pos (each foot writes only its own joints).
// vals = (unused, minConfidence, ankleHeight).
inline constexpr char kFootBody[] = R"S(
    if(i>=p.info.y)return;
    uint t=p.info.x+i;
    uint f=t/2u;uint s=t-f*2u;
    if(f>=p.info.z)return;
    float mc=p.vals.y;float ankleH=p.vals.z;
    uint fb=f*NJ;
    uint jh=s==0u?J_LeftHip:J_RightHip;uint jk=s==0u?J_LeftKnee:J_RightKnee;uint ja=s==0u?J_LeftAnkle:J_RightAnkle;
    uint jl=s==0u?J_LeftHeel:J_RightHeel;uint jt=s==0u?J_LeftToe:J_RightToe;
    vec4 hip=pos[fb+jh];vec4 knee4=pos[fb+jk];vec4 ank=pos[fb+ja];vec4 heel=pos[fb+jl];vec4 toe=pos[fb+jt];
    if(hip.w<mc||knee4.w<mc||ank.w<mc)return;
    vec3 a0=ank.xyz;
    vec3 goal=a0;
    vec4 tg=targets[t];
    if(tg.w>0.0)goal=a0+(tg.xyz-a0)*tg.w;
    bool hasLow=false;float low=0.0;
    if(heel.w>=mc){low=heel.y;hasLow=true;}
    if(toe.w>=mc){low=hasLow?min(low,toe.y):toe.y;hasLow=true;}
    if(!hasLow){low=a0.y-ankleH;hasLow=true;}
    float lowAfter=low+(goal.y-a0.y);
    if(lowAfter<0.0)goal.y-=lowAfter;
    if(length(goal-a0)<1e-7)return;
    vec3 hp=hip.xyz;vec3 kn=knee4.xyz;vec3 an=a0;
    float l1=length(kn-hp);float l2=length(an-kn);
    vec3 toT=goal-hp;
    float d=length(toT);
    if(d<1e-6||l1<1e-6||l2<1e-6)return;
    float maxD=(l1+l2)*0.9999;float minD=abs(l1-l2)*1.0001;
    d=clamp(d,minD,maxD);
    vec3 dir=cnorm(toT);
    vec3 pole=(kn-hp)-dir*dot(kn-hp,dir);
    if(length(pole)<1e-6)pole=cross(dir,vec3(1.0,0.0,0.0));
    pole=cnorm(pole);
    float aa=(l1*l1-l2*l2+d*d)/(2.0*d);
    float hgt=sqrt(max(0.0,l1*l1-aa*aa));
    kn=hp+dir*aa+pole*hgt;
    an=hp+dir*d;
    vec3 shift=an-a0;
    pos[fb+jk]=vec4(kn,knee4.w);
    pos[fb+ja]=vec4(an,ank.w);
    if(heel.w>=mc)pos[fb+jl]=vec4(heel.xyz+shift,heel.w);
    if(toe.w>=mc)pos[fb+jt]=vec4(toe.xyz+shift,toe.w);
)S";

enum Kernel : size_t { Loess, Bone, Scale, Pose, Finger, Face, FaceSmooth, Foot, KernelCount };

inline std::string source(Kernel k, bool metal) {
    using B = spatial::GpuKernelBinding;
    const std::string decl = defines() + kMath;
    const char* params = "uvec4 info; vec4 vals; vec4 extra;";
    switch (k) {
    case Loess: return spatial::gpuKernelSource(metal, {B{"vec4", "pos"}, B{"float", "times"}, B{"vec4", "outp", false}}, params, decl, kLoessBody);
    case Bone: return spatial::gpuKernelSource(metal, {B{"vec4", "pos"}, B{"vec4", "bones"}, B{"vec4", "outp", false}}, params, decl, kBoneBody);
    case Scale: return spatial::gpuKernelSource(metal, {B{"vec4", "pos"}, B{"vec4", "bones"}, B{"float", "outp", false}}, params, decl, kScaleBody);
    case Pose:
        return spatial::gpuKernelSource(metal, {B{"vec4", "frames"}, B{"vec4", "rig"}, B{"uvec4", "nodes"}, B{"vec4", "nodeRot"},
                                                B{"vec4", "world", false}, B{"vec4", "outp", false}}, params, decl, kPoseBody);
    case Finger:
        return spatial::gpuKernelSource(metal, {B{"vec4", "hands"}, B{"vec4", "fr"}, B{"vec4", "world", false}, B{"vec4", "outp", false}}, params, decl, kFingerBody);
    case Face: return spatial::gpuKernelSource(metal, {B{"vec4", "pts"}, B{"vec4", "outp", false}}, params, decl, kFaceBody);
    case FaceSmooth: return spatial::gpuKernelSource(metal, {B{"vec4", "face"}, B{"float", "times"}, B{"vec4", "outp", false}}, params, decl, kFaceSmoothBody);
    case Foot: return spatial::gpuKernelSource(metal, {B{"vec4", "pos", false}, B{"vec4", "targets"}}, params, decl, kFootBody);
    default: return {};
    }
}
inline constexpr uint32_t kBufferCount[KernelCount] = {3, 3, 3, 6, 4, 2, 3, 2};

} // namespace gpu_capture_detail

// The compiled kernels. Every call records its dispatches into the current frame (true = encoding accepted, not GPU
// completion; false = use the CPU path). Buffer sizes follow the pack helpers above.
class GpuCapture {
    spatial::GpuKernelSet set_;

    bool run(gfx::Device& d, gpu_capture_detail::Kernel k, std::initializer_list<gfx::BufferHandle> buffers, uint32_t threads,
             GpuCaptureParams p) {
        if (!set_.ready(d) || !d.frameSerial() || !spatial::gpuBuffersDistinct(buffers)) return false;
        for (uint32_t first = 0; first < threads; first += spatial::kMaxGpuQueryEntries) {
            const uint32_t count = std::min(spatial::kMaxGpuQueryEntries, threads - first);
            p.info[0] = first; p.info[1] = count;
            if (!set_.encode(d, size_t(k), buffers, &p, sizeof(p), count)) return false;
        }
        return true;
    }

public:
    static constexpr uint32_t kMaxBuffers = 6;
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, kMaxBuffers); }
    bool initialize(gfx::Device& d) {
        using namespace gpu_capture_detail;
        if (!supported(d)) return false;
        std::vector<spatial::GpuKernelSet::Source> src;
        for (size_t k = 0; k < KernelCount; ++k) src.push_back({source(Kernel(k), true), source(Kernel(k), false), kBufferCount[k]});
        return set_.initialize(d, src, "MIMIC capture twins");
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }

    // LOESS smoothing of present points (pos, times from gpuPackTrack / gpuPackTimes) into out (same size).
    bool loess(gfx::Device& d, gfx::BufferHandle pos, gfx::BufferHandle times, gfx::BufferHandle out, uint32_t frames,
               float halfWindowSeconds, float minConfidence) {
        if (!frames || halfWindowSeconds <= 0) return false;
        GpuCaptureParams p; p.info[2] = frames; p.vals = {halfWindowSeconds, minConfidence, 0, 0};
        return run(d, gpu_capture_detail::Loess, {pos, times, out}, frames * uint32_t(kCaptureJointCount), p);
    }
    bool normalizeBones(gfx::Device& d, gfx::BufferHandle pos, gfx::BufferHandle bones, gfx::BufferHandle out, uint32_t frames, float minConfidence) {
        if (!frames) return false;
        GpuCaptureParams p; p.info[2] = frames; p.vals = {0, minConfidence, 0, 0};
        return run(d, gpu_capture_detail::Bone, {pos, bones, out}, frames, p);
    }
    // Pixels per metre per frame (out: one float per frame).
    bool frameScale(gfx::Device& d, gfx::BufferHandle pos, gfx::BufferHandle bones, gfx::BufferHandle out, uint32_t frames,
                    float minConfidence, float slack = 1.08f) {
        if (!frames) return false;
        GpuCaptureParams p; p.info[2] = frames; p.vals = {0, minConfidence, slack, 0};
        return run(d, gpu_capture_detail::Scale, {pos, bones, out}, frames, p);
    }
    // world: frames * nodeCount vec4 scratch (kept for fingers); out: frames * (nodeCount + 1) vec4.
    bool solvePoses(gfx::Device& d, gfx::BufferHandle frames, gfx::BufferHandle rig, gfx::BufferHandle nodes, gfx::BufferHandle nodeRot,
                    gfx::BufferHandle world, gfx::BufferHandle out, uint32_t frameCount, uint32_t nodeCount, float scale, float3 origin,
                    const PoseSolveSettings& s) {
        if (!frameCount || !nodeCount || nodeCount > kGpuCaptureMaxNodes) return false;
        GpuCaptureParams p; p.info[2] = nodeCount; p.info[3] = uint32_t(s.rootMotion);
        p.vals = {scale, s.minConfidence, 0, 0}; p.extra = {origin.x, origin.y, origin.z, 0};
        return run(d, gpu_capture_detail::Pose, {frames, rig, nodes, nodeRot, world, out}, frameCount, p);
    }
    // After solvePoses on the same world / out buffers. hands: frames * 42 vec4 (gpuPackHands per frame).
    bool solveFingers(gfx::Device& d, gfx::BufferHandle hands, gfx::BufferHandle fingerRig, gfx::BufferHandle world, gfx::BufferHandle out,
                      uint32_t frameCount, uint32_t nodeCount, float minConfidence) {
        if (!frameCount || !nodeCount || nodeCount > kGpuCaptureMaxNodes) return false;
        GpuCaptureParams p; p.info[2] = nodeCount; p.vals = {0, minConfidence, 0, 0};
        return run(d, gpu_capture_detail::Finger, {hands, fingerRig, world, out}, frameCount * 2, p);
    }
    // 68-point landmarks (gpuPackFace68) to channels (kGpuFaceStride vec4 per frame).
    bool faceChannels(gfx::Device& d, gfx::BufferHandle points, gfx::BufferHandle out, uint32_t frames, const FaceNeutral& n) {
        if (!frames) return false;
        GpuCaptureParams p; p.info[2] = frames; p.vals = {n.earOpen, n.lipGap, n.mouthWidth, n.browLeft}; p.extra = {n.browRight, 0, 0, 0};
        return run(d, gpu_capture_detail::Face, {points, out}, frames, p);
    }
    bool smoothFace(gfx::Device& d, gfx::BufferHandle face, gfx::BufferHandle times, gfx::BufferHandle out, uint32_t frames, float halfWindowSeconds = 0.05f) {
        if (!frames || halfWindowSeconds <= 0) return false;
        GpuCaptureParams p; p.info[2] = frames; p.vals = {halfWindowSeconds, 0, 0, 0};
        return run(d, gpu_capture_detail::FaceSmooth, {face, times, out}, frames * 13, p);
    }
    // In place on pos (gpuPackTrack), targets from gpuPackFootTargets.
    bool lockFeet(gfx::Device& d, gfx::BufferHandle pos, gfx::BufferHandle targets, uint32_t frames, const ContactSettings& cs) {
        if (!frames) return false;
        GpuCaptureParams p; p.info[2] = frames; p.vals = {0, cs.minConfidence, cs.ankleHeight, 0};
        return run(d, gpu_capture_detail::Foot, {pos, targets}, frames * 2, p);
    }
};

} // namespace aiverse::animation::capture
