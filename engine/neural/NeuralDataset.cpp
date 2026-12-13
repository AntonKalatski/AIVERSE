// SYNAPSE: SYNDS1 dataset file format. File I/O, outside the GPU twin rule.
#include "engine/neural/NeuralDataset.h"

#include <bit>
#include <cstring>
#include <fstream>

namespace aiverse::neural {

static constexpr char kMagic[8] = {'S', 'Y', 'N', 'D', 'S', '1', 0, 0};

bool NeuralDataset::add(uint32_t tick, uint32_t entity, uint32_t episode, float reward, const std::vector<float>& obs,
                        const std::vector<float>& act) {
    if (obs.empty() || act.empty()) return false;
    if (rows_ == 0) { obs_ = uint32_t(obs.size()); act_ = uint32_t(act.size()); }
    if (obs.size() != obs_ || act.size() != act_) return false;
    data_.push_back(std::bit_cast<float>(tick));
    data_.push_back(std::bit_cast<float>(entity));
    data_.push_back(std::bit_cast<float>(episode));
    data_.push_back(reward);
    data_.insert(data_.end(), obs.begin(), obs.end());
    data_.insert(data_.end(), act.begin(), act.end());
    ++rows_;
    return true;
}

static void putU32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i)));
}
static uint32_t getU32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

std::vector<uint8_t> NeuralDataset::bytes() const {
    std::vector<uint8_t> out(kMagic, kMagic + 8);
    putU32(out, obs_);
    putU32(out, act_);
    out.reserve(out.size() + data_.size() * 4);
    for (float f : data_) putU32(out, std::bit_cast<uint32_t>(f));
    return out;
}

bool NeuralDataset::save(const std::string& path, std::string& error) const {
    std::ofstream f(path, std::ios::binary);
    if (!f) { error = "cannot write dataset file"; return false; }
    const std::vector<uint8_t> b = bytes();
    f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
    if (!f) { error = "dataset write failed"; return false; }
    return true;
}

bool NeuralDataset::load(const std::vector<uint8_t>& b, NeuralDataset& out, std::string& error) {
    out.clear();
    if (b.size() < 16 || std::memcmp(b.data(), kMagic, 8) != 0) { error = "not a SYNDS1 dataset"; return false; }
    const uint32_t o = getU32(b.data() + 8), a = getU32(b.data() + 12);
    const size_t stride = 4 + size_t(o) + a, body = (b.size() - 16) / 4;
    if ((b.size() - 16) % 4 != 0 || (body != 0 && (o == 0 || a == 0)) || (body != 0 && body % stride != 0)) {
        error = "truncated SYNDS1 dataset";
        return false;
    }
    out.obs_ = body ? o : 0;
    out.act_ = body ? a : 0;
    out.data_.resize(body);
    for (size_t i = 0; i < body; ++i) out.data_[i] = std::bit_cast<float>(getU32(b.data() + 16 + 4 * i));
    out.rows_ = body ? body / stride : 0;
    return true;
}

uint32_t NeuralDataset::tick(size_t row) const { return std::bit_cast<uint32_t>(data_[row * stride()]); }
const float* NeuralDataset::observation(size_t row) const { return data_.data() + row * stride() + 4; }
const float* NeuralDataset::action(size_t row) const { return data_.data() + row * stride() + 4 + obs_; }

} // namespace aiverse::neural
