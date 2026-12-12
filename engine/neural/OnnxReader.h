// SYNAPSE (engine/neural): ONNX model reader without third-party code.
//
// Decodes the protobuf wire format of ModelProto / GraphProto / NodeProto / TensorProto / AttributeProto /
// ValueInfoProto directly. Reads float32, float16, bfloat16, double and integer tensors (raw_data or typed fields).
// Refused with an error: tensors stored in external files, subgraph attributes (If / Loop / Scan), non-default
// operator domains (custom ops), files that are not valid protobuf.
#pragma once
#include "NeuralModel.h"
#include <cstdint>
#include <span>
#include <string>

namespace aiverse::neural {

// Parses `bytes` into `out`. Returns false and a readable `error` when the model cannot be read.
bool loadOnnx(std::span<const uint8_t> bytes, NeuralModel& out, std::string& error);

// Reads a file (repository / project relative or absolute path chosen by the caller).
bool loadOnnxFile(const std::string& path, NeuralModel& out, std::string& error);

// Serializes a model back to ONNX (float32 / int64 initializers, all attribute kinds except graphs). Used for
// models built or transformed in the engine (quantized policies, tests).
std::vector<uint8_t> saveOnnx(const NeuralModel& model);

}  // namespace aiverse::neural
