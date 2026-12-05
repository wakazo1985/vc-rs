#pragma once

#include "RvcParameters.hpp"
#include "SpscRing.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace rvc {

class WorkerClient {
public:
    // Resolve the bundled runtime relative to this DLL, not the host process.
    static std::string bundledRvcRoot();
    WorkerClient();
    ~WorkerClient();

    WorkerClient(const WorkerClient&) = delete;
    WorkerClient& operator=(const WorkerClient&) = delete;

    void setEnabled(bool enabled) noexcept;
    void setSampleRate(double sampleRate) noexcept;
    void setParameter(ParameterId id, float value) noexcept;
    void setPath(StateId id, const char* value);
    // Request an atomic model/index change without restarting Python.
    uint64_t selectModel(const char* model, const char* index);
    void pauseModel() noexcept;
    // Nonblocking audio transaction. A generation mismatch cannot expose old audio.
    struct AudioResult { std::size_t read=0; bool converted=false; };
    AudioResult transferAudio(uint64_t generation, const float* input, float* output, std::size_t count) noexcept;

    std::size_t pushInput(const float* samples, std::size_t count) noexcept;
    std::size_t popOutput(float* samples, std::size_t count) noexcept;

    bool isReady() const noexcept { return ready_.load(std::memory_order_acquire); }
    bool isCurrentGeneration(uint64_t generation) const noexcept {
        return generation != 0 && enabled_.load(std::memory_order_acquire) &&
            !paused_.load(std::memory_order_acquire) && !audioOverflow_.load(std::memory_order_acquire) && isReady() &&
            readyModelVersion_.load(std::memory_order_acquire) == generation &&
            modelVersion_.load(std::memory_order_acquire) == generation &&
            readyConfigVersion_.load(std::memory_order_acquire) == configVersion_.load(std::memory_order_acquire);
    }
    // Separate selected-model conversion history from temporary queue readiness.
    // Historical conversion flag is diagnostic only; full current blocks are required for wet output.
    bool hasConvertedGeneration(uint64_t generation) const noexcept {
        return generation != 0 && enabled_.load(std::memory_order_acquire) &&
            !paused_.load(std::memory_order_acquire) &&
            convertedGeneration_.load(std::memory_order_acquire) == generation &&
            modelVersion_.load(std::memory_order_acquire) == generation &&
            readyConfigVersion_.load(std::memory_order_acquire) == configVersion_.load(std::memory_order_acquire);
    }
    // Status belongs to a model/config request, not merely the latest worker event.
    bool errorForGeneration(uint64_t generation) const noexcept;
    bool terminalErrorForGeneration(uint64_t generation) const noexcept { return terminalError_.load(std::memory_order_acquire)&&errorForGeneration(generation); }
    std::string auditAudio(uint64_t generation) const;
    int status() const noexcept { return status_.load(std::memory_order_acquire); }
    float inferMs() const noexcept { return inferMs_.load(std::memory_order_relaxed); }
    float droppedBlocks() const noexcept { return static_cast<float>(droppedBlocks_.load(std::memory_order_relaxed)); }
    uint32_t blockFrames() const noexcept { return blockFrames_.load(std::memory_order_relaxed); }
    uint32_t latencyFrames() const noexcept { return latencyFrames_.load(std::memory_order_relaxed); }
    std::string statusText() const;
    std::string auditAudio() const;

private:
    friend struct StabilityRegression; // test-only access; no runtime hooks
    struct Paths {
        std::string model;
        std::string index;
        std::string rvcRoot;
        std::string python;
    };

    struct Ipc;

    void threadMain();
    bool launchWorker(const Paths& paths, uint64_t version);
    bool stopWorker();
    bool processOneBlock();
    bool reloadModel(const Paths& paths, uint64_t configVersion);
    void resetAudio(uint64_t generation, uint64_t configVersion);
    void invalidateAudio() noexcept;
    std::atomic<uint64_t> modelVersion_ {1};
    std::atomic<uint64_t> readyModelVersion_ {0};
    std::atomic<uint64_t> readyConfigVersion_ {0};
    std::atomic<bool> paused_ {false};
    std::mutex audioResetMutex_;
    std::size_t primeRemaining_ = 0;
    std::atomic<uint64_t> convertedGeneration_ {0};
    // Audit only. No allocation or printing in the audio callback.
    std::atomic<uint64_t> auditStart_{0},auditCompleted_{0},auditRoundTrip_{0};
    std::atomic<uint64_t> auditReason_{0},auditGot_{0},auditPrime_{0},auditOut_{0},auditIn_{0};
    std::atomic<uint64_t> auditInFlight_{0},auditLastCompleted_{0},auditLastRoundTrip_{0},auditGeneration_{0},auditDrops_{0};
    std::atomic<float> auditInfer_{0};
    void setStatus(int status, const std::string& text, bool terminal=false);
    uint64_t statusContextModel_=0,statusContextConfig_=0; // worker thread only
    std::atomic<uint64_t> errorModel_{0},errorConfig_{0};
    std::atomic<bool> terminalError_{false};
    uint32_t calculateBlockFrames() const noexcept;
    std::string writeWorkerConfig(const Paths& paths, std::string& error, const std::wstring& overridePath = {}) const;

    static constexpr std::size_t kRingCapacity = 1u << 20;
    SpscFloatRing inputRing_ {kRingCapacity};
    SpscFloatRing outputRing_ {kRingCapacity};
    // Public RVC overflow/discontinuity policy, adapted to existing generation reset.
    std::atomic<bool> audioOverflow_ {false};

    std::array<std::atomic<float>, kParameterCount> parameters_ {};
    std::atomic<bool> enabled_ {false};
    std::atomic<bool> stopRequested_ {false};
    std::atomic<bool> ready_ {false};
    std::atomic<int> status_ {kStatusOff};
    std::atomic<float> inferMs_ {0.0f};
    std::atomic<uint32_t> droppedBlocks_ {0};
    std::atomic<uint32_t> blockFrames_ {6240};
    std::atomic<uint32_t> latencyFrames_ {12480};
    std::atomic<double> sampleRate_ {48000.0};
    std::atomic<uint64_t> configVersion_ {1};

    mutable std::mutex pathsMutex_;
    Paths paths_;
    mutable std::mutex statusTextMutex_;
    std::string statusText_ {"Off"};

    std::unique_ptr<Ipc> ipc_;
    std::vector<float> requestBuffer_;
    std::vector<float> responseBuffer_;
    std::thread thread_;
};

} // namespace rvc
