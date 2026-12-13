// Pure-text half of the RHI GLSL -> Vulkan GLSL 4.50 translation (no glslang): shared by the Vulkan
// backend and the WebGPU web backend, which hashes the same final GLSL to find its offline WGSL
// (docs/webgpu.md). Moved verbatim from VkShaderCompiler.cpp.
#include "VkGlslText.h"
#include "../ColorSpace.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace aiverse::gfx::vk {
namespace {

bool identChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// Comments become spaces (newlines kept, so compiler messages keep their line numbers).
std::string stripComments(const std::string& s) {
    std::string out = s;
    for (size_t i = 0; i + 1 < out.size(); ++i) {
        if (out[i] == '/' && out[i + 1] == '/') {
            while (i < out.size() && out[i] != '\n') out[i++] = ' ';
        } else if (out[i] == '/' && out[i + 1] == '*') {
            out[i] = out[i + 1] = ' ';
            for (i += 2; i + 1 < out.size() && !(out[i] == '*' && out[i + 1] == '/'); ++i)
                if (out[i] != '\n') out[i] = ' ';
            if (i + 1 < out.size()) out[i] = out[i + 1] = ' ';
        }
    }
    return out;
}

void replaceWord(std::string& s, const char* from, const char* to) {
    const size_t n = std::strlen(from), m = std::strlen(to);
    for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p)) {
        const bool l = p == 0 || !identChar(s[p - 1]), r = p + n >= s.size() || !identChar(s[p + n]);
        if (l && r) { s.replace(p, n, to); p += m; }
        else p += n;
    }
}

size_t skipSpace(const std::string& s, size_t p) { while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p; return p; }
std::string identAt(const std::string& s, size_t p) { size_t e = p; while (e < s.size() && identChar(s[e])) ++e; return s.substr(p, e - p); }

// "tex7" -> 7; samplers with other names were never assigned a unit in GL (unit 0).
int slotOf(const std::string& name, const char* prefix) {
    const size_t n = std::strlen(prefix);
    if (name.size() <= n || name.compare(0, n, prefix) != 0) return -1;
    int v = 0;
    for (size_t i = n; i < name.size(); ++i) { if (!std::isdigit(static_cast<unsigned char>(name[i]))) return -1; v = v * 10 + (name[i] - '0'); }
    return v;
}

// layout(...) contents without set / binding entries.
std::string layoutWithoutBinding(const std::string& in) {
    std::string out, item;
    auto flush = [&] {
        size_t a = item.find_first_not_of(" \t\r\n"), b = item.find_last_not_of(" \t\r\n");
        std::string t = a == std::string::npos ? std::string() : item.substr(a, b - a + 1);
        if (!t.empty() && t.compare(0, 7, "binding") != 0 && t.compare(0, 3, "set") != 0) { if (!out.empty()) out += ", "; out += t; }
        item.clear();
    };
    for (char c : in) { if (c == ',') flush(); else item += c; }
    flush();
    return out;
}

// Gives every uniform block and sampler an explicit set 0 binding.
std::string bindResources(const std::string& src, uint32_t* shadowSlots) {
    std::string s = src, out;
    out.reserve(s.size() + 512);
    size_t copied = 0;
    for (size_t p = s.find("uniform"); p != std::string::npos; p = s.find("uniform", p + 7)) {
        if ((p > 0 && identChar(s[p - 1])) || (p + 7 < s.size() && identChar(s[p + 7]))) continue;
        size_t q = skipSpace(s, p + 7);
        std::string type = identAt(s, q);
        if (type == "lowp" || type == "mediump" || type == "highp") { q = skipSpace(s, q + type.size()); type = identAt(s, q); }
        if (type.empty()) continue;
        const size_t afterType = skipSpace(s, q + type.size());
        int binding = -1;
        bool block = false;
        if (type.find("sampler") != std::string::npos) {
            const int slot = slotOf(identAt(s, afterType), "tex");
            binding = kTextureBinding0 + (slot >= 0 && slot < kMaxTextureSlots ? slot : 0);
            if (shadowSlots && type.find("Shadow") != std::string::npos) *shadowSlots |= 1u << (binding - kTextureBinding0);
        } else if (afterType < s.size() && s[afterType] == '{') {
            const int slot = slotOf(type, "U");
            binding = slot >= 0 && slot < kUniformSlots ? slot : kUniformSlots - 1;   // other names were never bound in GL
            block = true;
        } else continue;   // loose uniforms / images: left to the compiler
        // an existing layout(...) right before "uniform"
        size_t start = p;
        std::string quals;
        size_t b = p;
        while (b > 0 && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
        if (b > 0 && s[b - 1] == ')') {
            size_t open = s.rfind('(', b - 1);
            size_t kw = open == std::string::npos ? std::string::npos : open;
            while (kw != std::string::npos && kw > 0 && std::isspace(static_cast<unsigned char>(s[kw - 1]))) --kw;
            if (open != std::string::npos && kw >= 6 && s.compare(kw - 6, 6, "layout") == 0 && (kw == 6 || !identChar(s[kw - 7]))) {
                quals = layoutWithoutBinding(s.substr(open + 1, b - 1 - open - 1));
                start = kw - 6;
            }
        }
        if (block && quals.find("std140") == std::string::npos && quals.find("std430") == std::string::npos)
            quals = quals.empty() ? "std140" : "std140, " + quals;
        out.append(s, copied, start - copied);
        out += "layout(" + (quals.empty() ? std::string() : quals + ", ") + "set = 0, binding = " + std::to_string(binding) + ") ";
        copied = p;
    }
    out.append(s, copied, std::string::npos);
    return out;
}

// void main() -> void aiverse_user_main(); a new main() calls it and remaps clip z.
std::string wrapVertexMain(const std::string& s) {
    for (size_t p = s.find("main"); p != std::string::npos; p = s.find("main", p + 4)) {
        if ((p > 0 && identChar(s[p - 1])) || (p + 4 < s.size() && identChar(s[p + 4]))) continue;
        size_t v = p;
        while (v > 0 && std::isspace(static_cast<unsigned char>(s[v - 1]))) --v;
        if (v < 4 || s.compare(v - 4, 4, "void") != 0) continue;
        if (skipSpace(s, p + 4) >= s.size() || s[skipSpace(s, p + 4)] != '(') continue;
        std::string out = s;
        out.replace(p, 4, "aiverse_user_main");
        out += "\nvoid main() {\n    aiverse_user_main();\n    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n}\n";
        return out;
    }
    return s;
}

} // namespace

std::string scaleUByte4Inputs(const std::string& body, uint32_t locations) {
    if (!locations) return body;
    std::string s = stripComments(body), scale;
    // layout(location = L) in vec4 NAME;  ->  an UNORM raw input plus a global
    // NAME the new main() fills (x 255) before the shader's own main runs.
    for (size_t p = s.find("layout"); p != std::string::npos; p = s.find("layout", p + 6)) {
        if ((p > 0 && identChar(s[p - 1])) || identChar(s[p + 6])) continue;
        size_t q = skipSpace(s, p + 6);
        if (q >= s.size() || s[q] != '(') continue;
        const size_t close = s.find(')', q);
        if (close == std::string::npos) continue;
        std::string inside = s.substr(q + 1, close - q - 1);
        inside.erase(std::remove_if(inside.begin(), inside.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)); }), inside.end());
        if (inside.rfind("location=", 0) != 0) continue;
        const int loc = std::atoi(inside.c_str() + 9);
        if (loc < 0 || loc > 31 || !(locations & (1u << loc))) continue;
        size_t r = skipSpace(s, close + 1);
        if (identAt(s, r) != "in") continue;
        r = skipSpace(s, r + 2);
        if (identAt(s, r) != "vec4") continue;
        r = skipSpace(s, r + 4);
        const std::string name = identAt(s, r);
        size_t end = skipSpace(s, r + name.size());
        if (name.empty() || end >= s.size() || s[end] != ';') continue;
        const std::string tag = "AIVERSE_UB4_SCALE_" + std::to_string(loc);
        const std::string decl = "layout(location = " + std::to_string(loc) + ") in vec4 " + name +
            "_aiverse_unorm;\nvec4 " + name + ";\n#define " + tag + " " + name + " = " + name +
            "_aiverse_unorm * 255.0;\n";
        s.replace(p, end + 1 - p, decl);
        p += decl.size() - 6;
        if (scale.find(tag) == std::string::npos)
            scale += "#ifdef " + tag + "\n    " + tag + "\n#endif\n";
    }
    if (scale.empty()) return s;
    for (size_t p = s.find("main"); p != std::string::npos; p = s.find("main", p + 4)) {
        if ((p > 0 && identChar(s[p - 1])) || (p + 4 < s.size() && identChar(s[p + 4]))) continue;
        size_t v = p;
        while (v > 0 && std::isspace(static_cast<unsigned char>(s[v - 1]))) --v;
        if (v < 4 || s.compare(v - 4, 4, "void") != 0) continue;
        if (skipSpace(s, p + 4) >= s.size() || s[skipSpace(s, p + 4)] != '(') continue;
        s.replace(p, 4, "aiverse_ub4_main");
        s += "\nvoid main() {\n" + scale + "    aiverse_ub4_main();\n}\n";
        break;
    }
    return s;
}

std::string translateGlsl(const std::string& body, bool vertex, bool linearTarget, uint32_t* shadowSlots) {
    std::string s = stripComments(body);
    replaceWord(s, "gl_VertexID", "gl_VertexIndex");
    replaceWord(s, "gl_InstanceID", "gl_InstanceIndex");
    s = bindResources(s, shadowSlots);
    if (vertex) s = wrapVertexMain(s);
    return "#version 450\n#define AIVERSE_VULKAN 1\n" + colorShaderPrefix(false, linearTarget) + s;
}

uint64_t glslTextHash(const std::string& glsl) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : glsl) { h ^= c; h *= 1099511628211ull; }
    return h;
}

} // namespace aiverse::gfx::vk
