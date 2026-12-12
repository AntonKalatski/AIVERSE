// SYNAPSE: SYNDS1 training datasets (rows of observation / action pairs) written by NeuralPolicy recorders and
// clip samplers, read by tools/neural/train_policy.py. File I/O, outside the GPU twin rule.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::neural {

// SYNDS1 file: 8-byte magic "SYNDS1\0\0", uint32 observation size, uint32 action size, then rows of
// uint32 tick, uint32 entity index, uint32 episode, float32 reward, float32 observation[], float32 action[]
// (little endian). numpy: np.dtype([("tick","<u4"),("entity","<u4"),("episode","<u4"),("reward","<f4"),
// ("obs","<f4",(O,)),("act","<f4",(A,))]) after the 16-byte header.
class NeuralDataset {
public:
    // First row fixes the sizes; a row with other sizes is refused (false).
    bool add(uint32_t tick, uint32_t entity, uint32_t episode, float reward, const std::vector<float>& obs,
             const std::vector<float>& act);
    size_t rows() const { return rows_; }
    uint32_t observationSize() const { return obs_; }
    uint32_t actionSize() const { return act_; }
    std::vector<uint8_t> bytes() const;
    bool save(const std::string& path, std::string& error) const;
    static bool load(const std::vector<uint8_t>& bytes, NeuralDataset& out, std::string& error);
    // Row access (tests, tools).
    uint32_t tick(size_t row) const;
    const float* observation(size_t row) const;
    const float* action(size_t row) const;
    void clear() { data_.clear(); rows_ = 0; obs_ = act_ = 0; }

private:
    std::vector<float> data_;   // per row: tick, entity, episode as bit-cast floats, reward, obs, act
    size_t rows_ = 0;
    uint32_t obs_ = 0, act_ = 0;
    size_t stride() const { return 4 + obs_ + act_; }
};

} // namespace aiverse::neural
