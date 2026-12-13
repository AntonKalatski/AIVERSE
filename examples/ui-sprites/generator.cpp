// The page copies imageBytes() immediately after each successful call.
// Keep the active control independent from the gallery and thumbnail requests.
#include "tools/art2d/UiSprites.h"
#include "engine/data/Checksums.h"
#include <emscripten/emscripten.h>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace {
using namespace aiverse;
struct Part {
    std::string filename;
    branding::Image pixels;
    std::string png;

    const std::string& encoded() {
        if (png.empty()) {
            png = branding::encodePng(pixels);
            if (png.empty()) throw std::runtime_error("Cannot encode component part");
            pixels = {};
        }
        return png;
    }
};
struct Preview {
    std::string png, manifest, stylesheet, archive;
    Part patch;
    std::vector<Part> parts;
    bool control = false;
};
Preview current;
std::string galleryPng;
std::string_view output;

int expose(std::string_view data) {
    if (data.size() > size_t(std::numeric_limits<int>::max())) return 0;
    output = data;
    return int(data.size());
}

int generate(uint32_t seed, int scale, const char* accent, const char* style,
             bool expanded, int variant, const char* options) {
    output = {};
    current = {};
    try {
        art2d::UiRecipe recipe;
        recipe.style = style;
        recipe.scale = scale;
        recipe.accent = accent;
        recipe.expanded = expanded;
        if (recipe.style == "illustrated" || recipe.style == "auto") recipe.seed = seed;
        if (recipe.style == "illustrated") recipe.variant = variant;
        if (options) {
            recipe.component = Json::parse(options);
            if (!recipe.component.isObject()) return 0;
        }
        auto sheet = art2d::bakeUiSprites(recipe);
        current.png = branding::encodePng(sheet.image);
        if (current.png.empty()) return 0;
        current.manifest = sheet.manifest.dump(2) + "\n";
        current.stylesheet = std::move(sheet.rcss);
        if (options) {
            const auto& parts = sheet.manifest["parts"].members();
            if (parts.size() != sheet.parts.size()) return 0;
            current.parts.resize(parts.size());
            for (const auto& [key, entry] : parts) {
                const auto index = size_t(entry.getInt("index", -1));
                const auto name = entry.getStr("file");
                if (index >= sheet.parts.size() || name.empty() || name.size() > 255 ||
                    name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") != std::string::npos ||
                    name == "." || name == ".." || !current.parts[index].filename.empty()) return 0;
                current.parts[index] = {name, std::move(sheet.parts[index]), {}};
            }
            if (sheet.patch.width > 0) current.patch = {"patch.png", std::move(sheet.patch), {}};
            current.control = true;
        }
        return expose(current.png);
    } catch (...) {
        current = {};
        return 0;
    }
}

// GPU-TWIN: exempt — bounded offline file packaging. PNG data is already
// compressed. Store it verbatim in a deterministic ZIP32 with no host metadata.
void put16(std::string& dst, uint16_t n) {
    dst.push_back(char(n & 255));
    dst.push_back(char(n >> 8));
}
void put32(std::string& dst, uint32_t n) {
    put16(dst, uint16_t(n));
    put16(dst, uint16_t(n >> 16));
}

std::string pack(Preview& preview) {
    using File = std::pair<std::string_view, std::string_view>;
    std::vector<File> files{{"sprites.png", preview.png}, {"sprites.rcss", preview.stylesheet},
                            {"sprites.json", preview.manifest}};
    if (!preview.patch.filename.empty()) files.emplace_back(preview.patch.filename, preview.patch.encoded());
    for (auto& item : preview.parts) files.emplace_back(item.filename, item.encoded());
    uint64_t size = 22;
    for (auto [name, data] : files) size += 76ull + 2 * name.size() + data.size();
    if (files.size() >= 65535 || size > std::numeric_limits<int>::max()) return {};

    std::string zip, directory;
    zip.reserve(size_t(size));
    for (auto [name, data] : files) {
        const auto offset = uint32_t(zip.size());
        const auto checksum = aiverse::data::crc32(data);
        put32(zip, 0x04034b50);
        put32(directory, 0x02014b50);
        put16(directory, 20);
        for (auto* record : {&zip, &directory}) {
            put16(*record, 20);
            put16(*record, 0); // flags
            put16(*record, 0); // STORE
            put16(*record, 0);
            put16(*record, 33); // 1980-01-01
            put32(*record, checksum);
            put32(*record, uint32_t(data.size()));
            put32(*record, uint32_t(data.size()));
            put16(*record, uint16_t(name.size()));
            put16(*record, 0); // no extra fields
        }
        zip.append(name);
        zip.append(data);
        directory.append(10, '\0'); // no comment, disk number or attributes
        put32(directory, offset);
        directory.append(name);
    }
    const auto offset = uint32_t(zip.size());
    zip.append(directory);
    put32(zip, 0x06054b50);
    put32(zip, 0);
    put16(zip, uint16_t(files.size()));
    put16(zip, uint16_t(files.size()));
    put32(zip, uint32_t(directory.size()));
    put32(zip, offset);
    put16(zip, 0);
    return zip;
}
} // namespace

extern "C" {
EMSCRIPTEN_KEEPALIVE int bake(uint32_t seed, int scale, const char* accent, const char* style, int expanded, int variant) {
    return generate(seed, scale, accent, style, expanded != 0, variant, nullptr);
}
EMSCRIPTEN_KEEPALIVE int component(uint32_t seed, int scale, const char* accent, const char* style, int variant,
                                  const char* options) {
    return generate(seed, scale, accent, style, false, variant, options);
}
EMSCRIPTEN_KEEPALIVE int gallery() {
    try {
        if (galleryPng.empty()) galleryPng = aiverse::branding::encodePng(aiverse::art2d::bakeUiIllustratedGallery());
        return expose(galleryPng);
    } catch (...) { return 0; }
}
EMSCRIPTEN_KEEPALIVE int part(int index) {
    if (!current.control || index < 0 || size_t(index) >= current.parts.size()) return 0;
    try {
        return expose(current.parts[index].encoded());
    } catch (...) { return 0; }
}
EMSCRIPTEN_KEEPALIVE int bundle() {
    if (!current.control) return 0;
    try {
        if (current.archive.empty()) current.archive = pack(current);
        return expose(current.archive);
    } catch (...) { return 0; }
}
EMSCRIPTEN_KEEPALIVE const char* imageBytes() { return output.data(); }
EMSCRIPTEN_KEEPALIVE const char* metadata() { return current.manifest.c_str(); }
EMSCRIPTEN_KEEPALIVE const char* styles() { return current.stylesheet.c_str(); }
}
