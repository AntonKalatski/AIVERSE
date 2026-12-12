// Stage G3 engine frame: a splat scan drawn through Renderer3D (drawSplats -> drawCustom) with an
// ordinary mesh in front of it, in the LDR pass and in the HDR (PRISMA) pass. Checks that the mesh
// occludes the scan through the depth test, that the scan shows around it with its own colours in
// both colour paths, and writes captures when AIVERSE_SPLAT_CAPTURE is set.
#pragma once
#include "splat_gpu_fixture.h"
#include "engine/render/Prisma.h"
#include "engine/render/splat/SplatRenderer3D.h"

#include <memory>

namespace aiverse::render::splat::test {

inline void runScene(gfx::Device& d) {
    constexpr int W = 480, H = 320;
    Renderer3D renderer;
    if (!renderer.init(d)) { std::cout << "SKIP splat scene: Renderer3D init failed\n"; return; }
    renderer.setShadowQuality(ShadowQuality::Off);
    renderer.lights.setQuality(LightQuality::Off);
    renderer.lighting.fogDensity = 0;
    renderer.lighting.tonemap = false;
    SplatRenderer sr;
    require(sr.init(d), "splat renderer: " + sr.lastError(), d);
    const SplatCloud cloud = makeScanCloud();
    SplatDrawInstance inst;
    require(sr.upload(inst, cloud), "upload splat cloud: " + sr.lastError(), d);

    // An unlit red box between the camera and the sphere, standing on the ground.
    MeshBuilder box;
    box.box({0.0f, 0.0f, 0.0f}, {0.7f, 0.7f, 0.7f});
    Material material;
    material.shading = ShadingModel::Unlit; material.vertexColors = false; material.castShadow = false;
    material.baseColor = {0.9f, 0.08f, 0.05f, 1.0f};
    std::unique_ptr<Model> model = modelFromParts("box", {{"box", &box, material, {}}});
    require(uploadModel(d, *model), "box upload", d);

    Camera3D cam;
    cam.target = {0.0f, 1.0f, 0.0f};
    cam.fovY = 0.9f; cam.zNear = 0.1f; cam.zFar = 100.0f;
    cam.distance = 6.5f; cam.yaw = 0.7f; cam.pitch = 0.35f;
    const float3 toEye = normalize(cam.eye() - cam.target);
    const float3 boxAt = cam.target + toEye * 2.4f + float3{0.0f, -0.2f, 0.0f};

    gfx::TextureDesc cd{};
    cd.width = W; cd.height = H; cd.renderTarget = true; cd.filter = gfx::Filter::Nearest; cd.label = "splat scene colour";
    gfx::TextureDesc dd = cd;
    dd.format = gfx::PixelFormat::Depth; dd.label = "splat scene depth";
    const gfx::TextureHandle colour = d.createTexture(cd), depth = d.createTexture(dd);
    require(colour.valid() && depth.valid(), "scene targets", d);
    const char* captureDir = std::getenv("AIVERSE_SPLAT_CAPTURE");

    Prisma post;
    const bool hdrAvailable = post.init(d);
    for (int hdr = 0; hdr < (hdrAvailable ? 2 : 1); ++hdr) {
        if (hdr) {
            PrismaSettings settings; settings.hdr = HdrMode::On;
            post.setSettings(settings); post.setQuality(PrismaQuality::High);
        }
        std::vector<uint8_t> pixels;
        bool done = false, splatsQueued = false;
        for (int frame = 0; frame < 3; ++frame) {   // later frames: pipelines compiled, readback of the last
            d.beginFrame(W, H);
            renderer.beginScene(cam, W, H);
            ModelDraw draw; draw.model = model.get(); draw.world = mat4::translate(boxAt);
            renderer.drawModel(draw);
            splatsQueued = drawSplats(renderer, sr, inst, mat4::rotateY(0.3f));
            gfx::PassDesc pass{};
            pass.colorTarget = colour; pass.depthTarget = depth;
            pass.clearColor[0] = pass.clearColor[1] = pass.clearColor[2] = 0.15f; pass.clearColor[3] = 1.0f;
            renderer.render(pass, hdr ? &post : nullptr);
            if (hdr) renderer.resolvePrisma();
            d.endPass();
            if (frame == 2)
                require(d.readTextureAsync(colour, gfx::TextureReadbackDesc{}, [&](gfx::TextureReadbackResult r) {
                            pixels = std::move(r.pixels); done = true; }),
                        "scene readback request", d);
            d.endFrame();
        }
        for (int i = 0; i < 8 && !done; ++i) {
            require(d.waitForSubmittedGpuWork(), "GPU completion", d);
            d.beginFrame(8, 8); d.endFrame();
        }
        require(splatsQueued, "splats queued into the frame: " + sr.lastError(), d);
        require(done && pixels.size() == size_t(W) * size_t(H) * 4u, "scene readback delivered", d);
        if (hdr) require(post.linearScene(), "HDR scene path active", d);

        // Pixels: project the box centre and the top of the sphere (outside the box) with the frame's view.
        const SplatDrawView v = splatDrawView(renderer);
        auto pixelAt = [&](float3 world, int& x, int& y) {
            const float4 c = v.proj * (v.view * float4{world.x, world.y, world.z, 1.0f});
            x = int((c.x / c.w * 0.5f + 0.5f) * float(W));
            y = int((0.5f - c.y / c.w * 0.5f) * float(H));   // readback rows are top-down
        };
        auto rgbAt = [&](int x, int y, int k) { return int(pixels[(size_t(y) * size_t(W) + size_t(x)) * 4u + size_t(k)]); };
        int bx, by, sx, sy;
        pixelAt(boxAt, bx, by);
        pixelAt(float3{0.0f, 2.42f, 0.0f}, sx, sy);   // sphere top (centre 1.3 + radius 1.2, splats slightly inside)
        sy += 3;
        char line[240];
        std::snprintf(line, sizeof line, "splat scene %s: box px (%d,%d) rgb %d %d %d; sphere-top px (%d,%d) rgb %d %d %d",
                      hdr ? "HDR" : "LDR", bx, by, rgbAt(bx, by, 0), rgbAt(bx, by, 1), rgbAt(bx, by, 2), sx, sy,
                      rgbAt(sx, sy, 0), rgbAt(sx, sy, 1), rgbAt(sx, sy, 2));
        std::cout << line << '\n';
        require(rgbAt(bx, by, 0) > 200 && rgbAt(bx, by, 1) < 120 && rgbAt(bx, by, 2) < 120,
                "the mesh in front occludes the scan (box stays red)", d);
        require(rgbAt(sx, sy, 1) > rgbAt(sx, sy, 0) + 40 && rgbAt(sx, sy, 1) > rgbAt(sx, sy, 2) + 40,
                "the scan shows its own colour around the mesh (sphere top is green)", d);
        if (captureDir) {
            std::filesystem::create_directories(captureDir);
            cameraWritePngRgba8(std::string(captureDir) + (hdr ? "/splat-scene-hdr.png" : "/splat-scene-ldr.png"), W, H, pixels);
        }
    }
    sr.release(inst);
    sr.shutdown();
    d.destroyTexture(colour); d.destroyTexture(depth);
    std::cout << "splat scene frame PASS\n";
}

} // namespace aiverse::render::splat::test
