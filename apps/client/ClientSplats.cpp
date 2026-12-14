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

const SystemAccess& ClientSplats::retireAccess() {
    static const SystemAccess a = SystemAccess::named("client.splats.retire")
        .read<SplatScene>().write<SplatViewSource, SplatViewGpu>().changesStructure().stage("presentation.collect");
    return a;
}

const SystemAccess& ClientSplats::spawnAccess() {
    static const SystemAccess a = SystemAccess::named("client.splats.spawn")
        .read<SplatScene>().write<SplatViewSource, SplatViewGpu>().changesStructure().stage("presentation.collect");
    return a;
}

const SystemAccess& ClientSplats::drawAccess() {
    static const SystemAccess a = SystemAccess::named("client.splats.draw")
        .read<SplatScene, SplatViewSource>().write<SplatViewGpu>().hasOrderedEffects().stage("presentation.draw");
    return a;
}

// Runs one presentation system. Debug builds audit the presentation World: every component the system touched
// mutably must be in its declaration (the simulation World is only read through const access).
template <class Fn> void ClientSplats::runSystem(const SystemAccess& access, Fn&& fn) {
#if !defined(NDEBUG)
    WorldAccessAudit audit;
    view_.setAccessAudit(&audit);
    fn();
    view_.setAccessAudit(nullptr);
    for (const uint32_t id : audit.components)
        if (!access.mayWrite(id) && !auditReported_) {
            std::fprintf(stderr, "[splats] system %s changed %s outside its declaration\n", access.name.c_str(),
                         AccessTypeNames::name(id).c_str());
            auditReported_ = true;
        }
#else
    (void)access;
    fn();
#endif
}

// Drops the GPU draw of presentation entities whose scene entity is gone, lost its SplatScene or shows another scan.
void ClientSplats::retireSystem(const World& world) {
    std::vector<Entity> gone;
    view_.eachExistingConst<SplatViewSource>([&](Entity v, const SplatViewSource& src) {
        const SplatScene* s = world.tryGetConst<SplatScene>(src.scene);
        if (!s || s->path != src.path) gone.push_back(v);
    });
    for (const Entity v : gone) {
        if (SplatViewGpu* gpu = view_.tryGet<SplatViewGpu>(v); gpu && gpu->uploaded) renderer_.release(gpu->draw);
        view_.destroy(v);
    }
}

// One presentation entity per SplatScene entity without one. The join is a frame-local sorted list built from the
// SplatViewSource components (no lasting index beside the World).
void ClientSplats::spawnSystem(const World& world) {
    std::vector<uint64_t> shown;
    view_.eachExistingConst<SplatViewSource>([&](Entity, const SplatViewSource& src) { shown.push_back(src.scene.packed()); });
    std::sort(shown.begin(), shown.end());
    world.eachExistingConst<SplatScene>([&](Entity e, const SplatScene& s) {
        if (std::binary_search(shown.begin(), shown.end(), e.packed())) return;
        const Entity v = view_.create();
        view_.add<SplatViewSource>(v, SplatViewSource{e, s.path});
        view_.add<SplatViewGpu>(v);
    });
}

void ClientSplats::drawSystem(const World& world, const std::vector<game::SceneObject>& objects,
                              render::Renderer3D& r) {
    std::vector<std::pair<uint64_t, const game::SceneObject*>> frames;   // frame-local join on entity
    frames.reserve(objects.size());
    for (const auto& o : objects)
        if (o.entity.valid()) frames.emplace_back(o.entity.packed(), &o);
    std::sort(frames.begin(), frames.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    view_.eachExistingConst<SplatViewSource>([&](Entity v, const SplatViewSource& src) {
        const SplatScene* s = world.tryGetConst<SplatScene>(src.scene);
        if (!s || !s->visible) return;
        Asset& a = asset(s->path);
        if (!a.result) {
            if (a.pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            a.result = a.pending.get();
        }
        if (!a.result->ok) {
            if (!a.reported) std::fprintf(stderr, "[splats] %s: %s\n", s->path.c_str(), a.result->error.c_str());
            a.reported = true;
            return;
        }
        SplatViewGpu* gpu = view_.tryGet<SplatViewGpu>(v);
        if (!gpu) return;
        if (!gpu->uploaded) {
            gpu->uploaded = renderer_.upload(gpu->draw, a.result->cloud, false,
                                             a.result->chunks.empty() ? nullptr : &a.result->chunks);
            if (!gpu->uploaded) {
                std::fprintf(stderr, "[splats] %s: %s\n", s->path.c_str(), renderer_.lastError().c_str());
                return;
            }
        }
        render::mat4 frame;   // entity frame: its position and authored yaw (models face +X: yaw - 90 degrees)
        const uint64_t key = src.scene.packed();
        const auto it = std::lower_bound(frames.begin(), frames.end(), key,
                                         [](const auto& f, uint64_t k) { return f.first < k; });
        if (it != frames.end() && it->first == key) {
            const game::SceneObject& o = *it->second;
            frame = render::mat4::translate(o.pos) * render::mat4::rotateY(std::atan2(-o.facing.z, o.facing.x) - 1.5707963f);
        }
        renderer_.setLodBias(float(s->lodBiasPermille) / 1000.0f);
        drawSplats(r, renderer_, gpu->draw, frame * splatSceneLocal(*s));
    });
}

void ClientSplats::update(const World& world, const std::vector<game::SceneObject>& objects, render::Renderer3D& r,
                          gfx::Device* device) {
    if (!device) return;
    if (!world.countExisting<SplatScene>()) {
        if (view_.countExisting<SplatViewSource>()) shutdown();
        return;
    }
    if (device_ != device) {
        shutdown();
        device_ = device;
        initFailed_ = !renderer_.init(*device);
        if (initFailed_) std::fprintf(stderr, "[splats] renderer unavailable: %s\n", renderer_.lastError().c_str());
    }
    if (initFailed_) return;
    runSystem(retireAccess(), [&] { retireSystem(world); });
    runSystem(spawnAccess(), [&] { spawnSystem(world); });
    runSystem(drawAccess(), [&] { drawSystem(world, objects, r); });
}

void ClientSplats::releaseAll() {
    view_.eachExisting<SplatViewGpu>([&](Entity, SplatViewGpu& gpu) {
        if (gpu.uploaded) renderer_.release(gpu.draw);
    });
    view_.clear();
}

void ClientSplats::shutdown() {
    releaseAll();
    renderer_.shutdown();
    device_ = nullptr;
    initFailed_ = false;
}

} // namespace aiverse::client
