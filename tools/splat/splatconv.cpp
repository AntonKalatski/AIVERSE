// splatconv: converts a Gaussian splat scan (.ply, .splat, .spz, .aspl) into the engine's .aspl format
// (engine axes, chunk draw order, quantised, zstd), see docs/splats.md.
//
//   splatconv <scan> [out.aspl] [--no-compress] [--max-sh N] [--json]
//
// Default output: the input path with its extension replaced by .aspl.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "engine/render/splat/SplatAspl.h"

using namespace aiverse::render::splat;

namespace {
int usage() {
    std::fprintf(stderr, "usage: splatconv <scan.ply|.splat|.spz|.aspl> [out.aspl] [--no-compress] [--max-sh N] [--json]\n");
    return 2;
}
std::string jsonEscape(const std::string& s) {
    std::string o;
    for (char ch : s) {
        if (ch == '"' || ch == '\\') o += '\\';
        if (static_cast<unsigned char>(ch) < 0x20) continue;
        o += ch;
    }
    return o;
}
} // namespace

int main(int argc, char** argv) {
    std::string in, out;
    bool compress = true, json = false;
    int maxSh = kMaxShDegree;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--no-compress") compress = false;
        else if (a == "--json") json = true;
        else if (a == "--max-sh" && i + 1 < argc) maxSh = std::atoi(argv[++i]);
        else if (!a.empty() && a[0] == '-') return usage();
        else if (in.empty()) in = a;
        else if (out.empty()) out = a;
        else return usage();
    }
    if (in.empty()) return usage();
    if (out.empty()) {
        const size_t dot = in.find_last_of('.'), slash = in.find_last_of("/\\");
        out = (dot != std::string::npos && (slash == std::string::npos || dot > slash) ? in.substr(0, dot) : in) + ".aspl";
    }
    std::ifstream f(in, std::ios::binary);
    if (!f) { std::fprintf(stderr, "splatconv: cannot read the input file\n"); return 1; }
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    SplatImportOptions options;
    options.maxShDegree = maxSh;
    const SplatImportResult r = importSplats(in, bytes, options);
    if (!r.ok) { std::fprintf(stderr, "splatconv: %s\n", r.error.c_str()); return 1; }
    std::vector<uint8_t> aspl;
    std::string error;
    SplatAsplWriteOptions wo;
    wo.compress = compress;
    if (!writeSplatAspl(r.cloud, aspl, &error, wo)) { std::fprintf(stderr, "splatconv: %s\n", error.c_str()); return 1; }
    std::ofstream o(out, std::ios::binary | std::ios::trunc);
    o.write(reinterpret_cast<const char*>(aspl.data()), std::streamsize(aspl.size()));
    if (!o) { std::fprintf(stderr, "splatconv: cannot write the output file\n"); return 1; }
    const bool compressed = compress && splatAsplCanCompress();
    if (json) {
        std::printf("{\"source\":\"%s\",\"splats\":%u,\"dropped\":%u,\"shDegree\":%u,\"inputBytes\":%zu,\"outputBytes\":%zu,"
                    "\"compressed\":%s,\"warnings\":[",
                    splatFormatName(r.format), r.cloud.count, r.dropped, unsigned(r.cloud.shDegree), bytes.size(), aspl.size(),
                    compressed ? "true" : "false");
        for (size_t i = 0; i < r.warnings.size(); ++i) std::printf("%s\"%s\"", i ? "," : "", jsonEscape(r.warnings[i]).c_str());
        std::printf("]}\n");
    } else {
        std::printf("%s: %u splats (SH degree %u), %zu -> %zu bytes (%.1fx)%s\n", splatFormatName(r.format), r.cloud.count,
                    unsigned(r.cloud.shDegree), bytes.size(), aspl.size(), double(bytes.size()) / double(aspl.size()),
                    compressed ? ", zstd" : "");
        for (const auto& w : r.warnings) std::printf("warning: %s\n", w.c_str());
    }
    return 0;
}
