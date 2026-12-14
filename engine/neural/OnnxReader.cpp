// SYNAPSE ONNX reader / writer: protobuf wire format, see OnnxReader.h.
// Outside the GPU twin rule: parsing and serialization (I/O), not a bulk computation.
#include "OnnxReader.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace aiverse::neural {
namespace {

struct ParseError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// One protobuf message view.
struct Reader {
    const uint8_t* p;
    const uint8_t* end;
    Reader(const uint8_t* b, size_t n) : p(b), end(b + n) {}
    bool done() const { return p >= end; }
    uint64_t varint() {
        uint64_t v = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (p >= end) throw ParseError("truncated varint");
            const uint8_t b = *p++;
            v |= uint64_t(b & 0x7f) << shift;
            if (!(b & 0x80)) return v;
        }
        throw ParseError("varint too long");
    }
    uint32_t fixed32() {
        if (end - p < 4) throw ParseError("truncated fixed32");
        uint32_t v;
        std::memcpy(&v, p, 4);
        p += 4;
        return v;
    }
    uint64_t fixed64() {
        if (end - p < 8) throw ParseError("truncated fixed64");
        uint64_t v;
        std::memcpy(&v, p, 8);
        p += 8;
        return v;
    }
    Reader bytes() {
        const uint64_t n = varint();
        if (uint64_t(end - p) < n) throw ParseError("truncated length-delimited field");
        Reader r(p, size_t(n));
        p += n;
        return r;
    }
    std::string str() {
        Reader r = bytes();
        return std::string(reinterpret_cast<const char*>(r.p), size_t(r.end - r.p));
    }
    void skip(uint32_t wire) {
        switch (wire) {
        case 0: varint(); break;
        case 1: fixed64(); break;
        case 2: bytes(); break;
        case 5: fixed32(); break;
        default: throw ParseError("unsupported protobuf wire type " + std::to_string(wire));
        }
    }
    // Next field tag; false at the end.
    bool next(uint32_t& field, uint32_t& wire) {
        if (done()) return false;
        const uint64_t tag = varint();
        field = uint32_t(tag >> 3);
        wire = uint32_t(tag & 7);
        return true;
    }
};

float halfToFloat(uint16_t h) {
    const uint32_t s = uint32_t(h >> 15) << 31, e = (h >> 10) & 0x1f, m = h & 0x3ff;
    uint32_t bits;
    if (e == 0) {
        if (m == 0) bits = s;
        else {   // subnormal
            int ee = -1;
            uint32_t mm = m;
            do { ++ee; mm <<= 1; } while (!(mm & 0x400));
            bits = s | (uint32_t(127 - 15 - ee) << 23) | ((mm & 0x3ff) << 13);
        }
    } else if (e == 31) bits = s | 0x7f800000u | (m << 13);
    else bits = s | ((e + 112) << 23) | (m << 13);
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

float bf16ToFloat(uint16_t h) {
    const uint32_t bits = uint32_t(h) << 16;
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

// Repeated scalar field, packed or not.
template <class F> void repeated(Reader& r, uint32_t wire, uint32_t elemWire, F&& onValue) {
    if (wire == 2 && elemWire != 2) {
        Reader pk = r.bytes();
        while (!pk.done()) {
            if (elemWire == 0) onValue(pk.varint());
            else if (elemWire == 5) onValue(uint64_t(pk.fixed32()));
            else onValue(pk.fixed64());
        }
    } else if (wire == elemWire) {
        if (wire == 0) onValue(r.varint());
        else if (wire == 5) onValue(uint64_t(r.fixed32()));
        else onValue(r.fixed64());
    } else {
        throw ParseError("unexpected wire type for repeated field");
    }
}

float asFloat(uint64_t v) {
    const uint32_t b = uint32_t(v);
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}
double asDouble(uint64_t v) {
    double d;
    std::memcpy(&d, &v, 8);
    return d;
}

TensorData parseTensor(Reader r) {
    TensorData t;
    std::string raw;
    bool external = false;
    std::vector<double> doubles;
    std::vector<int64_t> int32s, int64s;
    std::vector<uint64_t> uint64s;
    std::vector<float> floats;
    uint32_t field, wire;
    while (r.next(field, wire)) {
        switch (field) {
        case 1: repeated(r, wire, 0, [&](uint64_t v) { t.shape.push_back(int64_t(v)); }); break;
        case 2: t.type = DType(int32_t(r.varint())); break;
        case 4: repeated(r, wire, 5, [&](uint64_t v) { floats.push_back(asFloat(v)); }); break;
        case 5: repeated(r, wire, 0, [&](uint64_t v) { int32s.push_back(int64_t(int32_t(uint32_t(v)))); }); break;
        case 7: repeated(r, wire, 0, [&](uint64_t v) { int64s.push_back(int64_t(v)); }); break;
        case 8: t.name = r.str(); break;
        case 9: raw = r.str(); break;
        case 10: repeated(r, wire, 1, [&](uint64_t v) { doubles.push_back(asDouble(v)); }); break;
        case 11: repeated(r, wire, 0, [&](uint64_t v) { uint64s.push_back(v); }); break;
        case 13: external = true; r.skip(wire); break;
        case 14: if (r.varint() == 1) external = true; break;
        default: r.skip(wire); break;
        }
    }
    if (external) throw ParseError("tensor '" + t.name + "' uses external data (save the model with weights inside the file)");
    const size_t n = size_t(elementCount(t.shape));
    auto need = [&](size_t bytesPer) {
        if (raw.size() != n * bytesPer)
            throw ParseError("tensor '" + t.name + "' raw_data has " + std::to_string(raw.size()) + " bytes, expected " +
                             std::to_string(n * bytesPer));
    };
    const auto* rb = reinterpret_cast<const uint8_t*>(raw.data());
    switch (t.type) {
    case DType::Float:
        if (!raw.empty()) { need(4); t.floats.resize(n); std::memcpy(t.floats.data(), rb, n * 4); }
        else t.floats = std::move(floats);
        break;
    case DType::Float16: case DType::BFloat16: {
        t.floats.resize(n);
        for (size_t i = 0; i < n; ++i) {
            uint16_t h;
            if (!raw.empty()) { need(2); std::memcpy(&h, rb + i * 2, 2); }
            else h = uint16_t(i < int32s.size() ? int32s[i] : 0);
            t.floats[i] = t.type == DType::Float16 ? halfToFloat(h) : bf16ToFloat(h);
        }
        t.type = DType::Float;
        break;
    }
    case DType::Double:
        t.floats.resize(n);
        if (!raw.empty()) { need(8); for (size_t i = 0; i < n; ++i) { double d; std::memcpy(&d, rb + i * 8, 8); t.floats[i] = float(d); } }
        else for (size_t i = 0; i < n && i < doubles.size(); ++i) t.floats[i] = float(doubles[i]);
        t.type = DType::Float;
        break;
    case DType::Int64: case DType::UInt64:
        if (!raw.empty()) { need(8); t.ints.resize(n); std::memcpy(t.ints.data(), rb, n * 8); }
        else if (t.type == DType::Int64) t.ints = std::move(int64s);
        else for (uint64_t v : uint64s) t.ints.push_back(int64_t(v));
        break;
    case DType::Int32: case DType::UInt32:
        t.ints.resize(n);
        if (!raw.empty()) {
            need(4);
            for (size_t i = 0; i < n; ++i) {
                uint32_t v; std::memcpy(&v, rb + i * 4, 4);
                t.ints[i] = t.type == DType::Int32 ? int64_t(int32_t(v)) : int64_t(v);
            }
        } else for (size_t i = 0; i < n && i < int32s.size(); ++i) t.ints[i] = int32s[i];
        break;
    case DType::Int8: case DType::UInt8: case DType::Bool: case DType::Int16: case DType::UInt16: {
        const size_t bytesPer = (t.type == DType::Int16 || t.type == DType::UInt16) ? 2 : 1;
        t.ints.resize(n);
        if (!raw.empty()) {
            need(bytesPer);
            for (size_t i = 0; i < n; ++i) {
                if (bytesPer == 1) t.ints[i] = t.type == DType::Int8 ? int64_t(int8_t(rb[i])) : int64_t(rb[i]);
                else { uint16_t v; std::memcpy(&v, rb + i * 2, 2); t.ints[i] = t.type == DType::Int16 ? int64_t(int16_t(v)) : int64_t(v); }
            }
        } else for (size_t i = 0; i < n && i < int32s.size(); ++i) t.ints[i] = int32s[i];
        break;
    }
    default:
        throw ParseError("tensor '" + t.name + "' has unsupported data type " + std::to_string(int(t.type)));
    }
    if ((t.isInt() ? t.ints.size() : t.floats.size()) != n)
        throw ParseError("tensor '" + t.name + "' has " + std::to_string(t.isInt() ? t.ints.size() : t.floats.size()) +
                         " values, shape needs " + std::to_string(n));
    return t;
}

Attribute parseAttribute(Reader r) {
    Attribute a;
    int32_t type = 0;
    uint32_t field, wire;
    while (r.next(field, wire)) {
        switch (field) {
        case 1: a.name = r.str(); break;
        case 2: a.f = asFloat(r.fixed32()); if (!type) a.kind = Attribute::Kind::Float; break;
        case 3: a.i = int64_t(r.varint()); if (!type) a.kind = Attribute::Kind::Int; break;
        case 4: a.s = r.str(); if (!type) a.kind = Attribute::Kind::String; break;
        case 5: a.tensor.push_back(parseTensor(r.bytes())); if (!type) a.kind = Attribute::Kind::Tensor; break;
        case 6: r.skip(wire); a.kind = Attribute::Kind::Graph; break;
        case 7: repeated(r, wire, 5, [&](uint64_t v) { a.floats.push_back(asFloat(v)); }); if (!type) a.kind = Attribute::Kind::Floats; break;
        case 8: repeated(r, wire, 0, [&](uint64_t v) { a.ints.push_back(int64_t(v)); }); if (!type) a.kind = Attribute::Kind::Ints; break;
        case 9: a.strings.push_back(r.str()); if (!type) a.kind = Attribute::Kind::Strings; break;
        case 20: type = int32_t(r.varint()); break;
        default: r.skip(wire); break;
        }
    }
    switch (type) {   // AttributeProto.AttributeType
    case 1: a.kind = Attribute::Kind::Float; break;
    case 2: a.kind = Attribute::Kind::Int; break;
    case 3: a.kind = Attribute::Kind::String; break;
    case 4: a.kind = Attribute::Kind::Tensor; break;
    case 5: a.kind = Attribute::Kind::Graph; break;
    case 6: a.kind = Attribute::Kind::Floats; break;
    case 7: a.kind = Attribute::Kind::Ints; break;
    case 8: a.kind = Attribute::Kind::Strings; break;
    case 10: case 9: case 11: case 12: case 13: case 14: a.kind = Attribute::Kind::Graph; break;   // graphs / sparse / type protos
    default: break;
    }
    return a;
}

Node parseNode(Reader r) {
    Node n;
    uint32_t field, wire;
    while (r.next(field, wire)) {
        switch (field) {
        case 1: n.inputs.push_back(r.str()); break;
        case 2: n.outputs.push_back(r.str()); break;
        case 3: n.name = r.str(); break;
        case 4: n.opType = r.str(); break;
        case 5: n.attributes.push_back(parseAttribute(r.bytes())); break;
        case 7: n.domain = r.str(); break;
        default: r.skip(wire); break;
        }
    }
    return n;
}

ValueInfo parseValueInfo(Reader r) {
    ValueInfo v;
    uint32_t field, wire;
    while (r.next(field, wire)) {
        if (field == 1) v.name = r.str();
        else if (field == 2) {   // TypeProto
            Reader tp = r.bytes();
            uint32_t f2, w2;
            while (tp.next(f2, w2)) {
                if (f2 != 1) { tp.skip(w2); continue; }   // tensor_type
                Reader tt = tp.bytes();
                uint32_t f3, w3;
                while (tt.next(f3, w3)) {
                    if (f3 == 1) v.type = DType(int32_t(tt.varint()));
                    else if (f3 == 2) {   // TensorShapeProto
                        Reader sh = tt.bytes();
                        uint32_t f4, w4;
                        while (sh.next(f4, w4)) {
                            if (f4 != 1) { sh.skip(w4); continue; }
                            Reader dim = sh.bytes();
                            int64_t value = -1;
                            std::string param;
                            uint32_t f5, w5;
                            while (dim.next(f5, w5)) {
                                if (f5 == 1) value = int64_t(dim.varint());
                                else if (f5 == 2) param = dim.str();
                                else dim.skip(w5);
                            }
                            v.shape.push_back(value);
                            v.dimNames.push_back(value < 0 ? param : std::string());
                        }
                    } else tt.skip(w3);
                }
            }
        } else r.skip(wire);
    }
    return v;
}

void parseGraph(Reader r, NeuralModel& m) {
    std::vector<ValueInfo> inputs;
    uint32_t field, wire;
    while (r.next(field, wire)) {
        switch (field) {
        case 1: m.nodes.push_back(parseNode(r.bytes())); break;
        case 2: m.name = r.str(); break;
        case 5: m.initializers.push_back(parseTensor(r.bytes())); break;
        case 11: inputs.push_back(parseValueInfo(r.bytes())); break;
        case 12: m.outputs.push_back(parseValueInfo(r.bytes())); break;
        default: r.skip(wire); break;
        }
    }
    for (ValueInfo& v : inputs)
        if (!m.initializer(v.name)) m.inputs.push_back(std::move(v));
}

void validate(const NeuralModel& m) {
    for (const Node& n : m.nodes) {
        if (!n.domain.empty() && n.domain != "ai.onnx")
            throw ParseError("node '" + n.name + "' uses custom operator domain '" + n.domain + "' (" + n.opType + ")");
        for (const Attribute& a : n.attributes)
            if (a.kind == Attribute::Kind::Graph)
                throw ParseError("operator " + n.opType + " ('" + n.name + "') has a subgraph; control flow is not supported");
    }
    if (m.outputs.empty()) throw ParseError("graph has no outputs");
}

// ---- writer -------------------------------------------------------------------------------------------------------

struct Writer {
    std::vector<uint8_t> b;
    void varint(uint64_t v) {
        while (v >= 0x80) { b.push_back(uint8_t(v | 0x80)); v >>= 7; }
        b.push_back(uint8_t(v));
    }
    void tag(uint32_t field, uint32_t wire) { varint((uint64_t(field) << 3) | wire); }
    void vfield(uint32_t field, uint64_t v) { tag(field, 0); varint(v); }
    void sfield(uint32_t field, std::string_view s) { tag(field, 2); varint(s.size()); b.insert(b.end(), s.begin(), s.end()); }
    void mfield(uint32_t field, const Writer& w) { tag(field, 2); varint(w.b.size()); b.insert(b.end(), w.b.begin(), w.b.end()); }
    void f32field(uint32_t field, float f) { tag(field, 5); uint32_t u; std::memcpy(&u, &f, 4); for (int i = 0; i < 4; ++i) b.push_back(uint8_t(u >> (8 * i))); }
};

Writer writeTensor(const TensorData& t) {
    Writer w;
    for (int64_t d : t.shape) w.vfield(1, uint64_t(d));
    // Integer tensors keep their element type and width (int8 weights of a quantized model stay 1 byte each); float16,
    // bfloat16 and double were widened / narrowed to float on load and are written as float.
    const bool isInt = t.isInt();
    w.vfield(2, uint64_t(isInt ? int32_t(t.type) : int32_t(DType::Float)));
    w.sfield(8, t.name);
    std::string raw;
    if (isInt) {
        const size_t width = t.type == DType::Int64 || t.type == DType::UInt64 ? 8
                           : t.type == DType::Int32 || t.type == DType::UInt32 ? 4
                           : t.type == DType::Int16 || t.type == DType::UInt16 ? 2 : 1;
        raw.resize(t.ints.size() * width);
        for (size_t i = 0; i < t.ints.size(); ++i) {
            const uint64_t v = uint64_t(t.ints[i]);
            for (size_t k = 0; k < width; ++k) raw[i * width + k] = char(uint8_t(v >> (8 * k)));   // little endian
        }
    } else { raw.resize(t.floats.size() * 4); std::memcpy(raw.data(), t.floats.data(), raw.size()); }
    w.sfield(9, raw);
    return w;
}

Writer writeValueInfo(const ValueInfo& v) {
    Writer shape;
    for (size_t i = 0; i < v.shape.size(); ++i) {
        Writer dim;
        if (v.shape[i] >= 0) dim.vfield(1, uint64_t(v.shape[i]));
        else dim.sfield(2, i < v.dimNames.size() && !v.dimNames[i].empty() ? v.dimNames[i] : "N");
        shape.mfield(1, dim);
    }
    Writer tt;
    tt.vfield(1, uint64_t(int32_t(v.type)));
    tt.mfield(2, shape);
    Writer tp;
    tp.mfield(1, tt);
    Writer w;
    w.sfield(1, v.name);
    w.mfield(2, tp);
    return w;
}

}  // namespace

bool loadOnnx(std::span<const uint8_t> bytes, NeuralModel& out, std::string& error) {
    out = NeuralModel{};
    try {
        Reader r(bytes.data(), bytes.size());
        bool graph = false;
        uint32_t field, wire;
        while (r.next(field, wire)) {
            switch (field) {
            case 1: out.irVersion = int64_t(r.varint()); break;
            case 2: out.producer = r.str(); break;
            case 7: parseGraph(r.bytes(), out); graph = true; break;
            case 8: {
                Reader os = r.bytes();
                std::string domain;
                int64_t version = 0;
                uint32_t f2, w2;
                while (os.next(f2, w2)) {
                    if (f2 == 1) domain = os.str();
                    else if (f2 == 2) version = int64_t(os.varint());
                    else os.skip(w2);
                }
                if (domain.empty() || domain == "ai.onnx") out.opset = version;
                break;
            }
            default: r.skip(wire); break;
            }
        }
        if (!graph) throw ParseError("no graph in the file (is it an ONNX model?)");
        validate(out);
    } catch (const std::exception& e) {
        error = std::string("ONNX: ") + e.what();
        out = NeuralModel{};
        return false;
    }
    return true;
}

bool loadOnnxFile(const std::string& path, NeuralModel& out, std::string& error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { error = "ONNX: cannot open the model file"; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return loadOnnx(bytes, out, error);
}

std::vector<uint8_t> saveOnnx(const NeuralModel& m) {
    Writer graph;
    for (const Node& n : m.nodes) {
        Writer w;
        for (const std::string& s : n.inputs) w.sfield(1, s);
        for (const std::string& s : n.outputs) w.sfield(2, s);
        if (!n.name.empty()) w.sfield(3, n.name);
        w.sfield(4, n.opType);
        for (const Attribute& a : n.attributes) {
            Writer aw;
            aw.sfield(1, a.name);
            switch (a.kind) {
            case Attribute::Kind::Float: aw.f32field(2, a.f); aw.vfield(20, 1); break;
            case Attribute::Kind::Int: aw.vfield(3, uint64_t(a.i)); aw.vfield(20, 2); break;
            case Attribute::Kind::String: aw.sfield(4, a.s); aw.vfield(20, 3); break;
            case Attribute::Kind::Tensor: if (!a.tensor.empty()) aw.mfield(5, writeTensor(a.tensor[0])); aw.vfield(20, 4); break;
            case Attribute::Kind::Floats: for (float f : a.floats) aw.f32field(7, f); aw.vfield(20, 6); break;
            case Attribute::Kind::Ints: for (int64_t i : a.ints) aw.vfield(8, uint64_t(i)); aw.vfield(20, 7); break;
            case Attribute::Kind::Strings: for (const std::string& s : a.strings) aw.sfield(9, s); aw.vfield(20, 8); break;
            default: break;
            }
            w.mfield(5, aw);
        }
        graph.mfield(1, w);
    }
    graph.sfield(2, m.name.empty() ? "synapse" : m.name);
    for (const TensorData& t : m.initializers) graph.mfield(5, writeTensor(t));
    for (const ValueInfo& v : m.inputs) graph.mfield(11, writeValueInfo(v));
    for (const ValueInfo& v : m.outputs) graph.mfield(12, writeValueInfo(v));
    Writer model;
    model.vfield(1, uint64_t(m.irVersion ? m.irVersion : 8));
    model.sfield(2, m.producer.empty() ? "AIVERSE SYNAPSE" : m.producer);
    model.mfield(7, graph);
    Writer os;
    os.sfield(1, "");
    os.vfield(2, uint64_t(m.opset ? m.opset : 17));
    model.mfield(8, os);
    return model.b;
}

}  // namespace aiverse::neural
