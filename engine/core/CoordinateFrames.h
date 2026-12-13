// Calibrated local frames anchored in a shared world, in millimetres.
#pragma once
#include "Archive.h"
#include "FixedLinear.h"
#include "PhysicalUnits.h"
#include <algorithm>
#include <array>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace aiverse::frames {

// World positions of local (0,0,0), (1,0,0), (0,1,0) and (0,0,1).
// The host names frames and worlds. Zero is reserved for unknown identity.
struct Landmarks {
    Vec3 origin, x, y, z;
};

enum class Kind { Point, Displacement };

class Frame {
public:
    static std::optional<Frame> calibrate(uint32_t world, const Landmarks& marks) {
        if (!world || !bounded(marks.origin) || !bounded(marks.x) ||
            !bounded(marks.y) || !bounded(marks.z)) return {};

        Frame frame;
        frame.world_ = world;
        frame.marks_ = marks;
        const Vec3 columns[] = {marks.x - marks.origin, marks.y - marks.origin, marks.z - marks.origin};
        FixedMatrix3 basis;
        for (size_t j = 0; j < 3; ++j) {
            const Vec3 axis = columns[j];
            // Factor out each axis magnitude before inversion. A raw reciprocal
            // of 1000 in Q16 would lose precision on metre / millimetre changes.
            const Real scale = fxMax(fxAbs(axis.x), fxMax(fxAbs(axis.y), fxAbs(axis.z)));
            if (q16(scale) < 16 || !fxLinearBounded(scale)) return {};
            frame.scale_[j] = scale;
            const Real values[] = {axis.x, axis.y, axis.z};
            for (size_t i = 0; i < 3; ++i) {
                frame.forward_.at(i, j) = values[i];
                basis.at(i, j) = values[i] / scale;
            }
        }
        auto inverse = fxMatrixInverse(basis);
        if (!inverse) return {};
        auto product = fxMatrixMultiply(*inverse, basis);
        if (!product) return {};
        for (size_t i = 0; i < 3; ++i) {
            for (size_t j = 0; j < 3; ++j) {
                const Real expected = i == j ? 1_fx : 0_fx;
                if (q16(fxAbs(product->at(i, j) - expected)) > 16) return {};
                frame.reverse_.at(i, j) = inverse->at(i, j);
            }
        }
        // A well-conditioned normalized basis can still amplify rounding when
        // one axis is much shorter than another. Check the actual landmarks.
        const Vec3 localAxes[] = {{1_fx, {}, {}}, {{}, 1_fx, {}}, {{}, {}, 1_fx}};
        for (size_t i = 0; i < 3; ++i) {
            auto restored = frame.fromWorld(columns[i], Kind::Displacement);
            if (!restored) return {};
            const auto error = *restored - localAxes[i];
            for (auto component : {error.x, error.y, error.z})
                if (q16(fxAbs(component)) > 32) return {};
        }
        return frame;
    }

    static std::optional<Frame> aligned(uint32_t world, Vec3 originMm, units::Unit localUnit) {
        auto step = units::convert({1_fx, localUnit}, units::Unit::Millimeter);
        if (!step || !bounded(originMm)) return {};
        const Real s = step->value;
        return calibrate(world, {originMm, originMm + Vec3{s, {}, {}},
                                 originMm + Vec3{{}, s, {}}, originMm + Vec3{{}, {}, s}});
    }

    std::optional<Vec3> toWorld(Vec3 local, Kind kind = Kind::Point) const {
        auto v = fxTransformAffine(forward_, local, false);
        if (!v || !bounded(*v)) return {};
        if (kind == Kind::Point) *v += marks_.origin;
        return bounded(*v) ? v : std::nullopt;
    }

    std::optional<Vec3> fromWorld(Vec3 mm, Kind kind = Kind::Point) const {
        if (!bounded(mm)) return {};
        if (kind == Kind::Point) mm = mm - marks_.origin;
        auto v = fxTransformAffine(reverse_, mm, false);
        if (!v) return {};
        // Check the dividend before Fixed division so even extreme inputs
        // cannot overflow the quotient. The coordinate limit is an integer.
        constexpr int64_t limit = kMaxRaw / kQ16One;
        if (q16(fxAbs(v->x)) > limit * q16(scale_[0]) ||
            q16(fxAbs(v->y)) > limit * q16(scale_[1]) ||
            q16(fxAbs(v->z)) > limit * q16(scale_[2])) return {};
        return Vec3{v->x / scale_[0], v->y / scale_[1], v->z / scale_[2]};
    }

    std::optional<Vec3> mapTo(const Frame& target, Vec3 local, Kind kind = Kind::Point) const {
        if (world_ != target.world_) return {};
        auto mm = toWorld(local, kind);
        if (!mm) return {};
        return target.fromWorld(*mm, kind);
    }

    uint32_t world() const { return world_; }
    Landmarks landmarks() const { return marks_; }

private:
    Frame() = default;
    static constexpr int64_t kMaxRaw = int64_t{1} << 36;
    static bool bounded(Vec3 v) {
        for (auto c : {v.x, v.y, v.z})
            if (q16(c) < -kMaxRaw || q16(c) > kMaxRaw) return false;
        return true;
    }
    uint32_t world_{};
    Landmarks marks_{};
    std::array<Real, 3> scale_{};
    FixedMatrix4 forward_ = FixedMatrix4::identity();
    FixedMatrix4 reverse_ = FixedMatrix4::identity();
};

// One history per host-owned frame. The last calibration at or before a tick
// remains active until replaced. No interpolation across calibration changes.
class History {
public:
    static constexpr size_t kCapacity = 4096;
    bool append(uint32_t tick, const Frame& frame) {
        if (entries_.size() >= kCapacity) return false;
        if (!entries_.empty() && (entries_.back().tick >= tick ||
            entries_.back().frame.world() != frame.world())) return false;
        entries_.push_back({tick, frame});
        return true;
    }

    std::optional<Frame> at(uint32_t tick) const {
        auto it = std::upper_bound(entries_.begin(), entries_.end(), tick,
            [](uint32_t t, const Entry& entry) { return t < entry.tick; });
        if (it == entries_.begin()) return {};
        return std::prev(it)->frame;
    }

    // Persist source landmarks only. Rebuild and validate derived matrices
    // before publishing any entry into an existing history.
    std::string encode() const {
        std::string bytes;
        Archive out(&bytes);
        uint32_t version = 1;
        out(version);
        out.count(entries_.size());
        for (const auto& entry : entries_) {
            auto tick = entry.tick;
            auto world = entry.frame.world();
            auto p = entry.frame.landmarks();
            out(tick, world, p.origin, p.x, p.y, p.z);
        }
        return bytes;
    }

    bool restore(const std::string& bytes) {
        Archive in(bytes);
        uint32_t version{};
        in(version);
        constexpr size_t recordBytes = 2 * sizeof(uint32_t) + 12 * sizeof(int64_t);
        auto count = in.count(0, recordBytes);
        if (!in.ok() || version != 1 || count > kCapacity ||
            in.remaining() != count * recordBytes) return false;
        History next;
        next.entries_.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t tick{}, world{};
            Landmarks p{};
            in(tick, world, p.origin, p.x, p.y, p.z);
            auto frame = Frame::calibrate(world, p);
            if (!in.ok() || !frame || !next.append(tick, *frame)) return false;
        }
        entries_.swap(next.entries_);
        return true;
    }

private:
    struct Entry { uint32_t tick; Frame frame; };
    std::vector<Entry> entries_;
};

} // namespace aiverse::frames
