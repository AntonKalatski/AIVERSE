#pragma once
// LivePatch Stage 32 — model and sound uploads (Kind::Model, Kind::Sound). Texture and material uploads already
// exist (Stages 3–7). Payloads are bounded binary packets framed like LPIMG1: fixed magic, u32 little-endian
// header length, exact UTF-8 JSON header, then the file bytes. No paths, URLs or native code travel in a packet;
// the device decodes with the engine's existing importers and publishes through the existing owners:
//  - Model: the authored model source of a rules type is served from memory by GameView's source override and
//    reloaded through GameView::reloadModelSources (the hot-reload owner with fence-safe GPU retirement).
//  - Sound: audio::AudioEngine::replaceSoundClips (voices already playing keep their clip).
// Rollback restores the previous override / clip list through the same owner. The accepted file reaches the
// project through the carry-over record (livepatch_record_project_patch), never from the running build.
#include "LivePatchSession.h"
#include "engine/data/Json.h"
#include <charconv>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace aiverse::audio { struct Clip; }

namespace aiverse::livepatch {

inline constexpr std::string_view ModelPacketMagic = "LPMDL1\n";
inline constexpr std::string_view SoundPacketMagic = "LPSND1\n";
inline constexpr std::size_t MaxModelBytes = 16u * 1024u * 1024u - 8192u;   // within Session::MaxPayload
inline constexpr std::size_t MaxSoundBytes = 8u * 1024u * 1024u;
inline constexpr std::size_t MaxSoundClips = 8;
inline constexpr std::size_t MaxPacketHeader = 4096;

struct FramedPacket {
    Json header;
    std::span<const std::uint8_t> body;
};
// magic + u32 header length + JSON header object + body; body bounded by maxBody.
inline std::optional<FramedPacket> parseFramedPacket(std::span<const std::uint8_t> bytes, std::string_view magic,
                                                     std::size_t maxBody) {
    const std::size_t prefix = magic.size() + 4;
    if (bytes.size() < prefix || std::memcmp(bytes.data(), magic.data(), magic.size()) != 0) return {};
    const auto* p = bytes.data() + magic.size();
    const std::size_t n = std::size_t(p[0]) | (std::size_t(p[1]) << 8) | (std::size_t(p[2]) << 16) | (std::size_t(p[3]) << 24);
    if (!n || n > MaxPacketHeader || n > bytes.size() - prefix || bytes.size() - prefix - n > maxBody) return {};
    try {
        auto j = Json::parse(std::string(reinterpret_cast<const char*>(bytes.data() + prefix), n));
        if (!j.isObject()) return {};
        return FramedPacket{std::move(j), bytes.subspan(prefix + n)};
    } catch (...) {
        return {};
    }
}
inline bool exactCount(const Json& v, std::size_t& out) {
    if (!v.isNumber()) return false;
    const std::string& t = v.numberLiteral();
    std::size_t n = 0;
    const auto r = std::from_chars(t.data(), t.data() + t.size(), n);
    if (r.ec != std::errc{} || r.ptr != t.data() + t.size() || (t.size() > 1 && t.front() == '0')) return false;
    out = n;
    return true;
}

// ---------------------------------------------------------------- model
// Target model:TYPE_ID or model:TYPE_ID:INDEX (INDEX-th authored model source of that rules type, default 0).
struct ModelAddress { std::string type; std::size_t index = 0; };
inline std::optional<ModelAddress> parseModelAddress(std::string_view s) {
    if (!s.starts_with("model:")) return {};
    s.remove_prefix(6);
    ModelAddress a;
    const auto colon = s.find(':');
    a.type = std::string(s.substr(0, colon));
    if (a.type.empty() || a.type.size() > 64) return {};
    if (colon != std::string_view::npos) {
        const auto t = s.substr(colon + 1);
        if (t.empty() || t.size() > 2 || (t.size() > 1 && t.front() == '0')) return {};
        const auto r = std::from_chars(t.data(), t.data() + t.size(), a.index);
        if (r.ec != std::errc{} || r.ptr != t.data() + t.size()) return {};
    }
    return a;
}
// Single-file formats only (no external buffers or images): the device never resolves another path.
inline bool singleFileModelFormat(std::string_view f) noexcept {
    return f == "glb" || f == "obj" || f == "fbx" || f == "ply" || f == "stl" || f == "vox";
}
inline std::string_view extensionOf(std::string_view path) noexcept {
    const auto dot = path.rfind('.');
    const auto slash = path.find_last_of('/');
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) return {};
    return path.substr(dot + 1);
}
struct ModelCandidate { std::string format; std::shared_ptr<const std::string> bytes; };
// Header: {"format":"glb","bytes":N}; body exactly N bytes.
inline std::optional<ModelCandidate> parseModelPacket(std::span<const std::uint8_t> bytes) {
    auto p = parseFramedPacket(bytes, ModelPacketMagic, MaxModelBytes);
    if (!p || p->header.size() != 2) return {};
    std::size_t n = 0;
    const std::string format = p->header.getStr("format");
    if (!singleFileModelFormat(format) || !exactCount(p->header["bytes"], n) || n < 12 || n != p->body.size()) return {};
    if (format == "glb" && std::memcmp(p->body.data(), "glTF", 4) != 0) return {};
    return ModelCandidate{format, std::make_shared<const std::string>(reinterpret_cast<const char*>(p->body.data()), n)};
}

struct ModelPatchHost {
    // Authored model source path of the type's INDEX-th model, or nullopt (unknown type, not resident, busy).
    std::function<std::optional<std::string>(const ModelAddress&)> source;
    // CPU import check of `bytes` as `path` with the engine importer, without touching the live view.
    std::function<bool(const std::string& path, const std::string& bytes)> validate;
    // Current override (null if none), set (null removes) and reload through the view's hot-reload owner.
    std::function<std::shared_ptr<const std::string>(const std::string& path)> current;
    std::function<bool(const std::string& path, std::shared_ptr<const std::string> bytes)> setOverride;
    std::function<std::size_t(const std::string& path)> reload;   // cache keys invalidated; 0 = nothing changed
};

class PreparedModelPatch final : public PreparedPatch {
public:
    PreparedModelPatch(ModelPatchHost host, std::string path, std::shared_ptr<const std::string> bytes)
        : host_(std::move(host)), path_(std::move(path)), bytes_(std::move(bytes)) {}
    Mutation publish() noexcept override {
        try {
            if (published_) return Mutation::Unchanged;
            previous_ = host_.current(path_);
            if (!host_.setOverride(path_, bytes_)) return Mutation::Unchanged;
            if (host_.reload(path_) == 0) {
                return host_.setOverride(path_, previous_) ? Mutation::Unchanged : Mutation::Indeterminate;
            }
            published_ = true;
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }
    Mutation rollback() noexcept override {
        try {
            if (!published_ || host_.current(path_) != bytes_) return Mutation::Unchanged;
            if (!host_.setOverride(path_, previous_)) return Mutation::Unchanged;
            if (host_.reload(path_) == 0) return Mutation::Indeterminate;
            published_ = false;
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }
    const std::string& path() const { return path_; }

private:
    ModelPatchHost host_;
    std::string path_;
    std::shared_ptr<const std::string> bytes_, previous_;
    bool published_ = false;
};

class ModelPatchAdapter final : public Adapter {
public:
    explicit ModelPatchAdapter(ModelPatchHost host) : host_(std::move(host)) {}
    bool supports(Kind k, std::string_view target) const noexcept override {
        try { return k == Kind::Model && parseModelAddress(target).has_value(); } catch (...) { return false; }
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e, std::span<const std::uint8_t> payload) override {
        const auto address = parseModelAddress(e.target);
        auto candidate = parseModelPacket(payload);
        if (!address || !candidate || !host_.source || !host_.validate || !host_.current || !host_.setOverride ||
            !host_.reload)
            return nullptr;
        const auto path = host_.source(*address);
        // The importer is chosen by extension. A .gltf source also takes a self-contained GLB (Stage 41b: the
        // packer embeds the .bin buffers and textures; the glTF importer detects the GLB magic).
        if (!path) return nullptr;
        const auto ext = extensionOf(*path);
        if (ext != candidate->format && !(ext == "gltf" && candidate->format == "glb")) return nullptr;
        if (!host_.validate(*path, *candidate->bytes)) return nullptr;
        return std::make_unique<PreparedModelPatch>(host_, *path, std::move(candidate->bytes));
    }

private:
    ModelPatchHost host_;
};

// ---------------------------------------------------------------- sound
// Target sound:NAME (a sound of the loaded audio bank). Header {"clips":[N1,...]}: 1..8 encoded WAV/OGG/MP3/FLAC
// files, concatenated in order, at most 8 MiB in total; decoded with audio::decodeClip by the host.
inline std::optional<std::string> parseSoundAddress(std::string_view s) {
    if (!s.starts_with("sound:") || s.size() == 6 || s.size() > 6 + 128) return {};
    return std::string(s.substr(6));
}
inline bool knownAudioMagic(std::span<const std::uint8_t> b) noexcept {
    auto is = [&](const char* m, std::size_t n) { return b.size() >= n && std::memcmp(b.data(), m, n) == 0; };
    return is("RIFF", 4) || is("OggS", 4) || is("fLaC", 4) || is("ID3", 3) ||
           (b.size() >= 2 && b[0] == 0xFF && (b[1] & 0xE0) == 0xE0);
}
inline std::optional<std::vector<std::string>> parseSoundPacket(std::span<const std::uint8_t> bytes) {
    auto p = parseFramedPacket(bytes, SoundPacketMagic, MaxSoundBytes);
    if (!p || p->header.size() != 1 || !p->header["clips"].isArray()) return {};
    const auto& clips = p->header["clips"];
    if (clips.size() == 0 || clips.size() > MaxSoundClips) return {};
    std::vector<std::string> out;
    std::size_t offset = 0;
    for (const auto& item : clips.items()) {
        std::size_t n = 0;
        if (!exactCount(item, n) || n < 12 || n > p->body.size() - offset) return {};
        const auto clip = p->body.subspan(offset, n);
        if (!knownAudioMagic(clip)) return {};
        out.emplace_back(reinterpret_cast<const char*>(clip.data()), n);
        offset += n;
    }
    if (offset != p->body.size()) return {};
    return out;
}

using SoundClips = std::vector<std::shared_ptr<const audio::Clip>>;
struct SoundPatchHost {
    std::function<bool(const std::string& name)> exists;
    // Decode one encoded file into a clip (audio::decodeClip + bounds); null refuses.
    std::function<std::shared_ptr<const audio::Clip>(const std::string& encoded)> decode;
    std::function<SoundClips(const std::string& name)> current;
    std::function<bool(const std::string& name, SoundClips clips)> replace;
};

class PreparedSoundPatch final : public PreparedPatch {
public:
    PreparedSoundPatch(SoundPatchHost host, std::string name, SoundClips clips)
        : host_(std::move(host)), name_(std::move(name)), clips_(std::move(clips)) {}
    Mutation publish() noexcept override {
        try {
            if (published_ || !host_.exists(name_)) return Mutation::Unchanged;
            previous_ = host_.current(name_);
            if (previous_.empty() || !host_.replace(name_, clips_)) return Mutation::Unchanged;
            published_ = true;
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }
    Mutation rollback() noexcept override {
        try {
            if (!published_ || host_.current(name_) != clips_) return Mutation::Unchanged;   // bank reloaded meanwhile
            if (!host_.replace(name_, previous_)) return Mutation::Indeterminate;
            published_ = false;
            return Mutation::Done;
        } catch (...) {
            return Mutation::Indeterminate;
        }
    }

private:
    SoundPatchHost host_;
    std::string name_;
    SoundClips clips_, previous_;
    bool published_ = false;
};

class SoundPatchAdapter final : public Adapter {
public:
    explicit SoundPatchAdapter(SoundPatchHost host) : host_(std::move(host)) {}
    bool supports(Kind k, std::string_view target) const noexcept override {
        try { return k == Kind::Sound && parseSoundAddress(target).has_value(); } catch (...) { return false; }
    }
    std::unique_ptr<PreparedPatch> prepare(const Envelope& e, std::span<const std::uint8_t> payload) override {
        const auto name = parseSoundAddress(e.target);
        auto files = parseSoundPacket(payload);
        if (!name || !files || !host_.exists || !host_.decode || !host_.current || !host_.replace || !host_.exists(*name))
            return nullptr;
        SoundClips clips;
        for (const auto& f : *files) {
            auto c = host_.decode(f);
            if (!c) return nullptr;
            clips.push_back(std::move(c));
        }
        return std::make_unique<PreparedSoundPatch>(host_, *name, std::move(clips));
    }

private:
    SoundPatchHost host_;
};

} // namespace aiverse::livepatch
