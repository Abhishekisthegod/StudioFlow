#pragma once

#include "media/AssetRegistry.h"
#include "media/Interfaces.h"
#include "media/MediaCache.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <stop_token>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace studioflow::media {

struct ImportPipelineConfig {
    size_t fastWorkers = 2;
    size_t heavyWorkers = 1;
    size_t maxFastQueueSize = 256;
    size_t maxHeavyQueueSize = 256;
    int thumbnailMaxHeight = 180;
    int generatorVersion = 1;
    DuplicatePolicy duplicatePolicy = DuplicatePolicy::Skip;
    std::string projectBaseDirUtf8;
};

struct ImportRequest {
    std::string pathUtf8;
    bool generateThumbnail = true;
    bool generateWaveform = true;
    bool computeFullSha256 = true;
    std::chrono::milliseconds timeout{0};  // 0 = no per-job deadline
};

// Two-lane bounded async media import pipeline (FFmpeg-free; delegates probing/thumbs/waveforms
// to injected interfaces so core logic is testable with deterministic mocks).
class ImportPipeline {
public:
    using EventCallback = std::function<void(const ImportEvent &)>;

    ImportPipeline(
        AssetRegistry &registry,
        MediaCache &cache,
        std::shared_ptr<IMediaProber> prober,
        std::shared_ptr<IThumbnailGenerator> thumbnailer = nullptr,
        std::shared_ptr<IWaveformGenerator> waveformer = nullptr,
        ImportPipelineConfig config = {}
    );
    ~ImportPipeline();

    ImportPipeline(const ImportPipeline &) = delete;
    ImportPipeline &operator=(const ImportPipeline &) = delete;

    void setEventCallback(EventCallback callback);

    // Enqueues a fast-lane import job. Returns QueueFull diagnostic error if queue is at capacity.
    Result<EntityId> enqueueImport(const ImportRequest &request);

    // Enqueues a deduplicated heavy-lane derived artifact job for an already-registered asset.
    // Returns false if an identical (assetId, kind) job is already queued/running, or failure if full.
    Result<bool> enqueueDerivedArtifact(const EntityId &assetId, DerivedArtifactKind kind);

    // Cooperative per-job and global cancellation.
    bool cancelJob(const EntityId &jobId);
    void cancelAll();

    // Blocks until both lanes have no queued or active jobs (primarily for deterministic shutdown/tests).
    void waitForIdle();

    size_t activeFastQueueSize() const;
    size_t activeHeavyQueueSize() const;

private:
    struct FastJob {
        EntityId jobId;
        ImportRequest request;
        std::shared_ptr<std::stop_source> stopSource;
        std::chrono::steady_clock::time_point deadline{};
    };

    struct HeavyJob {
        EntityId jobId;
        EntityId assetId;
        DerivedArtifactKind kind = DerivedArtifactKind::PosterThumbnail;
        std::shared_ptr<std::stop_source> stopSource;
    };

    static std::string dedupeKey(const EntityId &assetId, DerivedArtifactKind kind);

    void emitEvent(const ImportEvent &ev);
    void fastWorkerLoop(std::stop_token shutdownToken);
    void heavyWorkerLoop(std::stop_token shutdownToken);
    void processFastJob(const FastJob &job, std::stop_token shutdownToken);
    void processHeavyJob(const HeavyJob &job, std::stop_token shutdownToken);

    AssetRegistry &m_registry;
    MediaCache &m_cache;
    std::shared_ptr<IMediaProber> m_prober;
    std::shared_ptr<IThumbnailGenerator> m_thumbnailer;
    std::shared_ptr<IWaveformGenerator> m_waveformer;
    ImportPipelineConfig m_config;

    mutable std::mutex m_callbackMutex;
    EventCallback m_onEvent;

    mutable std::mutex m_fastMutex;
    std::condition_variable m_fastCv;
    std::queue<FastJob> m_fastQueue;
    size_t m_fastInFlight = 0;

    mutable std::mutex m_heavyMutex;
    std::condition_variable m_heavyCv;
    std::queue<HeavyJob> m_heavyQueue;
    std::unordered_set<std::string> m_activeDerivedKeys;
    size_t m_heavyInFlight = 0;

    mutable std::mutex m_idleMutex;
    std::condition_variable m_idleCv;

    std::mutex m_cancelMutex;
    std::unordered_map<EntityId, std::shared_ptr<std::stop_source>> m_jobStops;

    std::atomic<bool> m_shuttingDown{false};
    std::vector<std::jthread> m_fastWorkers;
    std::vector<std::jthread> m_heavyWorkers;
};

}  // namespace studioflow::media
