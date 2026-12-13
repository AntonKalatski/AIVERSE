// SYNAPSE (engine/neural): in-memory neural network graph, loaded from ONNX (OnnxReader.h) or built in code.
//
// The graph keeps ONNX operator names and attributes as they are; NeuralSession plans it for fixed input shapes.
// Tensors at run time are float32. Integer tensors (shapes, indices) are kept exactly in `ints` for constants;
// at run time an integer tensor is carried as float (exact up to 2^24), which covers indices and argmax results.
#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::neural {

// ONNX TensorProto.DataType values for the types SYNAPSE reads.
enum class DType : int32_t { Undefined = 0, Float = 1, UInt8 = 2, Int8 = 3, UInt16 = 4, Int16 = 5, Int32 = 6, Int64 = 7,
                             String = 8, Bool = 9, Float16 = 10, Double = 11, UInt32 = 12, UInt64 = 13, BFloat16 = 16 };

inline bool isIntegerType(DType t) {
    return t == DType::UInt8 || t == DType::Int8 || t == DType::UInt16 || t == DType::Int16 || t == DType::Int32 ||
           t == DType::Int64 || t == DType::Bool || t == DType::UInt32 || t == DType::UInt64;
}

using Shape = std::vector<int64_t>;   // -1 = unknown dimension (graph inputs only)

inline int64_t elementCount(std::span<const int64_t> s) {
    int64_t n = 1;
    for (int64_t d : s) n *= d;
    return n;
}

// A constant tensor (initializer, Constant node, attribute tensor). Integer types fill `ints`, the rest `floats`.
struct TensorData {
    std::string name;
    DType type = DType::Float;
    Shape shape;
    std::vector<float> floats;
    std::vector<int64_t> ints;
    int64_t count() const { return elementCount(shape); }
    bool isInt() const { return isIntegerType(type); }
    double at(size_t i) const { return isInt() ? double(ints[i]) : double(floats[i]); }
};

struct Attribute {
    enum class Kind : uint8_t { None, Float, Int, String, Tensor, Floats, Ints, Strings, Graph };
    std::string name;
    Kind kind = Kind::None;
    float f = 0;
    int64_t i = 0;
    std::string s;
    std::vector<float> floats;
    std::vector<int64_t> ints;
    std::vector<std::string> strings;
    std::vector<TensorData> tensor;   // 0 or 1 entries
};

struct Node {
    std::string name, opType, domain;
    std::vector<std::string> inputs, outputs;   // "" = optional input / output not given
    std::vector<Attribute> attributes;

    const Attribute* attr(std::string_view n) const {
        for (const Attribute& a : attributes)
            if (a.name == n) return &a;
        return nullptr;
    }
    int64_t attrInt(std::string_view n, int64_t def) const { const Attribute* a = attr(n); return a ? a->i : def; }
    float attrFloat(std::string_view n, float def) const { const Attribute* a = attr(n); return a ? a->f : def; }
    std::string attrString(std::string_view n, std::string def = {}) const { const Attribute* a = attr(n); return a ? a->s : def; }
    std::vector<int64_t> attrInts(std::string_view n, std::vector<int64_t> def = {}) const {
        const Attribute* a = attr(n);
        return a ? a->ints : def;
    }
    std::vector<float> attrFloats(std::string_view n) const { const Attribute* a = attr(n); return a ? a->floats : std::vector<float>{}; }
    bool hasInput(size_t k) const { return k < inputs.size() && !inputs[k].empty(); }
};

struct ValueInfo {
    std::string name;
    DType type = DType::Float;
    Shape shape;
    std::vector<std::string> dimNames;   // symbolic names for -1 dimensions ("" when unnamed)
};

struct NeuralModel {
    std::string name, producer;
    int64_t irVersion = 0;
    int64_t opset = 0;                    // default ("" / "ai.onnx") domain
    std::vector<ValueInfo> inputs;        // graph inputs that are not initializers
    std::vector<ValueInfo> outputs;
    std::vector<TensorData> initializers;
    std::vector<Node> nodes;              // topological order

    const ValueInfo* input(std::string_view n) const {
        for (const ValueInfo& v : inputs)
            if (v.name == n) return &v;
        return nullptr;
    }
    const TensorData* initializer(std::string_view n) const {
        for (const TensorData& t : initializers)
            if (t.name == n) return &t;
        return nullptr;
    }
    size_t parameterCount() const {
        size_t n = 0;
        for (const TensorData& t : initializers) n += size_t(t.count());
        return n;
    }
};

// Distinct operator types used by the model, in first-use order.
inline std::vector<std::string> operatorTypes(const NeuralModel& m) {
    std::vector<std::string> out;
    for (const Node& n : m.nodes) {
        bool seen = false;
        for (const std::string& s : out) seen = seen || s == n.opType;
        if (!seen) out.push_back(n.opType);
    }
    return out;
}

}  // namespace aiverse::neural
