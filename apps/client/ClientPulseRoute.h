#pragma once
// Only the primary displayed view is reproduced. Gameplay, input, camera controllers,
// streaming state and temporal history remain under their original owners.
#include "engine/platform/PluginJson.h"
#include "engine/pulse/Recorder.h"
#include "engine/render/Math3D.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace aiverse::client {

class ClientPulseRoute {
    using Json = plugins::json::Value;
    using Pose = pulse::OrbitPose;
    struct Point { uint64_t frame; Pose pose; };
    std::vector<Point> points_;
    std::string region_;
    size_t cursor_ = 0;
    bool failed_ = false;

    // PluginJson preserves exact number text. Require plain JSON numbers before conversion:
    // its permissive parser also accepts incomplete exponents and repeated signs.
    static bool numberText(std::string_view text) {
        if (text.empty() || text.size() > 64) return false;
        size_t i = text.front() == '-' ? 1 : 0;
        auto digits = [&] {
            const size_t start = i;
            while (i < text.size() && text[i] >= '0' && text[i] <= '9') ++i;
            return start < i;
        };
        if (i < text.size() && text[i] == '0') ++i;
        else if (!digits()) return false;
        if (i < text.size() && text[i] == '.') { ++i; if (!digits()) return false; }
        if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
            ++i;
            if (i < text.size() && (text[i] == '+' || text[i] == '-')) ++i;
            if (!digits()) return false;
        }
        return i == text.size();
    }

    static bool wellFormed(const Json& value) {
        if (value.obj.size() > 32 || value.arr.size() > 16) return false;
        if (value.type == Json::Type::Number && !numberText(value.s)) return false;
        for (const auto& member : value.obj)
            if (value.find(member.first) != &member.second || !wellFormed(member.second)) return false;
        for (const auto& item : value.arr) if (!wellFormed(item)) return false;
        return true;
    }

    template<class Integer>
    static bool integer(const Json& value, Integer& out) {
        if (value.type != Json::Type::Number) return false;
        auto end = value.s.data() + value.s.size();
        const auto result = std::from_chars(value.s.data(), end, out);
        return result.ec == std::errc{} && result.ptr == end;
    }

    static bool scalar(const Json& value, float& out) {
        if (value.type != Json::Type::Number) return false;
        std::istringstream stream(value.s);
        stream.imbue(std::locale::classic());
        return (stream >> out) && stream.eof() && std::isfinite(out);
    }

    template<size_t N>
    static bool vector(const Json& v, std::array<float, N>& out) {
        if (v.arr.size() != N) return false;
        for (size_t i = 0; i < N; ++i) if (!scalar(v.arr[i], out[i])) return false;
        return true;
    }

    static render::Camera camera(const Pose& p) {
        render::Camera cam;
        cam.target = {p.target[0], p.target[1], p.target[2]};
        cam.distance = p.distance;
        cam.pitch = p.pitch;
        cam.yaw = p.yaw;
        cam.fovY = p.fovY;
        cam.ortho = p.ortho;
        cam.zNear = p.zNear;
        cam.zFar = p.zFar;
        cam.orthoHalfHeightOverride = p.halfHeight;
        cam.designAspect = p.aspect;
        cam.lensShift = {p.shift[0], p.shift[1]};
        return cam;
    }

    static bool pose(const Json& ctx, Pose& p) {
        const auto& v = ctx["pose"];
        const auto& size = v["size"].arr;
        if (v.obj.size() != 13 || v["v"].type != Json::Type::Number || v["v"].s != "1" ||
            v["ortho"].type != Json::Type::Bool || size.size() != 2) return false;
        p.ortho = v["ortho"].b;
        std::array<float, 3> eye;
        float yaw;
        if (!(integer(size[0], p.width) && integer(size[1], p.height) && vector(v["target"], p.target) &&
              scalar(v["distance"], p.distance) && scalar(v["pitch"], p.pitch) && scalar(v["yaw"], p.yaw) &&
              scalar(v["fovY"], p.fovY) && scalar(v["near"], p.zNear) && scalar(v["far"], p.zFar) &&
              scalar(v["halfHeight"], p.halfHeight) && scalar(v["aspect"], p.aspect) &&
              vector(v["shift"], p.shift) && p.valid() && scalar(ctx["yaw"], yaw) && p.yaw == yaw &&
              vector(ctx["eye"], eye))) return false;
        const auto expected = camera(p).eye();
        const float tolerance = 2e-6f * std::max(1.0f, p.distance);
        return std::abs(eye[0] - expected.x) <= tolerance && std::abs(eye[1] - expected.y) <= tolerance &&
               std::abs(eye[2] - expected.z) <= tolerance;
    }

    // GPU-TWIN: exempt — bounded, one-time diagnostic file parsing and replay control.
    bool read(const char* path) {
        constexpr size_t maxBytes = 16u << 20;
        if (!path || !*path || !std::filesystem::is_regular_file(std::filesystem::symlink_status(path))) return false;
        const auto length = std::filesystem::file_size(path);
        if (!length || length > maxBytes) return false;
        std::ifstream input(path, std::ios::binary);
        std::string text(size_t(length), '\0');
        if (!input.read(text.data(), std::streamsize(length)) || input.peek() != std::char_traits<char>::eof()) return false;
        uint64_t previous = 0;
        size_t lines = 0;
        for (size_t begin = 0; begin < text.size();) {
            size_t end = text.find('\n', begin);
            if (end == std::string::npos) end = text.size();
            if (++lines > 32768 || end == begin || end - begin > 16384) return false;
            const auto line = text.substr(begin, end - begin);
            begin = end + 1;
            Json row;
            if (!plugins::json::parse(line, row) || !wellFormed(row) || !row.isObject()) return false;
            if (row.find("gpu")) {
                uint64_t serial;
                if (row.find("f") || !integer(row["gpu"], serial) || row["ms"].type != Json::Type::Number) return false;
                continue;
            }
            Point point{};
            if (!integer(row["f"], point.frame) || point.frame <= previous ||
                row["startup"].type != Json::Type::Bool || row["ms"].type != Json::Type::Number) return false;
            previous = point.frame;
            if (row["startup"].b) {
                if (!points_.empty()) return false;
                continue;
            }
            const auto& ctx = row["ctx"];
            const auto& region = ctx["region"].s;
            if (ctx["region"].type != Json::Type::String || !region.starts_with("map.") || region.size() < 5 ||
                region.size() > 24 || region.find_first_not_of("0123456789", 4) != std::string::npos) return false;
            if (points_.empty()) region_ = region;
            bool first = false;
            if (!ctx["events"].isArray()) return false;
            for (const auto& event : ctx["events"].arr) {
                if (event.type != Json::Type::String) return false;
                if (event.s == "first_view") first = true;
            }
            if (first != points_.empty() || region != region_ || points_.size() >= 1801 ||
                !pose(ctx, point.pose)) return false;
            points_.push_back(point);
        }
        return !points_.empty();
    }

public:
    bool load(const char* path, const char* fly) noexcept {
        failed_ = true;
        if ((fly && *fly) || !points_.empty()) return false;
        try { failed_ = !read(path); } catch (...) {}
        return !failed_;
    }
    bool failed() const { return failed_; }
    bool complete() const { return !failed_ && !points_.empty() && cursor_ == points_.size(); }
    bool publishable() const { return !failed_ && (points_.empty() || complete()); }

    void apply(pulse::Frame& sample, render::Camera& view, int width, int height) {
        if (failed_ || points_.empty() || sample.startup) return;
        if (cursor_ == points_.size() || sample.region.view() != region_ ||
            points_[cursor_].pose.width != width || points_[cursor_].pose.height != height) {
            failed_ = true;
            return;
        }
        sample.routeFrame = points_[cursor_].frame;
        view = camera(points_[cursor_].pose);
    }

    // Advance only after the following callback closes the interval and the recorder accepts it.
    void recorded(const pulse::Frame& sample, bool accepted) {
        if (failed_ || points_.empty()) return;
        if (sample.startup && !cursor_) return;
        if (!accepted || cursor_ == points_.size() || sample.routeFrame != points_[cursor_].frame ||
            sample.pose != points_[cursor_].pose) failed_ = true;
        else ++cursor_;
    }
};
} // namespace aiverse::client
