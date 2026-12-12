// Modeling library M7: every example model script (examples/modeling/scripts/*.lua) runs, builds, rests on y = 0,
// has no floating or tiny parts (describeModel) and gives the same document twice.
#include <aiverselib/modeling/Modeling.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <sstream>
using namespace aiverse;
using namespace aiverse::modeling;
namespace aiverse::platform {
bool readContentFile(const std::string &, std::string &) { return false; }
} // namespace aiverse::platform
int main(int argc, char **argv) {
    if (argc < 2) {
        std::cerr << "usage: aiverse_modeling_examples_tests <scripts-dir>\n";
        return 2;
    }
    std::vector<std::filesystem::path> files;
    for (auto &e : std::filesystem::directory_iterator(argv[1]))
        if (e.path().extension() == ".lua") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    int failures = 0;
    for (auto &f : files) {
        const std::string name = f.stem().string();
        try {
            std::ifstream in(f, std::ios::binary);
            std::stringstream text;
            text << in.rdbuf();
            const auto doc = runModelingScript(text.str());
            if (runModelingScript(text.str()).dump(-1) != doc.dump(-1)) throw std::runtime_error("not deterministic");
            const auto built = build(doc);
            const auto d = describeModel(*built.model);
            std::string problems;
            for (auto &w : d["warnings"].items()) problems += "\n    " + w.str();
            if (!problems.empty()) throw std::runtime_error("describe warnings:" + problems);
            // Optional review dump: world-space triangles with base colours (tools only, not part of the check).
            if (const char *dir = std::getenv("AIVERSE_MODELING_DUMP_DIR")) {
                std::ofstream glb(std::filesystem::path(dir) / (name + ".glb"), std::ios::binary);
                const auto bytes = exportGlb(*built.model);
                glb.write(bytes.data(), std::streamsize(bytes.size()));
                std::ofstream out(std::filesystem::path(dir) / (name + ".tris"), std::ios::binary);
                const auto &m = *built.model;
                for (size_t i = 0; i < m.nodes.size(); ++i) {
                    if (m.nodes[i].mesh < 0) continue;
                    for (auto &p : m.meshes[size_t(m.nodes[i].mesh)].primitives) {
                        const auto c = p.material >= 0 ? m.materials[size_t(p.material)].baseColor : float4{1, 1, 1, 1};
                        for (uint32_t j = 0; j + 2 < p.indexCount; j += 3) {
                            float v[12];
                            for (int k = 0; k < 3; ++k) {
                                const auto q = m.bindWorld[i].transformPoint(m.vertices[m.indices[p.firstIndex + j + k]].pos);
                                v[k * 3] = q.x, v[k * 3 + 1] = q.y, v[k * 3 + 2] = q.z;
                            }
                            v[9] = c.x, v[10] = c.y, v[11] = c.z;
                            out.write(reinterpret_cast<const char *>(v), sizeof v);
                        }
                    }
                }
            }
            std::cout << "PASS " << name << ": " << d["parts"].size() << " parts, size " << d["size"].dump(-1) << ", "
                      << built.report.getInt("triangles") << " triangles\n";
        } catch (const std::exception &e) {
            ++failures;
            std::cout << "FAIL " << name << ": " << e.what() << "\n";
        }
    }
    if (files.size() < 8) {
        std::cout << "FAIL expected at least 8 example scripts, found " << files.size() << "\n";
        ++failures;
    }
    return failures ? 1 : 0;
}
