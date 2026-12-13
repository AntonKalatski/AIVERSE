// Stale geometry detection of baked light (apps/renderbench/GeometryInputs.h, issue #484): a same-size vertex
// reorder changes the content hash, the memo skips unchanged files, and the diff names what changed.
#include "apps/renderbench/GeometryInputs.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace aiverse;
using namespace aiverse::bench;

static void write(const fs::path& p, const std::string& bytes) { std::ofstream f(p, std::ios::binary); f << bytes; }

int main() {
    const fs::path root = fs::temp_directory_path() / ("aiverse-geometry-inputs-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::remove_all(root); fs::create_directories(root / "terra");
    const fs::path memo = root / ".cache" / "geometry-inputs.json";
    // Two "vertices" of 12 bytes each in the middle of a 200 KB buffer (past the old 64 KB head / tail sample).
    std::string bin(200000, '\0');
    const std::string a = "AAAAAAAAAAAA", b = "BBBBBBBBBBBB";
    bin.replace(100000, 12, a); bin.replace(100012, 12, b);
    write(root / "room.bin", bin); write(root / "room.gltf", "{\"asset\":{}}"); write(root / "terra" / "ground.glb", "glb");
    write(root / "notes.txt", "ignored");

    const auto first = scanGeometryInputs(root, memo);
    assert(first.size() == 3 && first[0].name == "/room.bin" && first[2].name == "terra/ground.glb");
    assert(fs::exists(memo));
    const Json baked = geometryInputsJson(first);
    assert(changedGeometryInputs(baked, first).empty());

    // Reorder the two vertices: same byte count, different content.
    std::string reordered = bin; reordered.replace(100000, 12, b); reordered.replace(100012, 12, a);
    write(root / "room.bin", reordered);
    const auto t = fs::last_write_time(root / "room.bin");
    fs::last_write_time(root / "room.bin", t + std::chrono::seconds(5));   // a real edit moves mtime
    const auto second = scanGeometryInputs(root, memo);
    assert(second[0].size == first[0].size && second[0].hash != first[0].hash);
    const auto changed = changedGeometryInputs(baked, second);
    assert(changed.size() == 1 && changed[0].find("/room.bin: content changed, same size") == 0);

    // The memo trusts name + size + mtime: restore the old mtime with the new bytes and the stored hash is reused.
    fs::last_write_time(root / "room.bin", t + std::chrono::seconds(5));
    assert(scanGeometryInputs(root, memo)[0].hash == second[0].hash);
    // Without a memo every file is hashed.
    assert(scanGeometryInputs(root, {})[0].hash == geometryContentHash(root / "room.bin"));

    // Added and removed files.
    fs::remove(root / "terra" / "ground.glb"); write(root / "extra.bin", "x");
    const auto third = scanGeometryInputs(root, memo);
    const auto diff = changedGeometryInputs(baked, third);
    bool added = false, removed = false;
    for (const auto& line : diff) { added |= line == "/extra.bin: added"; removed |= line == "terra/ground.glb: removed"; }
    assert(added && removed);
    fs::remove_all(root);
    std::puts("geometry inputs passed");
    return 0;
}
