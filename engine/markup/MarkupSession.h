#pragma once
// Development-only annotation model. No renderer, ECS mutation, network or filesystem ownership.
#include "MarkupFrameKey.h"
#include "MarkupPauseGate.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aiverse::markup {

struct Point {
    float x{}, y{}; // normalized, top-left origin, relative to the captured image
    friend bool operator==(const Point&, const Point&) = default;
};
struct ViewRect { double x{}, y{}, width{}, height{}; };

// Maps the actual image rectangle (excluding letterbox bars), not the window.
inline std::optional<Point> imagePoint(ViewRect r, double x, double y) noexcept {
    if (!std::isfinite(r.x) || !std::isfinite(r.y) ||
        !std::isfinite(r.width) || !std::isfinite(r.height) ||
        !std::isfinite(x) || !std::isfinite(y) || r.width <= 0 || r.height <= 0)
        return {};
    const double u = (x - r.x) / r.width, v = (y - r.y) / r.height;
    if (!std::isfinite(u) || !std::isfinite(v) || u < 0 || u > 1 || v < 0 || v > 1)
        return {};
    return Point{static_cast<float>(u), static_cast<float>(v)};
}
inline bool validPoint(Point p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) &&
        p.x >= 0 && p.x <= 1 && p.y >= 0 && p.y <= 1;
}

enum class Tool : std::uint8_t { Pen, Rectangle, Ellipse, Arrow };
struct Stroke {
    Tool tool{};
    std::vector<Point> points;
    std::string note{}; // optional per-mark instruction, one line, exported with its region
};
inline constexpr std::size_t MaxNoteBytes = 512;
// One printable line: no control characters, so the exported text stays line-based.
inline bool validNote(std::string_view v) noexcept {
    if (v.size() > MaxNoteBytes) return false;
    for (unsigned char c : v) if (c < 0x20 || c == 0x7f) return false;
    return true;
}
inline bool hasText(std::string_view v) noexcept {
    return v.find_first_not_of(" \t\r\n") != std::string_view::npos;
}
// A submission needs words: the overall comment or at least one mark note.
inline bool hasInstruction(const std::vector<Stroke>& strokes, std::string_view comment) noexcept {
    if (hasText(comment)) return true;
    for (const auto& s : strokes) if (hasText(s.note)) return true;
    return false;
}
struct Bounds { float left{}, top{}, right{}, bottom{}; };
inline std::optional<Bounds> bounds(const Stroke& s) noexcept {
    if (s.points.empty() || !validPoint(s.points.front())) return {};
    const auto p = s.points.front();
    Bounds b{p.x, p.y, p.x, p.y};
    for (auto v : s.points) {
        if (!validPoint(v)) return {};
        b.left = std::min(b.left, v.x); b.right = std::max(b.right, v.x);
        b.top = std::min(b.top, v.y); b.bottom = std::max(b.bottom, v.y);
    }
    return b;
}

struct Annotation {
    FrameKey frame;
    std::vector<Stroke> strokes;
    std::string comment;
};

// Single UI-owner thread. The host must provide a genuine captured frame key.
// Replacing or invalidating the frame discards its draft; never rebind coordinates
// from an earlier runtime epoch or camera frame to a later capture.
class Session {
public:
    static constexpr std::size_t MaxStrokes = 128;
    static constexpr std::size_t MaxPoints = 1024;
    static constexpr std::size_t MaxCommentBytes = 8192;

    bool beginFrame(FrameKey frame) {
        if (!frame.valid()) return false;
        if (frame_ && *frame_ == frame) return true;
        invalidate();
        frame_ = frame;
        return true;
    }
    void invalidate() noexcept {
        frame_.reset(); strokes_.clear(); active_.reset(); comment_.clear();
    }
    bool matches(FrameKey frame) const noexcept { return frame_ && *frame_ == frame; }
    bool beginStroke(FrameKey frame, Tool tool, Point p) {
        if (!matches(frame) || active_ || strokes_.size() >= MaxStrokes || !validPoint(p))
            return false;
        switch (tool) {
        case Tool::Pen: case Tool::Rectangle: case Tool::Ellipse: case Tool::Arrow: break;
        default: return false;
        }
        active_ = Stroke{tool, {p}};
        return true;
    }
    bool appendPoint(FrameKey frame, Point p) {
        if (!matches(frame) || !active_ || !validPoint(p)) return false;
        auto& points = active_->points;
        if (active_->tool != Tool::Pen) {
            if (points.size() == 1) points.push_back(p);
            else points.back() = p;
            return true;
        }
        if (points.back() == p) return true;
        if (points.size() >= MaxPoints) return false;
        points.push_back(p);
        return true;
    }
    bool finishStroke(FrameKey frame) {
        if (!matches(frame) || !active_) return false;
        const auto b = bounds(*active_);
        const bool nonempty = b && (b->left != b->right || b->top != b->bottom);
        if (!nonempty) { active_.reset(); return false; }
        strokes_.push_back(std::move(*active_));
        active_.reset();
        return true;
    }
    bool cancelStroke(FrameKey frame) noexcept {
        if (!matches(frame) || !active_) return false;
        active_.reset(); return true;
    }
    bool undo(FrameKey frame) noexcept {
        if (!matches(frame) || active_ || strokes_.empty()) return false;
        strokes_.pop_back(); return true;
    }
    // Deletes one completed mark (0-based) with its note; later marks keep their order (numbers shift down).
    bool removeStroke(FrameKey frame, std::size_t index) noexcept {
        if (!matches(frame) || active_ || index >= strokes_.size()) return false;
        strokes_.erase(strokes_.begin() + std::ptrdiff_t(index)); return true;
    }
    bool setComment(FrameKey frame, std::string value) {
        if (!matches(frame) || value.size() > MaxCommentBytes ||
            value.find('\0') != std::string::npos) return false;
        comment_ = std::move(value); return true;
    }
    // Note for a completed mark (0-based); bounded single line, cleared with the mark.
    bool setNote(FrameKey frame, std::size_t index, std::string value) {
        if (!matches(frame) || index >= strokes_.size() || !validNote(value)) return false;
        strokes_[index].note = std::move(value); return true;
    }
    const std::vector<Stroke>& strokes() const noexcept { return strokes_; }
    const std::optional<Stroke>& activeStroke() const noexcept { return active_; }
    const std::string& comment() const noexcept { return comment_; }
    std::optional<Annotation> snapshot(FrameKey frame) const {
        if (!matches(frame) || active_ || strokes_.empty() ||
            !hasInstruction(strokes_, comment_)) return {};
        return Annotation{frame, strokes_, comment_};
    }
private:
    std::optional<FrameKey> frame_;
    std::vector<Stroke> strokes_;
    std::optional<Stroke> active_;
    std::string comment_;
};
// Bounding rectangle for conservative geometry and mask diagnostics.
// Ellipses and closed pen paths use their bounds, not a shape rasterization.
inline std::optional<Bounds> diagnosticMarkBounds(FrameKey frame,const Stroke& stroke) {
    if(!frame.valid()||stroke.points.size()<2||stroke.points.size()>Session::MaxPoints||
       (stroke.tool!=Tool::Pen&&stroke.points.size()!=2))return {};
    switch(stroke.tool) {
    case Tool::Pen:case Tool::Rectangle:case Tool::Ellipse:case Tool::Arrow:break;
    default:return {};
    }
    auto b=bounds(stroke);
    if(!b)return {};
    if(stroke.tool==Tool::Arrow) {
        const auto tip=stroke.points.back();
        b=Bounds{float(tip.x-5./frame.width),float(tip.y-5./frame.height),
                 float(tip.x+5./frame.width),float(tip.y+5./frame.height)};
    } else if(stroke.tool==Tool::Pen) {
        b->left-=2.f/frame.width;b->right+=2.f/frame.width;
        b->top-=2.f/frame.height;b->bottom+=2.f/frame.height;
    }
    return b;
}

// Portable clipboard text; screenshot data travels as a separate attachment.
// Context is supplied by the native capture owner, never guessed by the UI.
// Read-only presentation snapshot. Projected entity origins are candidates,
// not proof of visible surface intersection or GPU depth ownership.
struct ProjectedEntity {
    std::uint64_t entity{}; // packed generational ECS reference
    Point screen{};
    std::array<float,3> position{}; // render-view space
    std::uint32_t type{};
};
struct SceneContext {
    std::uint64_t serial{};
    std::array<float,3> cameraEye{}, cameraTarget{};
    float fovY{};
    bool orthographic{}, truncated{};
    std::vector<ProjectedEntity> candidates;
    static constexpr std::size_t MaxCandidates=8192;
};
inline bool finitePosition(const std::array<float,3>& p) noexcept {
    return std::all_of(p.begin(),p.end(),[](float v){return std::isfinite(v);});
}
inline bool validSceneContext(const SceneContext& s,FrameKey key) noexcept {
    if (!key.valid() || s.serial!=key.serial ||
        s.candidates.size()>SceneContext::MaxCandidates ||
        !finitePosition(s.cameraEye) || !finitePosition(s.cameraTarget) ||
        !std::isfinite(s.fovY) || s.fovY<=0 || s.fovY>=3.141593f) return false;
    return std::all_of(s.candidates.begin(),s.candidates.end(),[](const ProjectedEntity& e) {
        return std::uint32_t(e.entity)!=UINT32_MAX && validPoint(e.screen) && finitePosition(e.position);
    });
}
struct ClipboardContext {
    FrameKey frame;
    std::optional<std::uint64_t> tick;
    std::string commit; // optional full Git SHA, never a filesystem path
    std::optional<std::uint64_t> mapIndex{}; // actual local runtime map index, not a path
    const SceneContext* scene=nullptr; // borrowed immutable snapshot, serial checked
};
inline std::optional<std::string> agentClipboardText(const Annotation& a,
                                                    const ClipboardContext& ctx) {
    if (!a.frame.valid() || a.frame != ctx.frame || a.strokes.empty() ||
        a.strokes.size() > Session::MaxStrokes ||
        a.comment.size() > Session::MaxCommentBytes ||
        a.comment.find('\0') != std::string::npos ||
        !hasInstruction(a.strokes, a.comment)) return {};
    if (!ctx.commit.empty() && (ctx.commit.size() != 40 ||
        ctx.commit.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)) return {};
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(6);
    out << "AIVERSE MARKUP / 1\n"
        << "Investigate the annotated gameplay region and implement the requested correction. "
           "Verify against the original frame and provide a regression test where applicable.\n"
        << "Frame: epoch=" << a.frame.epoch << " serial=" << a.frame.serial
        << " resolution=" << a.frame.width << "x" << a.frame.height << "\nTick: ";
    if (ctx.tick) out << *ctx.tick; else out << "unknown";
    out << "\nMap index: ";
    if (ctx.mapIndex) out << *ctx.mapIndex; else out << "unknown";
    out << "\nCommit: " << (ctx.commit.empty() ? "unknown" : ctx.commit)
        << "\nCoordinates: normalized image space, top-left origin. "
           "Annotated screenshot is a separate attachment; if absent, request it if needed.\n"
           "Component diagnostics: unavailable. GPU pixel ownership: see appended report if present; otherwise unavailable.\n";
    const auto* scene=ctx.scene && validSceneContext(*ctx.scene,a.frame) ? ctx.scene : nullptr;
    if(scene) {
        const auto vector=[&](const std::array<float,3>& v) {
            out << "(" << v[0] << "," << v[1] << "," << v[2] << ")";
        };
        out << "Camera render-view eye=";vector(scene->cameraEye);
        out << " target=";vector(scene->cameraTarget);
        out << " fovY(rad)=" << scene->fovY << " orthographic=" << scene->orthographic << "\n"
            << "ECS candidates: projected object origins in region bounding boxes; "
               "may include occluded objects and omit geometry with origins outside the mark. "
               "IDs are runtime-local, not persistent document IDs.\n";
        if(scene->truncated) out << "Candidate snapshot truncated.\n";
    } else out << "Camera/ECS candidates: unavailable or frame serial mismatch.\n";
    std::size_t emitted=0;
    for (std::size_t i = 0; i < a.strokes.size(); ++i) {
        const auto& s = a.strokes[i];
        const char* name = nullptr;
        switch (s.tool) {
        case Tool::Pen: name = "pen"; break;
        case Tool::Rectangle: name = "rectangle"; break;
        case Tool::Ellipse: name = "ellipse"; break;
        case Tool::Arrow: name = "arrow"; break;
        default: return {};
        }
        if (s.points.size() < 2 || s.points.size() > Session::MaxPoints ||
            (s.tool != Tool::Pen && s.points.size() != 2)) return {};
        const auto b = bounds(s);
        if (!b || (b->left == b->right && b->top == b->bottom)) return {};
        out << "Region " << i + 1 << " (" << name << "): "
            << "bounds=[" << b->left << "," << b->top << ","
            << b->right << "," << b->bottom << "]";
        if (s.tool == Tool::Arrow)
            out << " from=(" << s.points.front().x << "," << s.points.front().y
                << ") to=(" << s.points.back().x << "," << s.points.back().y << ")";
        out << "\n";
        if (!validNote(s.note)) return {};
        if (hasText(s.note)) out << "  note: " << s.note << "\n";
        if(scene) {
            std::size_t count=0;
            for(const auto& e:scene->candidates) {
                if(e.screen.x<b->left || e.screen.x>b->right ||
                   e.screen.y<b->top || e.screen.y>b->bottom) continue;
                if(count>=32 || emitted>=128) {out << "  candidate list truncated\n";break;}
                ++count;++emitted;
                out << "  entity=" << e.entity << " index=" << std::uint32_t(e.entity)
                    << " generation=" << std::uint32_t(e.entity>>32)
                    << " typeIndex=" << e.type
                    << " screen=(" << e.screen.x << "," << e.screen.y << ")"
                    << " viewPosition=(" << e.position[0] << "," << e.position[1] << "," << e.position[2] << ")\n";
            }
            if(!count) out << "  no projected origins listed (not proof of empty geometry)\n";
        }
    }
    out << "\nDeveloper comment:\n" << (hasText(a.comment) ? a.comment : std::string("(none; see region notes)")) << "\n";
    return out.str();
}
} // namespace aiverse::markup
