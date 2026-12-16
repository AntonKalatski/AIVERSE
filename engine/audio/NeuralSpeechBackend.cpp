#include "NeuralSpeechBackend.h"

#include "engine/audio/speech/NeuralVoice.h"
#include "engine/core/WorkerPool.h"

#include <condition_variable>
#include <deque>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
#define AIVERSE_NEURAL_SPEECH_THREAD 1
#endif

namespace aiverse::audio {
namespace {

class NeuralSpeechBackend final : public SpeechNeuralBackend {
public:
    NeuralSpeechBackend(std::function<bool(const std::string&, std::string&)> reader, const NeuralSpeechOptions& o)
        : reader_(std::move(reader)), opt_(o) {
        size_t lanes = o.lanes;
        if (lanes == 0) lanes = std::max<size_t>(1, (WorkerPool::recommendedWorkers() + 1) / 2);
        pool_ = std::make_unique<WorkerPool>(lanes > 0 ? lanes - 1 : 0);
#if defined(AIVERSE_NEURAL_SPEECH_THREAD)
        thread_ = std::thread([this] { loop(); });
#endif
    }
    ~NeuralSpeechBackend() override {
#if defined(AIVERSE_NEURAL_SPEECH_THREAD)
        {
            std::lock_guard<std::mutex> lock(mu_);
            stop_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
#endif
    }

    uint64_t submit(NeuralLineRequest r) override {
        std::unique_lock<std::mutex> lock(mu_);
        const uint64_t ticket = ++tickets_;
        queue_.push_back({ticket, std::move(r)});
#if defined(AIVERSE_NEURAL_SPEECH_THREAD)
        lock.unlock();
        cv_.notify_one();
#else
        Job j = std::move(queue_.front());
        queue_.pop_front();
        lock.unlock();
        Done d;
        d.ok = renderLocked(j.request, d.audio, d.error);
        lock.lock();
        done_[j.ticket] = std::move(d);
#endif
        return ticket;
    }

    bool take(uint64_t ticket, speech::SpeechAudio& out, std::string& error) override {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = done_.find(ticket);
        if (it == done_.end()) return false;
        out = std::move(it->second.audio);
        error = it->second.ok ? std::string() : (it->second.error.empty() ? std::string("render failed") : it->second.error);
        done_.erase(it);
        return true;
    }

    bool render(const NeuralLineRequest& r, speech::SpeechAudio& out, std::string& error) override {
        return renderLocked(r, out, error);
    }

private:
    struct Job { uint64_t ticket = 0; NeuralLineRequest request; };
    struct Done { bool ok = false; speech::SpeechAudio audio; std::string error; };
    struct Model { std::unique_ptr<speech::NeuralVoice> voice; std::string error; };

    std::function<bool(const std::string&, std::string&)> reader_;
    NeuralSpeechOptions opt_;
    std::unique_ptr<WorkerPool> pool_;
    std::mutex mu_, renderMu_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    using Ticket = uint64_t;
    std::unordered_map<Ticket, Done> done_;
    std::map<std::string, Model> models_;   // guarded by renderMu_
    std::map<std::string, std::vector<float>> styles_;   // Kokoro style packs, guarded by renderMu_
    uint64_t tickets_ = 0;
#if defined(AIVERSE_NEURAL_SPEECH_THREAD)
    bool stop_ = false;
    std::thread thread_;
#endif

    speech::NeuralVoice* model(const std::string& path, std::string& error) {
        auto it = models_.find(path);
        if (it == models_.end()) {
            Model m;
            std::string bytes, config;
            if (!reader_ || !reader_(path, bytes)) m.error = "cannot read " + path;
            else if (!reader_(path + ".json", config)) m.error = "cannot read " + path + ".json (the Piper / Kokoro voice config)";
            else {
                auto v = std::make_unique<speech::NeuralVoice>();
                speech::NeuralVoiceOptions vo;
                vo.maxIds = opt_.maxIds;
                vo.maxPlans = opt_.maxPlans;
                vo.seed = opt_.seed;
                vo.workers = pool_.get();
                std::string err;
                if (v->load({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()}, config, err, vo)) m.voice = std::move(v);
                else m.error = err;
            }
            it = models_.emplace(path, std::move(m)).first;
        }
        error = it->second.error;
        return it->second.voice.get();
    }

    bool renderLocked(const NeuralLineRequest& r, speech::SpeechAudio& out, std::string& error) {
        std::lock_guard<std::mutex> lock(renderMu_);
        speech::NeuralVoice* v = model(r.model, error);
        if (!v) return false;
        speech::SpeakOptions o;
        o.lang = r.lang;
        std::span<const float> style;
        if (!r.style.empty()) {
            auto it = styles_.find(r.style);
            if (it == styles_.end()) {
                std::string bytes;
                if (!reader_ || !reader_(r.style, bytes) || bytes.size() < 256 * sizeof(float)) {
                    error = "cannot read style pack " + r.style;
                    return false;
                }
                std::vector<float> f(bytes.size() / sizeof(float));
                std::memcpy(f.data(), bytes.data(), f.size() * sizeof(float));
                it = styles_.emplace(r.style, std::move(f)).first;
            }
            style = it->second;
        }
        return v->speak(r.text, r.voice, o, r.speaker, out, error, style);
    }

#if defined(AIVERSE_NEURAL_SPEECH_THREAD)
    void loop() {
        for (;;) {
            Job j;
            {
                std::unique_lock<std::mutex> lock(mu_);
                cv_.wait(lock, [&] { return stop_ || !queue_.empty(); });
                if (stop_) return;
                j = std::move(queue_.front());
                queue_.pop_front();
            }
            Done d;
            d.ok = renderLocked(j.request, d.audio, d.error);
            std::lock_guard<std::mutex> lock(mu_);
            done_[j.ticket] = std::move(d);
        }
    }
#endif
};

} // namespace

std::shared_ptr<SpeechNeuralBackend> makeNeuralSpeechBackend(std::function<bool(const std::string&, std::string&)> reader,
                                                             const NeuralSpeechOptions& options) {
    return std::make_shared<NeuralSpeechBackend>(std::move(reader), options);
}

} // namespace aiverse::audio
