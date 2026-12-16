// Splat scan operations (MCP and Studio, docs/splats.md stage G5): which scans the game holds, what a scan file
// holds (format, splats, SH degree, bounds, chunks), conversion to the engine's own .aspl, a CPU preview as PNG,
// a light probe from the scan colours, a proxy surface (height grid + blocky mesh as OBJ) for collision / navigation / placement,
// and placing a scan on the map as an entity with a SplatScene component. Shared logic: engine/render/splat.
#include "SplatOps.h"
#include "SimTools.h"
#include "engine/pack/Sha256.h"
#include "LightBakeOps.h"
#include "BrandingOps.h"   // base64Encode

#include "engine/render/CameraPng.h"
#include "engine/render/splat/SplatAspl.h"
#include "engine/render/splat/SplatConvert.h"
#include "engine/render/splat/SplatImport.h"
#include "engine/render/splat/SplatPreview.h"
#include "engine/render/splat/SplatProxyScene.h"
#include "engine/render/splat/SplatLight.h"
#include "engine/render/splat/SplatLightBake.h"
#include "engine/render/splat/SplatSceneDocument.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;

namespace aiverse::editor {

namespace {

namespace sp = render::splat;

// Paths are relative to the open game (or to the engine folder without a game); absolute paths and ".." are
// refused so operations stay inside the project.
fs::path resolveIn(const Workspace& ws, const std::string& rel) {
    if (rel.empty()) throw std::runtime_error("path is empty");
    const fs::path p(rel);
    if (p.is_absolute() || p.has_root_name()) throw std::runtime_error("path must be relative to the game folder");
    for (const auto& part : p) if (part == "..") throw std::runtime_error("path must stay inside the game folder");
    const auto root = fs::path(ws.project.dir.empty() ? ws.engineDir : ws.project.dir);
    std::error_code ec;
    const auto local = fs::relative(root / p, root, ec);
    if (ec || local.empty() || local.is_absolute() || *local.begin() == "..")
        throw std::runtime_error("path must stay inside the project");
    return root / p;
}

// A placement token identifies an authored object, never a transient runtime entity ID.
// GPU-TWIN: exempt — editor document selection and one-time map setup for asset export.
Json scanPlacements(const Workspace& ws, const std::string& path) {
    Json items = Json::array();
    if (ws.map.path.empty() || ws.map.data.planet() || !ws.project.rulesError.empty()) return items;
    const auto map = ws.relative(ws.map.path);
    for (size_t i = 0; i < ws.map.data.entities.size(); ++i) {
        const auto& e = ws.map.data.entities[i];
        const auto& doc = e.extra["components"][sp::kSplatSceneDocumentKey];
        if (doc.getStr("path") != path || !doc.getBool("visible", true)) continue;
        const int type = ws.project.rules.findType(e.type);
        if (type < 0) continue;
        const auto& t = ws.project.rules.types[size_t(type)];
        if (t.collider || t.speed > Real{}) continue;
        Json placement = Json::object();
        placement.set("index", Json::number(int64_t(i)));
        placement.set("type", Json::string(e.type));
        placement.set("id", Json::string(e.id));
        placement.set("x", Json::number(double(e.x), 6));
        placement.set("z", Json::number(double(e.z), 6));
        const auto key = map + "\n" + placement.dump(-1) + "\n" + e.extra.dump(-1);
        const auto hash = pack::sha256(key.data(), key.size());
        placement.set("token", Json::string(pack::toHex(hash.data(), hash.size())));
        items.push(std::move(placement));
    }
    return items;
}

render::mat4 scanPlacement(const Workspace& ws, const std::string& path, const std::string& token, size_t& index) {
    const auto placements = scanPlacements(ws, path);
    index = ws.map.data.entities.size();
    for (const auto& p : placements.items())
        if (p.getStr("token") == token) index = size_t(p.getInt("index"));
    if (index >= ws.map.data.entities.size())
        throw std::runtime_error("unknown or changed static scan placement, refresh splat_info");
    // Run the same initial level placement as the client (snapping, ground, facing and Transform yaw).
    // Only the requested scan component is needed. No ticks, no changes to the open document.
    auto map = mapForSim(ws.map.toJson(), ws.project.dir);
    auto& entities = map.member("entities");
    if (index >= entities.size()) throw std::runtime_error("scan placement missing from the map");
    for (size_t i = 0; i < entities.size(); ++i)
        if (i != index)
            if (auto* components = entities.at(i).find("components")) components->erase(sp::kSplatSceneDocumentKey);
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    sim.setup(ws.project.rulesJson, map);
    const auto& world = sim.world();
    render::mat4 placement;
    size_t matches = 0;
    world.eachExistingConst<sp::SplatScene>([&](Entity e, const sp::SplatScene& scan) {
        const auto* tr = world.tryGetConst<Transform>(e);
        const auto* unit = world.tryGetConst<game::Unit>(e);
        if (!tr || !unit || !scan.visible || scan.path != path || world.tryGetConst<game::Mobile>(e)) return;
        auto point = [](const Vec3& v) {
            return render::float3{float(v.x.toDouble()), float(v.y.toDouble()), float(v.z.toDouble())};
        };
        placement = sp::splatSceneWorld(scan, point(tr->pos), point(unit->facing));
        ++matches;
    });
    if (matches != 1) throw std::runtime_error("expected one static scan placement at map load");
    return placement;
}

void createScanFile(const fs::path& out, const void* data, size_t size) {
    fs::create_directories(out.parent_path());
#ifdef _WIN32
    FILE* file = _wfopen(out.c_str(), L"wbx");
#else
    FILE* file = std::fopen(out.c_str(), "wbx");
#endif
    if (!file) throw std::runtime_error("cannot create scan asset (choose an unused name)");
    const size_t written = std::fwrite(data, 1, size, file);
    if (std::fclose(file) != 0 || written != size) {
        std::error_code ec;
        fs::remove(out, ec);
        throw std::runtime_error("cannot write scan asset");
    }
}

void saveScanLight(const Workspace& ws, const std::string& folder, const bake::LightmapData& data) {
    const std::string map = lightBakeMapRel(ws);
    if (map.empty() || folder != bake::bakeFolderFor(map) || !fs::is_regular_file(resolveIn(ws, map)))
        throw std::runtime_error("bakeFolder must match the saved open map (see lightbake_get)");
    if (ws.map.dirty) throw std::runtime_error("save the map before baking scan lighting");
    for (const auto& light : ws.map.data.extra["lights"].items())
        if (light.getStr("bake") == "baked")
            throw std::runtime_error("use a full light bake for maps with baked-only lights");

    const auto target = resolveIn(ws, folder);
    std::error_code ec;
    if (!fs::create_directory(target, ec))
        throw std::runtime_error("cannot create a new lighting folder, existing bakes are preserved");
    // The writer publishes the header last. On failure roll back only files
    // created here and remove the new directory only if it is empty.
    std::vector<fs::path> created;
    try {
        std::string error;
        auto write = [&](const std::string& name, const std::string& bytes) {
            const auto path = resolveIn(ws, name);
            createScanFile(path, bytes.data(), bytes.size());
            created.push_back(path);
            return true;
        };
        if (!bake::saveLightmapData(folder, data, write, error)) throw std::runtime_error(error);
    } catch (...) {
        for (auto it = created.rbegin(); it != created.rend(); ++it) fs::remove(*it, ec);
        fs::remove(target, ec);
        throw;
    }
}

sp::SplatConvertOptions conversion(const Json& p) {
    sp::SplatConvertOptions edit;
    if (p.has("crop")) {
        const auto& box = p["crop"];
        if (!box.isArray() || box.size() != 6) throw std::runtime_error("crop must have six numbers");
        for (size_t i = 0; i < 6; ++i) {
            if (!box[i].isNumber()) throw std::runtime_error("crop must have six numbers");
            (i < 3 ? edit.crop.lo : edit.crop.hi)[i % 3] = float(box[i].toDouble());
        }
        edit.crop.valid = true;
    }
    if (p.has("alignGround") && p["alignGround"].type() != Json::Type::Bool)
        throw std::runtime_error("alignGround must be a boolean");
    edit.alignGround = p.getBool("alignGround");
    if (p.has("minOpacity")) edit.minOpacity = float(p["minOpacity"].toDouble(-1));
    if (p.has("scale")) edit.scale = float(p["scale"].toDouble(-1));
    return edit;
}

std::vector<uint8_t> readAll(const fs::path& path, const std::string& shown) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + shown);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

sp::SplatImportResult load(const Workspace& ws, const std::string& rel, int maxSh = sp::kMaxShDegree) {
    const auto bytes = readAll(resolveIn(ws, rel), rel);
    sp::SplatImportOptions o;
    o.maxShDegree = std::clamp(maxSh, 0, int(sp::kMaxShDegree));
    o.readBuffer = [&](const std::string& name, std::string& data) {
        std::error_code ec;
        const auto root = resolveIn(ws, rel).parent_path();
        const auto file = root / name;
        const auto local = fs::relative(file, root, ec);
        if (ec || local.empty() || local.is_absolute() || *local.begin() == ".." ||
            !fs::is_regular_file(file, ec)) return false;
        std::ifstream sidecar(file, std::ios::binary);
        if (!sidecar) return false;
        data.assign(std::istreambuf_iterator<char>(sidecar), {});
        return !sidecar.bad();
    };
    auto r = sp::importSplats(rel, bytes, o);
    if (!r.ok) throw std::runtime_error(rel + ": " + r.error);
    return r;
}

std::string lowerExt(const fs::path& p) {
    std::string ext = p.extension().string();
    for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

Json floats3(const std::array<float, 3>& v) {
    Json a = Json::array();
    for (float f : v) a.push(Json::number(double(f), 4));
    return a;
}

} // namespace

void registerSplatOps(Workspace& ws) {
    ws.registerOp({"splat_list",
        "Gaussian splat scans in the open game (.ply with splat properties, .splat, .spz, .aspl, glTF/GLB scans), relative paths with "
        "sizes and formats: the Studio Scans window's file list. Ordinary mesh files are left out.",
        Json::parse(R"({"properties": {}})"),
        [&ws](const Json&) {
            if (ws.project.dir.empty()) throw std::runtime_error("no game is open: call open_game first");
            Json list = Json::array();
            const fs::path root(ws.project.dir);
            std::error_code ec;
            for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
                 it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (ec) break;
                if (it->is_directory() && it->path().filename().string().rfind('.', 0) == 0) { it.disable_recursion_pending(); continue; }
                if (!it->is_regular_file()) continue;
                const std::string ext = lowerExt(it->path());
                const bool gltf = ext == ".gltf" || ext == ".glb";
                if (!gltf && ext != ".ply" && ext != ".splat" && ext != ".spz" && ext != ".aspl") continue;
                std::vector<uint8_t> head;
                {   // format from the first bytes (a PLY header fits in 4 KB)
                    std::ifstream in(it->path(), std::ios::binary);
                    head.resize(4096);
                    in.read(reinterpret_cast<char*>(head.data()), std::streamsize(head.size()));
                    head.resize(size_t(in.gcount()));
                    // A long embedded buffer can precede the extension in a .gltf. Scan the JSON
                    // with overlap, without buffering entire models or reading the GLB binary chunk.
                    if (gltf && head.size() == 4096) {
                        size_t left = size_t(-1);
                        if (std::memcmp(head.data(), "glTF", 4) == 0) {
                            uint32_t length;
                            std::memcpy(&length, head.data() + 12, 4);
                            left = length > 4076 ? length - 4076 : 0;
                        }
                        while (in && left && sp::detectSplatFormat(ext, head) != sp::SplatFormat::Gltf) {
                            std::copy_n(head.end()-32, 32, head.begin());
                            in.read(reinterpret_cast<char*>(head.data()+32), std::streamsize(std::min<size_t>(4064, left)));
                            left -= size_t(in.gcount());
                            head.resize(32 + size_t(in.gcount()));
                        }
                    }
                }
                const std::string rel = fs::relative(it->path(), root).generic_string();
                const sp::SplatFormat f = sp::detectSplatFormat(rel, head);
                if (f == sp::SplatFormat::Unknown) continue;
                Json o = Json::object();
                o.set("path", Json::string(rel));
                o.set("format", Json::string(sp::splatFormatName(f)));
                o.set("bytes", Json::number(int64_t(it->file_size())));
                list.push(o);
                if (list.size() >= 500) break;
            }
            Json r = Json::object();
            r.set("scans", list);
            return r;
        }});

    ws.registerOp({"splat_info",
        "What a splat scan holds (path relative to the game): format, splat count (declared and dropped as invalid), SH "
        "degree of the file and as loaded, bounds in engine axes (metres), chunk table (.aspl), static placements and warnings.",
        Json::parse(R"({"properties": {"path": {"type": "string"}}, "required": ["path"]})"),
        [&ws](const Json& p) {
            const auto r = load(ws, p.getStr("path"));
            const sp::SplatBounds b = sp::splatBounds(r.cloud);
            Json o = Json::object();
            o.set("format", Json::string(sp::splatFormatName(r.format)));
            o.set("splats", Json::number(int64_t(r.cloud.count)));
            o.set("declared", Json::number(int64_t(r.declaredCount)));
            o.set("dropped", Json::number(int64_t(r.dropped)));
            o.set("sh_degree_source", Json::number(int64_t(r.sourceShDegree)));
            o.set("sh_degree", Json::number(int64_t(r.cloud.shDegree)));
            o.set("placements", scanPlacements(ws, p.getStr("path")));
            o.set("antialiased", Json::fromBool(r.cloud.antialiased));
            if (b.valid) {
                Json bb = Json::object();
                bb.set("min", floats3(b.lo));
                bb.set("max", floats3(b.hi));
                o.set("bounds", bb);
            }
            o.set("chunks", Json::number(int64_t(r.chunks.size())));
            Json w = Json::array();
            for (const auto& s : r.warnings) w.push(Json::string(s));
            o.set("warnings", w);
            return o;
        }});

    ws.registerOp({"splat_convert",
        "Convert a splat scan (.ply/.splat/.spz/.aspl/.gltf/.glb) to the engine's own .aspl (chunked draw order, quantized, zstd "
        "when this build has it): smaller files and chunk culling/LOD without a load-time sort. max_sh drops SH bands. "
        "Optionally filter centres in engine metres, clean low opacity, centre the base and scale. Edits require a new file.",
        Json::parse(R"({"properties": {"path": {"type": "string"}, "out": {"type": "string", "description": "e.g. scans/room.aspl"},
            "crop": {"type":"array","items":{"type":"number"},"minItems":6,"maxItems":6,"description":"xMin,yMin,zMin,xMax,yMax,zMax"},
            "minOpacity":{"type":"number","minimum":0,"maximum":1},"alignGround":{"type":"boolean"},"scale":{"type":"number","exclusiveMinimum":0},
            "max_sh": {"type": "integer", "minimum": 0, "maximum": 3}, "compress": {"type": "boolean"}}, "required": ["path", "out"]})"),
        [&ws](const Json& p) {
            const auto edit = conversion(p);
            auto r = load(ws, p.getStr("path"), int(p.getInt("max_sh", sp::kMaxShDegree)));
            const fs::path out = resolveIn(ws, p.getStr("out"));
            if (lowerExt(out) != ".aspl") throw std::runtime_error("out must be a .aspl file");
            sp::SplatAsplWriteOptions wo;
            wo.compress = p.getBool("compress", true) && sp::splatAsplCanCompress();
            std::vector<uint8_t> bytes;
            std::string err;
            const uint32_t before = r.cloud.count;
            if (!sp::prepareSplatConversion(r, edit, err) || !sp::writeSplatAspl(r.cloud, bytes, &err, wo))
                throw std::runtime_error(err);
            if (edit.active()) {
                createScanFile(out, bytes.data(), bytes.size());
            } else {
                fs::create_directories(out.parent_path());
                std::ofstream f(out, std::ios::binary | std::ios::trunc);
                if (!f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size())))
                    throw std::runtime_error("cannot write " + p.getStr("out"));
            }
            Json o = Json::object();
            o.set("filtered", Json::number(int64_t(before - r.cloud.count)));
            o.set("out", Json::string(p.getStr("out")));
            o.set("splats", Json::number(int64_t(r.cloud.count)));
            o.set("sh_degree", Json::number(int64_t(r.cloud.shDegree)));
            o.set("bytes_in", Json::number(int64_t(fs::file_size(resolveIn(ws, p.getStr("path"))))));
            o.set("bytes_out", Json::number(int64_t(bytes.size())));
            o.set("compressed", Json::fromBool(wo.compress));
            return o;
        }});

    ws.registerOp({"splat_preview",
        "A splat scan drawn on the CPU from an orbit around its bounds, as a base64 PNG (or written to 'out', relative "
        "to the game): thumbnails in the Studio Scans window and for an agent to look at a scan. yaw/pitch in degrees, "
        "distance in bounds radii (default 1.6).",
        Json::parse(R"({"properties": {"path": {"type": "string"}, "width": {"type": "integer", "minimum": 16, "maximum": 1920},
            "height": {"type": "integer", "minimum": 16, "maximum": 1080}, "yaw": {"type": "number"}, "pitch": {"type": "number"},
            "distance": {"type": "number"}, "out": {"type": "string"}}, "required": ["path"]})"),
        [&ws](const Json& p) {
            const auto r = load(ws, p.getStr("path"));
            sp::SplatPreviewView v;
            v.width = int(std::clamp<int64_t>(p.getInt("width", 480), 16, 1920));
            v.height = int(std::clamp<int64_t>(p.getInt("height", 320), 16, 1080));
            if (p.has("yaw")) v.yawDeg = float(p["yaw"].toDouble());
            if (p.has("pitch")) v.pitchDeg = std::clamp(float(p["pitch"].toDouble()), -89.0f, 89.0f);
            if (p.has("distance")) v.distance = std::clamp(float(p["distance"].toDouble()), 0.1f, 100.0f);
            const auto img = sp::renderSplatPreviewCpu(r.cloud, v);
            Json o = Json::object();
            o.set("width", Json::number(int64_t(v.width)));
            o.set("height", Json::number(int64_t(v.height)));
            o.set("splats", Json::number(int64_t(r.cloud.count)));
            o.set("visible", Json::number(int64_t(img.visible)));
            if (p.has("out")) {
                const fs::path out = resolveIn(ws, p.getStr("out"));
                if (lowerExt(out) != ".png") throw std::runtime_error("out must be a .png file");
                fs::create_directories(out.parent_path());
                if (!render::cameraWritePngRgba8(out.string(), v.width, v.height, img.rgba))
                    throw std::runtime_error("cannot write the PNG");
                o.set("out", Json::string(p.getStr("out")));
            } else {
                std::vector<uint8_t> png;
                if (!render::cameraEncodePngRgba8(v.width, v.height, img.rgba, png)) throw std::runtime_error("cannot encode the PNG");
                o.set("png_base64", Json::string(base64Encode(std::string(png.begin(), png.end()))));
            }
            return o;
        }});

    ws.registerOp({"splat_proxy",
        "Bake the proxy surface of a splat scan: a top-surface height grid (cell metres, object space of the scan) from "
        "opaque splats, floaters dropped. Write .obj or a new .proxy.json (static physics::Scene mesh) for collision, "
        "navigation and placement. Pass placement from splat_info to bake .proxy.json in map coordinates. Grid statistics remain scan-local.",
        Json::parse(R"({"properties": {"path": {"type": "string"}, "out": {"type": "string", "description": "e.g. scans/garden_proxy.obj or scans/garden.proxy.json"},
            "placement": {"type": "string", "description": "placements[].token from splat_info, only for .proxy.json"},
            "cell": {"type": "number", "minimum": 0.01, "maximum": 10}, "minOpacity": {"type": "number", "minimum": 0, "maximum": 1},
            "minSplats": {"type": "integer", "minimum": 1, "maximum": 1000}}, "required": ["path"]})"),
        [&ws](const Json& p) {
            const bool scene = p.getStr("out").ends_with(".proxy.json");
            size_t index = 0;
            render::mat4 placement;
            if (p.has("placement")) {
                if (!scene) throw std::runtime_error("placed proxies require a .proxy.json output");
                placement = scanPlacement(ws, p.getStr("path"), p.getStr("placement"), index);
            }
            const auto r = load(ws, p.getStr("path"));
            sp::SplatProxyParams pp;
            if (p.has("cell")) pp.cellSize = std::clamp(float(p["cell"].toDouble()), 0.01f, 10.0f);
            if (p.has("minOpacity")) pp.minOpacity = std::clamp(float(p["minOpacity"].toDouble()), 0.0f, 1.0f);
            if (p.has("minSplats")) pp.minSplats = uint32_t(std::clamp<int64_t>(p.getInt("minSplats"), 1, 1000));
            sp::SplatProxyGrid g;
            if (!sp::buildSplatProxy(r.cloud, pp, g)) throw std::runtime_error("the scan is empty or the grid is too fine (more than 4M cells)");
            if (scene && g.filledCells() > 65536 / 4)
                throw std::runtime_error("scan proxy exceeds the static mesh limit, increase cell size");
            const sp::SplatProxyMesh m = sp::splatProxyMesh(g);
            float lo = 1e30f, hi = -1e30f;
            for (uint32_t z = 0; z < g.nz; ++z)
                for (uint32_t x = 0; x < g.nx; ++x)
                    if (g.filled(x, z)) { lo = std::min(lo, g.topY(x, z)); hi = std::max(hi, g.topY(x, z)); }
            Json o = Json::object();
            o.set("grid", Json::parse("[" + std::to_string(g.nx) + "," + std::to_string(g.nz) + "]"));
            o.set("cell", Json::number(double(g.cell), 4));
            o.set("origin", Json::parse("[" + std::to_string(g.originX) + "," + std::to_string(g.originZ) + "]"));
            o.set("filled", Json::number(int64_t(g.filledCells())));
            if (g.filledCells()) { o.set("min_height", Json::number(double(lo), 3)); o.set("max_height", Json::number(double(hi), 3)); }
            o.set("triangles", Json::number(int64_t(m.indices.size() / 3)));
            if (p.has("out")) {
                const fs::path out = resolveIn(ws, p.getStr("out"));
                if (scene) {
                    const bool placed = p.has("placement");
                    const std::string id = placed ? "scan-" + std::to_string(index) : "scan";
                    const std::string data = sp::splatProxyScene(m, id, placement).dump(-1);
                    o.set("space", Json::string(placed ? "world" : "scan"));
                    if (placed) o.set("index", Json::number(int64_t(index)));
                    createScanFile(out, data.data(), data.size());
                    o.set("out", Json::string(p.getStr("out")));
                    return o;
                }
                if (lowerExt(out) != ".obj") throw std::runtime_error("out must be .obj or .proxy.json");
                fs::create_directories(out.parent_path());
                std::ofstream f(out, std::ios::trunc);
                f << "# splat proxy of " << p.getStr("path") << " (AIVERSE splat_proxy, cell " << g.cell << " m)\n";
                char line[96];
                for (size_t i = 0; i < m.positions.size(); i += 3) {
                    std::snprintf(line, sizeof line, "v %.4f %.4f %.4f\n", double(m.positions[i]), double(m.positions[i + 1]),
                                  double(m.positions[i + 2]));
                    f << line;
                }
                for (size_t i = 0; i < m.indices.size(); i += 3)
                    f << "f " << m.indices[i] + 1 << ' ' << m.indices[i + 1] + 1 << ' ' << m.indices[i + 2] + 1 << '\n';
                if (!f) throw std::runtime_error("cannot write " + p.getStr("out"));
                o.set("out", Json::string(p.getStr("out")));
            }
            return o;
        }});

    ws.registerOp({"splat_light",
        "Light probe from a splat scan: L1 spherical-harmonic irradiance (12 floats, the layout of baked light probes: "
        "a.rgb, bx.rgb, by.rgb, bz.rgb) that a point 'at' (object space of the scan, default the bounds centre) gets from "
        "the scan's colours, plus irradiance up / down. Optional bakeFolder from lightbake_get writes one map-wide "
        "ambient probe when no bake exists. Assumes the scan axes match world axes.",
        Json::parse(R"({"properties": {"path": {"type": "string"}, "at": {"type": "array", "items": {"type": "number"}},
            "bakeFolder": {"type":"string","description":"Exact bake.folder from lightbake_get for the saved open map"}},
            "required": ["path"]})"),
        [&ws](const Json& p) {
            const auto r = load(ws, p.getStr("path"));
            float at[3] = {0, 0, 0};
            const sp::SplatBounds b = sp::splatBounds(r.cloud);
            if (b.valid) for (int k = 0; k < 3; ++k) at[k] = 0.5f * (b.lo[size_t(k)] + b.hi[size_t(k)]);
            if (p.has("at")) {
                const Json& a = p["at"];
                if (!a.isArray() || a.size() != 3) throw std::runtime_error("at must be [x, y, z]");
                for (int k = 0; k < 3; ++k) {
                    if (!a[size_t(k)].isNumber()) throw std::runtime_error("probe requires three numbers");
                    at[k] = float(a[size_t(k)].toDouble());
                }
            }
            for (float value : at) if (!std::isfinite(value)) throw std::runtime_error("invalid probe position");
            float weight = 0;
            const auto c = sp::splatLightProbeCpu(r.cloud, at, &weight);
            Json o = Json::object(), coeffs = Json::array(), pos = Json::array();
            for (float v : c) coeffs.push(Json::number(double(v), 5));
            for (float v : at) pos.push(Json::number(double(v), 3));
            o.set("at", pos);
            o.set("coeffs", coeffs);
            o.set("weight_sr", Json::number(double(weight), 3));
            const float up[3] = {0, 1, 0}, down[3] = {0, -1, 0};
            for (auto [key, n] : {std::pair{"irradiance_up", up}, std::pair{"irradiance_down", down}}) {
                const auto e = sp::splatLightIrradiance(c, n);
                Json a = Json::array();
                for (float v : e) a.push(Json::number(double(v), 4));
                o.set(key, a);
            }
            if (p.has("bakeFolder")) {
                if (!(weight > 0) || !std::isfinite(weight)) throw std::runtime_error("no valid scan lighting at this point");
                saveScanLight(ws, p.getStr("bakeFolder"), sp::splatLightBake(c, at));
                o.set("bakeFolder", p["bakeFolder"]);
            }
            return o;
        }});

    ws.registerOp({"splat_place",
        "Place a splat scan on the open map: a new object of 'type' at x,z (entity_place) carrying components.SplatScene "
        "{path, offset, rotation, scale, lodBias}, which the game client draws. With id/index instead of type, adds or "
        "changes the scan on an existing object. Undo and the activity feed work as for entity edits.",
        Json::parse(R"({"properties": {"path": {"type": "string"}, "type": {"type": "string"}, "x": {"type": "number"}, "z": {"type": "number"},
            "owner": {"type": "integer"}, "id": {"type": "string"}, "index": {"type": "integer"},
            "offset": {"type": "array", "items": {"type": "number"}}, "rotation": {"type": "array", "items": {"type": "number"}},
            "scale": {"type": "number"}, "lodBias": {"type": "number"}, "visible": {"type": "boolean"}}, "required": ["path"]})"),
        [&ws](const Json& p) {
            load(ws, p.getStr("path"));   // refuse a path the client could not draw
            Json doc = Json::object();
            doc.set("path", Json::string(p.getStr("path")));
            for (const char* k : {"offset", "rotation", "scale", "lodBias", "visible"}) if (p.has(k)) doc.set(k, p[k]);
            const sp::SplatScene checked = sp::readSplatSceneDocument(doc);   // same validation as map load
            Json ref = Json::object();
            if (p.has("id")) ref.set("id", p["id"]);
            else if (p.has("index")) ref.set("index", p["index"]);
            else {
                if (!p.has("type") || !p.has("x") || !p.has("z")) throw std::runtime_error("give type, x and z (or id/index of an object)");
                Json place = Json::object();
                for (const char* k : {"type", "x", "z", "owner"}) if (p.has(k)) place.set(k, p[k]);
                const Json placed = ws.call("entity_place", place, "editor");
                if (placed.has("error")) throw std::runtime_error(placed.getStr("error"));
                ref.set("index", placed["placed"][0]["index"]);
            }
            Json components = Json::object();   // keep the object's other components
            for (size_t i = 0; i < ws.map.data.entities.size(); ++i) {
                const auto& e = ws.map.data.entities[i];
                const bool hit = ref.has("index") ? int64_t(i) == ref.getInt("index") : e.id == ref.getStr("id");
                if (!hit) continue;
                if (e.extra["components"].isObject()) components = e.extra["components"];
                break;
            }
            components.set(sp::kSplatSceneDocumentKey, sp::writeSplatSceneDocument(checked));
            Json set = Json::object();
            set.set("components", components);
            ref.set("set", set);
            Json r = ws.call("entity_update", ref, "editor");
            if (r.has("error")) throw std::runtime_error(r.getStr("error"));
            r.set("summary", Json::string("Скан " + checked.path + " на объекте " + r["entity"].getStr("type")));
            return r;
        }});
}

} // namespace aiverse::editor
