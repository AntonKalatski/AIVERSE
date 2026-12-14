// Splat scans in the game client: see ClientSplats.h.
#include "ClientSplats.h"
#include "engine/platform/Platform.h"
#include "engine/render/splat/SplatComponents.h"
#include "engine/view/game/GameView.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace aiverse::client {

using namespace render::splat;

namespace {
std::shared_ptr<const SplatImportResult> loadScan(const std::string& path) {
    auto r = std::make_shared<SplatImportResult>();
    std::string bytes;
    if (!platform::readContentFile(path, bytes)) {
        r->error = "cannot read the scan file";
        return r;
    }
    *r = importSplats(path, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
    return r;
}
} // namespace

ClientSplats::Asset& ClientSplats::asset(const std::string& path) {
    auto it = assets_.find(path);
    if (it != assets_.end()) return it->second;
    Asset& a = assets_[path];
#if defined(__EMSCRIPTEN__)
    std::promise<std::shared_ptr<const SplatImportResult>> done;   // no worker threads in the web build
    done.set_value(loadScan(path));
    a.pending = done.get_future().share();
#else
    a.pending = std::async(std::launch::async, loadScan, path).share();
#endif
    return a;
}

void ClientSplats::update(World& world, const std::vector<game::SceneObject>& objects, render::Renderer3D& r,
                          gfx::Device* device) {
    if (!device) return;
    if (!world.countExisting<SplatScene>()) {
        if (!entities_.empty()) shutdown();
        return;
    }
    if (device_ != device) {
        shutdown();
        device_ = device;
        initFailed_ = !renderer_.init(*device);
        if (initFailed_) std::fprintf(stderr, "[splats] renderer unavailable: %s\n", renderer_.lastError().c_str());
    }
    if (initFailed_) return;
    std::unordered_map<uint64_t, const game::SceneObject*> byEntity;
    for (const auto& o : objects)
        if (o.entity.valid()) byEntity[o.entity.packed()] = &o;
    std::vector<uint64_t> seen;
    world.each<SplatScene>([&](Entity e, SplatScene& s) {
        const uint64_t key = e.packed();
        seen.push_back(key);
        Instance& in = entities_[key];
        if (in.path != s.path) {
            if (in.uploaded) renderer_.release(in.draw);
            in = Instance{};
            in.path = s.path;
        }
        if (!s.visible) return;
        Asset& a = asset(s.path);
        if (!a.result) {
            if (a.pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            a.result = a.pending.get();
        }
        if (!a.result->ok) {
            if (!a.reported) std::fprintf(stderr, "[splats] %s: %s\n", s.path.c_str(), a.result->error.c_str());
            a.reported = true;
            return;
        }
        if (!in.uploaded) {
            in.uploaded = renderer_.upload(in.draw, a.result->cloud, false, a.result->chunks.empty() ? nullptr : &a.result->chunks);
            if (!in.uploaded) {
                std::fprintf(stderr, "[splats] %s: %s\n", s.path.c_str(), renderer_.lastError().c_str());
                return;
            }
        }
        render::mat4 frame;   // entity frame: its position and authored yaw (models face +X: yaw - 90 degrees)
        if (const auto it = byEntity.find(key); it != byEntity.end()) {
            const game::SceneObject& o = *it->second;
            frame = render::mat4::translate(o.pos) * render::mat4::rotateY(std::atan2(-o.facing.z, o.facing.x) - 1.5707963f);
        }
        renderer_.setLodBias(float(s.lodBiasPermille) / 1000.0f);
        drawSplats(r, renderer_, in.draw, frame * splatSceneLocal(s));
    });
    std::sort(seen.begin(), seen.end());
    for (auto it = entities_.begin(); it != entities_.end();) {
        if (!std::binary_search(seen.begin(), seen.end(), it->first)) {
            if (it->second.uploaded) renderer_.release(it->second.draw);
            it = entities_.erase(it);
        } else ++it;
    }
}

void ClientSplats::shutdown() {
    for (auto& [key, in] : entities_)
        if (in.uploaded) renderer_.release(in.draw);
    entities_.clear();
    renderer_.shutdown();
    device_ = nullptr;
    initFailed_ = false;
}

} // namespace aiverse::client
