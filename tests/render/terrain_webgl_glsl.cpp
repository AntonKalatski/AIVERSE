// GLSL of every terrain shader variant exactly as the GL / WebGL2 backend
// compiles it (GfxGL.cpp compileStart: #version + precision line, host
// prelude, colorShaderPrefix, then the variant #defines of
// GameTerrainRender::pipeline / stageFrame and kTerrainVS / kTerrainFS),
// plus the TerraWeave clipmap fragments that share the stochastic tiling
// kernel.
//
//   aiverse_terrain_webgl_glsl            CPU check, no compiler needed: no
//       GLSL ES 3.00 reserved word is used as an identifier and no "__"
//       identifier exists (ANGLE / SwiftShader / WebGL2 reject the program;
//       2026-12-05 "patch" in StochasticTileSampling.h failed every tier).
//   aiverse_terrain_webgl_glsl --dump DIR writes <variant>.vert / .frag and
//       manifest.txt (one "<variant> <stages>" line) for
//       check_terrain_webgl_glsl.py, which compiles and links each pair with
//       glslangValidator (ES 300 and desktop 330).
#include "engine/gfx/ColorSpace.h"
#include "engine/render/GeometryClipmapPbrShaders.h"
#include "engine/render/GeometryClipmapVirtualShaders.h"
#include "tests/render/TerrainGlslVariants.h"
#include <cctype>
#include <cstdio>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace {

struct Variant {
    std::string name;
    std::string vertex;     // empty: fragment-only check
    std::string fragment;
};

std::string versionLine(bool es) {
    // Same text as GfxGL.cpp compileStart.
    return es ? "#version 300 es\nprecision highp float;\nprecision highp int;\n" : "#version 330 core\n";
}

std::vector<Variant> variants() {
    std::vector<Variant> out;
    using aiverse::gfx::colorShaderPrefix;
    namespace rs = aiverse::render::shaders;
    for (const TerrainGlslBody& b : terrainGlslBodies(TerrainGlslTarget::GLES3))
        out.push_back({"es300-" + b.name, versionLine(true) + colorShaderPrefix(false, b.linear) + b.vertex,
                       versionLine(true) + colorShaderPrefix(false, b.linear) + b.fragment});
    for (const TerrainGlslBody& b : terrainGlslBodies(TerrainGlslTarget::GL33))
        out.push_back({"gl330-" + b.name, versionLine(false) + colorShaderPrefix(false, b.linear) + b.vertex,
                       versionLine(false) + colorShaderPrefix(false, b.linear) + b.fragment});
    for (int es = 0; es < 2; ++es)
    for (int transition = 0; transition < 2; ++transition) {
        const std::string head = versionLine(es) + colorShaderPrefix(false, false);
        const std::string suffix = std::string(es ? "es300" : "gl330") + (transition ? "-transition" : "");
        out.push_back({suffix + "-clipmap-pbr", "", head + rs::geometryClipmapPbrShaderSource(transition).fragment});
        out.push_back({suffix + "-clipmap-virtual", "", head + rs::geometryClipmapVirtualShaderSource(transition).fragment});
        out.push_back({suffix + "-clipmap-feedback", "",
                       head + rs::geometryClipmapVirtualShaderSource(transition, true).fragment});
    }
    return out;
}

// GLSL ES 3.00 §3.7 reserved words plus GLSL 4.x keywords that ES 3.00
// reserves (glslang es30ReservedFromGLSL). Using one as an identifier is a
// compile error on WebGL2 even though desktop GL 3.30 may accept it.
const std::set<std::string>& reservedWords() {
    static const std::set<std::string> words{
        "attribute", "varying", "coherent", "volatile", "restrict", "readonly", "writeonly", "resource",
        "atomic_uint", "noperspective", "patch", "sample", "subroutine", "common", "partition", "active",
        "asm", "class", "union", "enum", "typedef", "template", "this", "goto", "inline", "noinline",
        "public", "static", "extern", "external", "interface", "long", "short", "double", "half", "fixed",
        "unsigned", "superp", "input", "output", "hvec2", "hvec3", "hvec4", "dvec2", "dvec3", "dvec4",
        "fvec2", "fvec3", "fvec4", "sampler3DRect", "filter", "sizeof", "cast", "namespace", "using",
        "buffer", "shared", "precise", "dmat2", "dmat3", "dmat4", "image1D", "image2D", "image3D",
        "imageCube", "iimage2D", "uimage2D", "image2DArray", "sampler1D", "sampler1DShadow",
        "sampler1DArray", "sampler1DArrayShadow", "isampler1D", "usampler1D", "sampler2DRect",
        "sampler2DRectShadow", "samplerBuffer", "sampler2DMS", "isampler2DMS", "usampler2DMS",
    };
    return words;
}

// Tokens of the source with comments removed; #version / #extension lines
// skipped. Returns the line of each identifier.
struct Token { std::string text; int line; };
std::vector<Token> identifiers(const std::string& src) {
    std::vector<Token> out;
    int line = 1;
    bool lineStart = true, directive = false;
    for (size_t i = 0; i < src.size();) {
        const char c = src[i];
        if (c == '\n') { ++line; lineStart = true; directive = false; ++i; continue; }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '/') {
            while (i < src.size() && src[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) { if (src[i] == '\n') ++line; ++i; }
            i += 2;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }
        if (lineStart && c == '#') {
            const size_t end = src.find('\n', i);
            const std::string d = src.substr(i, end == std::string::npos ? std::string::npos : end - i);
            directive = d.rfind("#version", 0) == 0 || d.rfind("#extension", 0) == 0 || d.rfind("#error", 0) == 0;
        }
        lineStart = false;
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            size_t j = i;
            while (j < src.size() && (std::isalnum(static_cast<unsigned char>(src[j])) || src[j] == '_')) ++j;
            if (!directive) out.push_back({src.substr(i, j - i), line});
            i = j;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c))) {
            while (i < src.size() && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '.')) ++i;
            continue;
        }
        ++i;
    }
    return out;
}

bool checkReserved(const std::string& label, const std::string& src) {
    bool ok = true;
    std::set<std::string> reported;
    for (const Token& t : identifiers(src)) {
        const bool reserved = reservedWords().count(t.text) != 0;
        const bool underscores = t.text.find("__") != std::string::npos && t.text.rfind("__", 0) != 0;
        // Predefined macros (__VERSION__, GL_ES) are fine; "__" elsewhere is reserved.
        if (!reserved && !underscores) continue;
        if (!reported.insert(t.text).second) continue;
        std::printf("FAIL %s:%d: '%s' is reserved in GLSL ES 3.00\n", label.c_str(), t.line, t.text.c_str());
        ok = false;
    }
    return ok;
}

} // namespace

int main(int argc, char** argv) {
    const auto all = variants();
    if (argc == 3 && std::string(argv[1]) == "--dump") {
        const std::string dir = argv[2];
        std::ofstream manifest(dir + "/manifest.txt");
        for (const Variant& v : all) {
            if (!v.vertex.empty()) std::ofstream(dir + "/" + v.name + ".vert") << v.vertex;
            std::ofstream(dir + "/" + v.name + ".frag") << v.fragment;
            manifest << v.name << (v.vertex.empty() ? " frag\n" : " vert+frag\n");
        }
        if (!manifest) { std::fprintf(stderr, "cannot write %s/manifest.txt\n", dir.c_str()); return 2; }
        std::printf("dumped %zu variants\n", all.size());
        return 0;
    }
    if (argc != 1) { std::fprintf(stderr, "usage: %s [--dump DIR]\n", argv[0]); return 2; }
    bool ok = true;
    for (const Variant& v : all) {
        if (!v.vertex.empty()) ok = checkReserved(v.name + ".vert", v.vertex) && ok;
        ok = checkReserved(v.name + ".frag", v.fragment) && ok;
    }
    std::printf("%zu variants: %s\n", all.size(), ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
