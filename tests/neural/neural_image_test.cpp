// SYNAPSE N5: tiled image upscaler. tests/neural/fixtures/upscale_x2.onnx was trained by
// tools/neural/train_upscaler.py on 14 engine render frames from docs/devlog/media (24 features, 7000 steps); the check image
// tests/neural/fixtures/meadow_192x128.ppm (a crop of the TerraWeave meadow frame) was not in the training set.
// Checks: the x2 network beats bilinear on the held-out image, tiling with a halo gives the same picture as one tile,
// and the GPU path is covered by the kernel twins (compute_gpu_*). `neural_image_test <fixtures> <out dir>` also
// writes the low-res input, bilinear and network results as PPM.
#include "engine/neural/NeuralImage.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

using namespace aiverse::neural;

static void check(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
}

static ImageRGBA8 boxDown(const ImageRGBA8& in) {
    ImageRGBA8 out;
    out.width = in.width / 2;
    out.height = in.height / 2;
    out.pixels.resize(size_t(out.width) * out.height * 4);
    for (uint32_t y = 0; y < out.height; ++y)
        for (uint32_t x = 0; x < out.width; ++x)
            for (int c = 0; c < 4; ++c) {
                int s = 0;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx) s += in.pixels[((size_t(2 * y + dy)) * in.width + 2 * x + dx) * 4 + c];
                out.pixels[(size_t(y) * out.width + x) * 4 + c] = uint8_t((s + 2) / 4);
            }
    return out;
}

int main(int argc, char** argv) {
    try {
        const std::string dir = argc > 1 ? argv[1] : "tests/neural/fixtures";
        std::ifstream f(dir + "/meadow_192x128.ppm", std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
        ImageRGBA8 hr;
        check(readPpm(bytes, hr) && hr.width == 192 && hr.height == 128, "read PPM fixture");
        const ImageRGBA8 lr = boxDown(hr);
        std::string err;

        ImageFilterOptions tiled;
        tiled.tile = 40;
        tiled.halo = 6;
        NeuralImageFilter net;
        check(net.loadFile(dir + "/upscale_x2.onnx", tiled, err), "load: " + err);
        check(net.scale() == 2, "scale 2 expected");
        ImageRGBA8 up;
        check(net.apply(lr, up, err), "apply: " + err);
        check(up.width == 192 && up.height == 128, "output size");
        check(net.tilesRun() == 3 * 2, "tiles " + std::to_string(net.tilesRun()));

        ImageFilterOptions whole;
        whole.tile = 96;
        whole.halo = 6;
        NeuralImageFilter one;
        check(one.loadFile(dir + "/upscale_x2.onnx", whole, err), "load: " + err);
        ImageRGBA8 upOne;
        check(one.apply(lr, upOne, err), "apply: " + err);
        const double tileAgreement = psnrRgb(up, upOne);

        const ImageRGBA8 bil = resizeBilinear(lr, 192, 128);
        const double pNet = psnrRgb(up, hr), pBil = psnrRgb(bil, hr);
        std::printf("x2 upscale of a held-out frame: network %.2f dB, bilinear %.2f dB (+%.2f dB); tiled vs one tile %.1f dB\n",
                    pNet, pBil, pNet - pBil, tileAgreement);
        check(pNet > pBil + 0.5, "network does not beat bilinear by 0.5 dB");
        check(tileAgreement > 50.0, "tiles do not agree with one tile");
        if (argc > 2) {
            for (auto [name, im] : {std::pair<const char*, const ImageRGBA8*>{"lowres", &lr}, {"bilinear", &bil}, {"neural", &up}}) {
                const auto b = writePpm(*im);
                std::ofstream(std::string(argv[2]) + "/" + name + ".ppm", std::ios::binary).write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
            }
        }
        std::cout << "SYNAPSE neural image test PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "SYNAPSE neural image test FAIL: " << e.what() << "\n";
        return 1;
    }
}
