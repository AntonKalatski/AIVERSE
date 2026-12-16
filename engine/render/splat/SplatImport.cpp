// .ply / .splat decoding and the importSplats front door. SPZ lives in SplatSpz.cpp.
#include "SplatImport.h"
#include "SplatAspl.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <locale>
#include <optional>
#include <sstream>
#include <string>

namespace aiverse::render::splat {
namespace {

std::string lower(std::string_view s) {
    std::string r(s);
    for (auto& ch : r) ch = char(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch);
    return r;
}
bool endsWith(std::string_view s, std::string_view tail) {
    return s.size() >= tail.size() && lower(s.substr(s.size() - tail.size())) == tail;
}
float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

// ---- PLY -------------------------------------------------------------------------------------

enum class PlyType : uint8_t { I8, U8, I16, U16, I32, U32, F32, F64, Invalid };
size_t plySize(PlyType t) {
    switch (t) {
    case PlyType::I8: case PlyType::U8: return 1;
    case PlyType::I16: case PlyType::U16: return 2;
    case PlyType::I32: case PlyType::U32: case PlyType::F32: return 4;
    case PlyType::F64: return 8;
    default: return 0;
    }
}
PlyType plyType(std::string_view s) {
    if (s == "char" || s == "int8") return PlyType::I8;
    if (s == "uchar" || s == "uint8") return PlyType::U8;
    if (s == "short" || s == "int16") return PlyType::I16;
    if (s == "ushort" || s == "uint16") return PlyType::U16;
    if (s == "int" || s == "int32") return PlyType::I32;
    if (s == "uint" || s == "uint32") return PlyType::U32;
    if (s == "float" || s == "float32") return PlyType::F32;
    if (s == "double" || s == "float64") return PlyType::F64;
    return PlyType::Invalid;
}

struct PlyProperty {
    std::string name;
    PlyType type = PlyType::Invalid;
    bool list = false;
    PlyType countType = PlyType::Invalid;
};
struct PlyElement {
    std::string name;
    uint64_t count = 0;
    std::vector<PlyProperty> props;
};
enum class PlyEncoding : uint8_t { Ascii, BinaryLE, BinaryBE };
struct PlyHeader {
    PlyEncoding encoding = PlyEncoding::BinaryLE;
    std::vector<PlyElement> elements;
    size_t dataOffset = 0;
};

std::vector<std::string_view> splitWords(std::string_view line) {
    std::vector<std::string_view> w;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
        size_t j = i;
        while (j < line.size() && line[j] != ' ' && line[j] != '\t' && line[j] != '\r') ++j;
        if (j > i) w.push_back(line.substr(i, j - i));
        i = j;
    }
    return w;
}

std::optional<PlyHeader> parsePlyHeader(std::span<const uint8_t> bytes, std::string* error) {
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), std::min<size_t>(bytes.size(), 1u << 20));
    if (text.size() < 4 || text.substr(0, 3) != "ply" || (text[3] != '\n' && text[3] != '\r')) {
        if (error) *error = "not a PLY file";
        return std::nullopt;
    }
    PlyHeader h;
    bool haveFormat = false;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos) break;
        const auto words = splitWords(text.substr(pos, eol - pos));
        pos = eol + 1;
        if (words.empty()) continue;
        if (words[0] == "end_header") {
            if (!haveFormat) { if (error) *error = "PLY header has no format line"; return std::nullopt; }
            h.dataOffset = pos;
            return h;
        }
        if (words[0] == "format" && words.size() >= 2) {
            haveFormat = true;
            if (words[1] == "ascii") h.encoding = PlyEncoding::Ascii;
            else if (words[1] == "binary_little_endian") h.encoding = PlyEncoding::BinaryLE;
            else if (words[1] == "binary_big_endian") h.encoding = PlyEncoding::BinaryBE;
            else { if (error) *error = "unknown PLY format " + std::string(words[1]); return std::nullopt; }
        } else if (words[0] == "element" && words.size() >= 3) {
            PlyElement e;
            e.name = std::string(words[1]);
            const auto r = std::from_chars(words[2].data(), words[2].data() + words[2].size(), e.count);
            if (r.ec != std::errc()) { if (error) *error = "bad PLY element count"; return std::nullopt; }
            h.elements.push_back(std::move(e));
        } else if (words[0] == "property" && !h.elements.empty()) {
            PlyProperty p;
            if (words.size() >= 5 && words[1] == "list") {
                p.list = true; p.countType = plyType(words[2]); p.type = plyType(words[3]); p.name = std::string(words[4]);
            } else if (words.size() >= 3) {
                p.type = plyType(words[1]); p.name = std::string(words[2]);
            }
            if (p.type == PlyType::Invalid || (p.list && p.countType == PlyType::Invalid)) {
                if (error) *error = "unsupported PLY property type";
                return std::nullopt;
            }
            h.elements.back().props.push_back(std::move(p));
        }
    }
    if (error) *error = "PLY header has no end_header";
    return std::nullopt;
}

double readBinary(const uint8_t* p, PlyType t, bool bigEndian) {
    uint8_t b[8];
    const size_t n = plySize(t);
    for (size_t i = 0; i < n; ++i) b[i] = bigEndian ? p[n - 1 - i] : p[i];
    switch (t) {
    case PlyType::I8: { int8_t v; std::memcpy(&v, b, 1); return v; }
    case PlyType::U8: return b[0];
    case PlyType::I16: { int16_t v; std::memcpy(&v, b, 2); return v; }
    case PlyType::U16: { uint16_t v; std::memcpy(&v, b, 2); return v; }
    case PlyType::I32: { int32_t v; std::memcpy(&v, b, 4); return v; }
    case PlyType::U32: { uint32_t v; std::memcpy(&v, b, 4); return v; }
    case PlyType::F32: { float v; std::memcpy(&v, b, 4); return v; }
    case PlyType::F64: { double v; std::memcpy(&v, b, 8); return v; }
    default: return 0.0;
    }
}

// Sequential reader over the PLY body for all three encodings.
class PlyReader {
public:
    PlyReader(std::span<const uint8_t> bytes, size_t offset, PlyEncoding enc) : b_(bytes), pos_(offset), enc_(enc) {}
    bool value(PlyType t, double& out) {
        if (enc_ == PlyEncoding::Ascii) return ascii(out);
        const size_t n = plySize(t);
        if (pos_ + n > b_.size()) return false;
        out = readBinary(b_.data() + pos_, t, enc_ == PlyEncoding::BinaryBE);
        pos_ += n;
        return true;
    }
    bool skipProperty(const PlyProperty& p) {
        double v = 0;
        if (!p.list) return value(p.type, v);
        if (!value(p.countType, v) || v < 0 || v > 1e7) return false;
        for (uint64_t i = 0, n = uint64_t(v); i < n; ++i) if (!value(p.type, v)) return false;
        return true;
    }
    bool skipElement(const PlyElement& e) {
        // Fixed-size binary elements skip in one step.
        if (enc_ != PlyEncoding::Ascii && std::none_of(e.props.begin(), e.props.end(), [](auto& p) { return p.list; })) {
            size_t stride = 0;
            for (auto& p : e.props) stride += plySize(p.type);
            if (e.count > (b_.size() - std::min(pos_, b_.size())) / std::max<size_t>(stride, 1)) return false;
            pos_ += size_t(e.count) * stride;
            return true;
        }
        for (uint64_t i = 0; i < e.count; ++i)
            for (auto& p : e.props) if (!skipProperty(p)) return false;
        return true;
    }
    size_t remaining() const { return pos_ <= b_.size() ? b_.size() - pos_ : 0; }
private:
    bool ascii(double& out) {
        while (pos_ < b_.size() && (b_[pos_] == ' ' || b_[pos_] == '\t' || b_[pos_] == '\r' || b_[pos_] == '\n')) ++pos_;
        const char* s = reinterpret_cast<const char*>(b_.data()) + pos_;
        const char* e = reinterpret_cast<const char*>(b_.data()) + b_.size();
        const char* t = s;
        while (t < e && *t != ' ' && *t != '\t' && *t != '\r' && *t != '\n') ++t;
        if (t == s) return false;
        // Not std::from_chars: its floating-point overloads need macOS 26 in Apple's libc++. A stream
        // with the classic locale is locale-independent (strtod would follow a global LC_NUMERIC).
        std::istringstream in(std::string(s, t));
        in.imbue(std::locale::classic());
        in >> out;
        if (in.fail() || in.peek() != std::char_traits<char>::eof()) return false;
        pos_ += size_t(t - s);
        return true;
    }
    std::span<const uint8_t> b_;
    size_t pos_;
    PlyEncoding enc_;
};

int propIndex(const PlyElement& e, std::string_view name) {
    for (size_t i = 0; i < e.props.size(); ++i) if (e.props[i].name == name) return int(i);
    return -1;
}

void truncateSh(SplatCloud& c, int degree) {
    degree = std::clamp(degree, 0, int(c.shDegree));
    if (degree == c.shDegree) return;
    const size_t oldRest = c.restPerSplat(), newRest = size_t(shRestCount(degree)) * 3;
    std::vector<float> rest(size_t(c.count) * newRest);
    for (uint32_t i = 0; i < c.count; ++i)
        std::copy_n(c.shRest.data() + size_t(i) * oldRest, newRest, rest.data() + size_t(i) * newRest);
    c.shRest = std::move(rest);
    c.shDegree = uint8_t(degree);
}

} // namespace

const char* splatFormatName(SplatFormat f) {
    switch (f) {
    case SplatFormat::Ply: return "ply";
    case SplatFormat::DotSplat: return "splat";
    case SplatFormat::Spz: return "spz";
    case SplatFormat::Aspl: return "aspl";
    case SplatFormat::Gltf: return "gltf";
    default: return "unknown";
    }
}

bool isGaussianSplatPly(std::span<const uint8_t> bytes) {
    const auto h = parsePlyHeader(bytes, nullptr);
    if (!h) return false;
    for (auto& e : h->elements) {
        if (e.name != "vertex") continue;
        if (propIndex(e, "f_dc_0") >= 0) return true;
        return propIndex(e, "scale_0") >= 0 && propIndex(e, "rot_0") >= 0 && propIndex(e, "opacity") >= 0;
    }
    return false;
}

SplatFormat detectSplatFormat(std::string_view fileName, std::span<const uint8_t> bytes) {
    if (bytes.size() >= 4 && std::memcmp(bytes.data(), "ASPL", 4) == 0) return SplatFormat::Aspl;
    if (bytes.size() >= 4 && std::memcmp(bytes.data(), "NGSP", 4) == 0) return SplatFormat::Spz;
    if (bytes.size() >= 4 && std::memcmp(bytes.data(), "ply", 3) == 0)
        return isGaussianSplatPly(bytes) ? SplatFormat::Ply : SplatFormat::Unknown;
    if (bytes.size() >= 2 && bytes[0] == 0x1f && bytes[1] == 0x8b) return SplatFormat::Spz;   // legacy gzip SPZ
    if (bytes.size() >= 4 && (endsWith(fileName, ".gltf") || endsWith(fileName, ".glb") ||
                             std::memcmp(bytes.data(), "glTF", 4) == 0)) {
        // The GLB binary chunk is not JSON and can contain arbitrary strings.
        if (bytes.size() >= 20 && std::memcmp(bytes.data(), "glTF", 4) == 0) {
            uint32_t length;
            std::memcpy(&length, bytes.data() + 12, 4);
            bytes = bytes.subspan(20, std::min<size_t>(length, bytes.size()-20));
        }
        const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return text.find("\"KHR_gaussian_splatting\"") != std::string_view::npos ? SplatFormat::Gltf : SplatFormat::Unknown;
    }
    if (endsWith(fileName, ".splat") && !bytes.empty() && bytes.size() % 32 == 0) return SplatFormat::DotSplat;
    if (endsWith(fileName, ".spz")) return SplatFormat::Spz;
    return SplatFormat::Unknown;
}

SplatImportResult decodeSplatPly(std::span<const uint8_t> bytes, const SplatImportOptions& options) {
    SplatImportResult r;
    r.format = SplatFormat::Ply;
    r.sourceFrame = SplatFrame::RDF;
    const auto header = parsePlyHeader(bytes, &r.error);
    if (!header) return r;
    PlyReader reader(bytes, header->dataOffset, header->encoding);
    const PlyElement* vertex = nullptr;
    for (auto& e : header->elements) {
        if (e.name == "vertex") { vertex = &e; break; }
        if (e.name == "chunk") {
            r.error = "compressed PLY (chunked, SuperSplat style) is not supported yet; export uncompressed .ply or .spz";
            return r;
        }
        if (!reader.skipElement(e)) { r.error = "truncated PLY element " + e.name; return r; }
    }
    if (!vertex) { r.error = "PLY has no vertex element"; return r; }
    if (vertex->count > options.maxSplats) { r.error = "PLY declares too many splats"; return r; }
    const PlyElement& v = *vertex;
    const int ix = propIndex(v, "x"), iy = propIndex(v, "y"), iz = propIndex(v, "z");
    const int iop = propIndex(v, "opacity");
    const int is[3] = {propIndex(v, "scale_0"), propIndex(v, "scale_1"), propIndex(v, "scale_2")};
    const int ir[4] = {propIndex(v, "rot_0"), propIndex(v, "rot_1"), propIndex(v, "rot_2"), propIndex(v, "rot_3")};
    const int idc[3] = {propIndex(v, "f_dc_0"), propIndex(v, "f_dc_1"), propIndex(v, "f_dc_2")};
    const int irgb[3] = {propIndex(v, "red"), propIndex(v, "green"), propIndex(v, "blue")};
    if (ix < 0 || iy < 0 || iz < 0 || iop < 0 || is[0] < 0 || is[1] < 0 || is[2] < 0 ||
        ir[0] < 0 || ir[1] < 0 || ir[2] < 0 || ir[3] < 0) {
        r.error = "PLY vertex lacks Gaussian properties (x y z opacity scale_0..2 rot_0..3)";
        return r;
    }
    const bool haveDc = idc[0] >= 0 && idc[1] >= 0 && idc[2] >= 0;
    const bool haveRgb = irgb[0] >= 0 && irgb[1] >= 0 && irgb[2] >= 0;
    if (!haveDc && !haveRgb) { r.error = "PLY vertex has no colour (f_dc_0..2 or red/green/blue)"; return r; }
    int restTotal = 0;
    while (propIndex(v, "f_rest_" + std::to_string(restTotal)) >= 0) ++restTotal;
    const int restPerChannel = restTotal / 3;
    const int degree = shDegreeForRestCount(restPerChannel);
    if (restTotal % 3 || shRestCount(degree) != restPerChannel) {
        if (restTotal) r.warnings.push_back("f_rest count " + std::to_string(restTotal) + " is not a full SH degree; extra bands ignored");
    }
    r.sourceShDegree = degree;
    // Property slot -> destination. Slot codes keep the per-vertex loop branch-light.
    enum Slot : int { None = -1, Px, Py, Pz, Op, S0, S1, S2, R0, R1, R2, R3, Dc0, Dc1, Dc2, Rgb0, Rgb1, Rgb2, Rest };
    std::vector<int> slot(v.props.size(), None), restSlot(v.props.size(), -1);
    slot[size_t(ix)] = Px; slot[size_t(iy)] = Py; slot[size_t(iz)] = Pz; slot[size_t(iop)] = Op;
    for (int k = 0; k < 3; ++k) slot[size_t(is[k])] = S0 + k;
    for (int k = 0; k < 4; ++k) slot[size_t(ir[k])] = R0 + k;
    if (haveDc) for (int k = 0; k < 3; ++k) slot[size_t(idc[k])] = Dc0 + k;
    else for (int k = 0; k < 3; ++k) slot[size_t(irgb[k])] = Rgb0 + k;
    const int usedRest = shRestCount(degree);
    for (int ch = 0; ch < 3; ++ch)
        for (int j = 0; j < usedRest; ++j) {
            const int pi = propIndex(v, "f_rest_" + std::to_string(ch * restPerChannel + j));
            slot[size_t(pi)] = Rest;
            restSlot[size_t(pi)] = j * 3 + ch;   // file: channel-major -> cloud: coefficient-major
        }
    for (auto& p : v.props) if (p.list) { r.error = "list property in PLY vertex is not supported"; return r; }
    const uint32_t n = uint32_t(v.count);
    if (header->encoding != PlyEncoding::Ascii) {
        size_t stride = 0;
        for (auto& p : v.props) stride += plySize(p.type);
        if (stride == 0 || reader.remaining() / stride < n) { r.error = "PLY vertex data is truncated"; return r; }
    }
    r.declaredCount = n;
    SplatCloud& c = r.cloud;
    c.resize(n, uint8_t(degree));
    const size_t rest = c.restPerSplat();
    float rgbScale[3] = {1, 1, 1};
    if (!haveDc) for (int k = 0; k < 3; ++k) rgbScale[k] = plySize(v.props[size_t(irgb[k])].type) == 1 ? 1.0f / 255.0f : 1.0f;
    for (uint32_t i = 0; i < n; ++i) {
        float q[4] = {1, 0, 0, 0};
        for (size_t pi = 0; pi < v.props.size(); ++pi) {
            double val = 0;
            if (!reader.value(v.props[pi].type, val)) { r.error = "PLY vertex data is truncated"; return r; }
            const float f = float(val);
            switch (slot[pi]) {
            case Px: case Py: case Pz: c.position[size_t(i) * 3 + size_t(slot[pi] - Px)] = f; break;
            case Op: c.opacity[i] = sigmoid(f); break;
            case S0: case S1: case S2: c.scale[size_t(i) * 3 + size_t(slot[pi] - S0)] = std::exp(f); break;
            case R0: case R1: case R2: case R3: q[slot[pi] - R0] = f; break;
            case Dc0: case Dc1: case Dc2: c.shDc[size_t(i) * 3 + size_t(slot[pi] - Dc0)] = f; break;
            case Rgb0: case Rgb1: case Rgb2: {
                const int k = slot[pi] - Rgb0;
                c.shDc[size_t(i) * 3 + size_t(k)] = (f * rgbScale[k] - 0.5f) / kShC0;
                break;
            }
            case Rest: c.shRest[size_t(i) * rest + size_t(restSlot[pi])] = f; break;
            default: break;
            }
        }
        // PLY rot_0 is w.
        float* dst = c.rotation.data() + size_t(i) * 4;
        dst[0] = q[1]; dst[1] = q[2]; dst[2] = q[3]; dst[3] = q[0];
    }
    r.ok = true;
    return r;
}

SplatImportResult decodeDotSplat(std::span<const uint8_t> bytes, const SplatImportOptions& options) {
    SplatImportResult r;
    r.format = SplatFormat::DotSplat;
    r.sourceFrame = SplatFrame::RDF;
    if (bytes.empty() || bytes.size() % 32) { r.error = ".splat size is not a multiple of 32 bytes"; return r; }
    const size_t n = bytes.size() / 32;
    if (n > options.maxSplats) { r.error = ".splat has too many splats"; return r; }
    r.declaredCount = uint32_t(n);
    SplatCloud& c = r.cloud;
    c.resize(uint32_t(n), 0);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* p = bytes.data() + i * 32;
        float f[6];
        for (int k = 0; k < 6; ++k) f[k] = float(readBinary(p + k * 4, PlyType::F32, false));
        for (int k = 0; k < 3; ++k) {
            c.position[i * 3 + size_t(k)] = f[k];
            c.scale[i * 3 + size_t(k)] = f[3 + k];
            c.shDc[i * 3 + size_t(k)] = (float(p[24 + k]) / 255.0f - 0.5f) / kShC0;
        }
        c.opacity[i] = float(p[27]) / 255.0f;
        // rot bytes: (q * 128 + 128) in w, x, y, z order.
        const float w = (float(p[28]) - 128.0f) / 128.0f;
        for (int k = 0; k < 3; ++k) c.rotation[i * 4 + size_t(k)] = (float(p[29 + k]) - 128.0f) / 128.0f;
        c.rotation[i * 4 + 3] = w;
    }
    r.ok = true;
    return r;
}

SplatImportResult importSplats(std::string_view fileName, std::span<const uint8_t> bytes, const SplatImportOptions& options) {
    const SplatFormat format = detectSplatFormat(fileName, bytes);
    SplatImportResult r;
    switch (format) {
    case SplatFormat::Ply: r = decodeSplatPly(bytes, options); break;
    case SplatFormat::DotSplat: r = decodeDotSplat(bytes, options); break;
    case SplatFormat::Gltf: r = decodeSplatGltf(bytes, options); break;
    case SplatFormat::Spz: r = decodeSpz(bytes, options); break;
    case SplatFormat::Aspl: r = decodeSplatAspl(bytes, options); break;
    default:
        r.error = endsWith(fileName, ".ply") ? "this .ply has no Gaussian splat properties (is it a mesh?)"
                                             : "unknown splat format";
        return r;
    }
    if (!r.ok) return r;
    SplatCloud& c = r.cloud;
    if (!c.sizesConsistent()) { r.ok = false; r.error = "decoder produced inconsistent arrays"; return r; }
    if (r.sourceShDegree > options.maxShDegree) truncateSh(c, std::clamp(options.maxShDegree, 0, kMaxShDegree));
    canonicaliseRotations(c);
    if (options.convertToEngineAxes) {
        reflectAxes(c, frameToEngineFlip(r.sourceFrame));
        canonicaliseRotations(c);
    }
    if (options.dropInvalid) r.dropped = dropInvalidSplats(c);
    if (r.dropped) r.chunks.clear();   // draw order no longer matches the chunk table
    if (r.dropped) r.warnings.push_back(std::to_string(r.dropped) + " invalid splats removed");
    if (!c.count) { r.ok = false; r.error = "file has no usable splats"; }
    return r;
}

} // namespace aiverse::render::splat
