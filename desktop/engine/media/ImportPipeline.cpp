#include "media/ImportPipeline.h"

#include "media/MediaHasher.h"
#include "media/MediaValidator.h"
#include "media/PathUtils.h"

#include <QByteArray>

#include <algorithm>

namespace studioflow::media {

ImportPipeline::ImportPipeline(
    AssetRegistry &registry,
    MediaCache &cache,
    std::shared_ptr<IMediaProber> prober,
    std::shared_ptr<IThumbnailGenerator> thumbnailer,
    std::shared_ptr<IWaveformGenerator> waveformer,
    ImportPipelineConfig config
)
    : m_registry(registry)
    , m_cache(cache)
    , m_prober(std::move(prober))
    , m_thumbnailer(std::move(thumbnailer))
    , m_waveformer(std::move(waveformer))
    , m_config(std::move(config)) {
    const size_t fastCount = std::max<size_t>(1, m_config.fastWorkers);
    const size_t heavyCount = std::max<size_t>(1, m_config.heavyWorkers);

    m_fastWorkers.reserve(fastCount);
    for (size_t i = 0; i < fastCount; ++i) {
        m_fastWorkers.emplace_back([this](std::stop_token st) { fastWorkerLoop(st); });
    }
    m_heavyWorkers.reserve(heavyCount);
    for (size_t i = 0; i < heavyCount; ++i) {
        m_heavyWorkers.emplace_back([this](std::stop_token st) { heavyWorkerLoop(st); });
    }
}

ImportPipeline::~ImportPipeline() {
    m_shuttingDown.store(true);
    cancelAll();
    for (auto &w : m_fastWorkers) {
        w.request_stop();
    }
    for (auto &w : m_heavyWorkers) {
        w.request_stop();
    }
    m_fastCv.notify_all();
    m_heavyCv.notify_all();
    m_fastWorkers.clear();
    m_heavyWorkers.clear();
}

void ImportPipeline::setEventCallback(EventCallback callback) {
    std::lock_guard lock(m_callbackMutex);
    m_onEvent = std::move(callback);
}

void ImportPipeline::emitEvent(const ImportEvent &ev) {
    EventCallback cb;
    {
        std::lock_guard lock(m_callbackMutex);
        cb = m_onEvent;
    }
    if (cb) {
        cb(ev);
    }
}

std::string ImportPipeline::dedupeKey(const EntityId &assetId, DerivedArtifactKind kind) {
    return assetId + "#" + std::to_string(static_cast<int>(kind));
}

Result<EntityId> ImportPipeline::enqueueImport(const ImportRequest &request) {
    if (m_shuttingDown.load()) {
        return Result<EntityId>::failure(ErrorCode::Cancelled, "Import pipeline is shutting down.");
    }
    if (request.pathUtf8.empty()) {
        return Result<EntityId>::failure(ErrorCode::InvalidArgument, "Import path must not be empty.");
    }

    auto stopSrc = std::make_shared<std::stop_source>();
    const EntityId jobId = common::generateId();
    std::chrono::steady_clock::time_point deadline{};
    if (request.timeout.count() > 0) {
        deadline = std::chrono::steady_clock::now() + request.timeout;
    }

    {
        std::lock_guard lock(m_fastMutex);
        if (m_fastQueue.size() >= m_config.maxFastQueueSize) {
            return Result<EntityId>::failure(ErrorCode::InvalidArgument, "Fast import queue is full.");
        }
        m_fastQueue.push(FastJob{jobId, request, stopSrc, deadline});
    }
    {
        std::lock_guard lock(m_cancelMutex);
        m_jobStops.emplace(jobId, stopSrc);
    }

    emitEvent(ImportEvent{jobId, {}, request.pathUtf8, ImportStage::Queued, std::nullopt, 0.0f,
                     MediaDiagnosticCode::None, "Queued for validation."});
    m_fastCv.notify_one();
    return Result<EntityId>::success(jobId);
}

Result<bool> ImportPipeline::enqueueDerivedArtifact(const EntityId &assetId, DerivedArtifactKind kind) {
    if (m_shuttingDown.load()) {
        return Result<bool>::failure(ErrorCode::Cancelled, "Import pipeline is shutting down.");
    }
    if (!m_registry.get(assetId).has_value()) {
        return Result<bool>::failure(ErrorCode::NotFound, "Asset not found in registry.");
    }

    const std::string key = dedupeKey(assetId, kind);
    auto stopSrc = std::make_shared<std::stop_source>();
    const EntityId jobId = common::generateId();

    {
        std::lock_guard lock(m_heavyMutex);
        if (m_activeDerivedKeys.contains(key)) {
            return Result<bool>::success(false);  // Deduplicated: already queued or running.
        }
        if (m_heavyQueue.size() >= m_config.maxHeavyQueueSize) {
            return Result<bool>::failure(ErrorCode::InvalidArgument, "Heavy derived-artifact queue is full.");
        }
        m_activeDerivedKeys.insert(key);
    }

    // Update status to Queued BEFORE pushing job so a worker cannot complete and get overwritten by Queued.
    (void)m_registry.updateArtifactStatus(
        assetId,
        kind,
        DerivedArtifactStatus{DerivedArtifactState::Queued, {}, {}}
    );

    {
        std::lock_guard lock(m_cancelMutex);
        m_jobStops.emplace(jobId, stopSrc);
    }
    {
        std::lock_guard lock(m_heavyMutex);
        m_heavyQueue.push(HeavyJob{jobId, assetId, kind, stopSrc});
    }

    m_heavyCv.notify_one();
    return Result<bool>::success(true);
}

bool ImportPipeline::cancelJob(const EntityId &jobId) {
    std::lock_guard lock(m_cancelMutex);
    auto it = m_jobStops.find(jobId);
    if (it == m_jobStops.end()) {
        return false;
    }
    it->second->request_stop();
    return true;
}

void ImportPipeline::cancelAll() {
    std::lock_guard lock(m_cancelMutex);
    for (const auto &[id, src] : m_jobStops) {
        (void)id;
        src->request_stop();
    }
}

void ImportPipeline::waitForIdle() {
    std::unique_lock idleLock(m_idleMutex);
    m_idleCv.wait(idleLock, [this]() {
        std::lock_guard fl(m_fastMutex);
        std::lock_guard hl(m_heavyMutex);
        return m_fastQueue.empty() && m_fastInFlight == 0 &&
               m_heavyQueue.empty() && m_heavyInFlight == 0;
    });
}

size_t ImportPipeline::activeFastQueueSize() const {
    std::lock_guard lock(m_fastMutex);
    return m_fastQueue.size();
}

size_t ImportPipeline::activeHeavyQueueSize() const {
    std::lock_guard lock(m_heavyMutex);
    return m_heavyQueue.size();
}

void ImportPipeline::fastWorkerLoop(std::stop_token shutdownToken) {
    while (true) {
        FastJob job;
        {
            std::unique_lock lock(m_fastMutex);
            m_fastCv.wait(lock, [this, &shutdownToken]() {
                return shutdownToken.stop_requested() || !m_fastQueue.empty();
            });
            if (shutdownToken.stop_requested() && m_fastQueue.empty()) {
                return;
            }
            if (m_fastQueue.empty()) {
                continue;
            }
            job = std::move(m_fastQueue.front());
            m_fastQueue.pop();
            ++m_fastInFlight;
        }

        processFastJob(job, shutdownToken);

        {
            std::lock_guard lock(m_cancelMutex);
            m_jobStops.erase(job.jobId);
        }
        {
            std::lock_guard lock(m_fastMutex);
            --m_fastInFlight;
        }
        m_idleCv.notify_all();
    }
}

void ImportPipeline::heavyWorkerLoop(std::stop_token shutdownToken) {
    while (true) {
        HeavyJob job;
        {
            std::unique_lock lock(m_heavyMutex);
            m_heavyCv.wait(lock, [this, &shutdownToken]() {
                return shutdownToken.stop_requested() || !m_heavyQueue.empty();
            });
            if (shutdownToken.stop_requested() && m_heavyQueue.empty()) {
                return;
            }
            if (m_heavyQueue.empty()) {
                continue;
            }
            job = std::move(m_heavyQueue.front());
            m_heavyQueue.pop();
            ++m_heavyInFlight;
        }

        processHeavyJob(job, shutdownToken);

        {
            std::lock_guard lock(m_cancelMutex);
            m_jobStops.erase(job.jobId);
        }
        {
            std::lock_guard lock(m_heavyMutex);
            m_activeDerivedKeys.erase(dedupeKey(job.assetId, job.kind));
            --m_heavyInFlight;
        }
        m_idleCv.notify_all();
    }
}

void ImportPipeline::processFastJob(const FastJob &job, std::stop_token shutdownToken) {
    const bool cancelledBeforeStart = shutdownToken.stop_requested() || job.stopSource->stop_requested();
    CancelToken cancel{job.stopSource->get_token(), job.deadline};
    if (cancelledBeforeStart || cancel.isCancelled()) {
        emitEvent(ImportEvent{job.jobId, {}, job.request.pathUtf8, ImportStage::Cancelled, std::nullopt, 0.0f,
                         MediaDiagnosticCode::None, "Import cancelled."});
        return;
    }

    // 1. Validate file.
    emitEvent(ImportEvent{job.jobId, {}, job.request.pathUtf8, ImportStage::Validating, std::nullopt, 0.1f,
                     MediaDiagnosticCode::None, "Validating media file."});
    const auto valRes = validateMediaFile(job.request.pathUtf8);
    if (!valRes.ok()) {
        emitEvent(ImportEvent{job.jobId, {}, job.request.pathUtf8, ImportStage::Failed, std::nullopt, 0.1f,
                         MediaDiagnosticCode::UnknownContainer, valRes.error->message});
        return;
    }

    // Check duplicate by canonical path before probing.
    if (const auto existingByPath = m_registry.findByPath(valRes.value->canonicalPath);
        existingByPath.has_value() && m_config.duplicatePolicy != DuplicatePolicy::ImportNew) {
        emitEvent(ImportEvent{job.jobId, *existingByPath, valRes.value->canonicalPath,
                         ImportStage::Completed, std::nullopt, 1.0f,
                         MediaDiagnosticCode::DuplicateDetected, "Asset already registered at path."});
        return;
    }

    if (shutdownToken.stop_requested() || cancel.isCancelled()) {
        emitEvent(ImportEvent{job.jobId, {}, valRes.value->canonicalPath, ImportStage::Cancelled,
                         std::nullopt, 0.2f, MediaDiagnosticCode::None, "Import cancelled."});
        return;
    }

    // 2. Fast candidate hash.
    emitEvent(ImportEvent{job.jobId, {}, valRes.value->canonicalPath, ImportStage::HashingFast,
                     std::nullopt, 0.25f, MediaDiagnosticCode::None, "Computing fast fingerprint."});
    const auto fastHashRes = computeFastHash(valRes.value->canonicalPath, cancel);
    if (!fastHashRes.ok()) {
        const bool isCancel = (fastHashRes.error->code == ErrorCode::Cancelled);
        emitEvent(ImportEvent{job.jobId, {}, valRes.value->canonicalPath,
                         isCancel ? ImportStage::Cancelled : ImportStage::Failed,
                         std::nullopt, 0.25f,
                         isCancel ? MediaDiagnosticCode::None : MediaDiagnosticCode::UnreadableFile,
                         fastHashRes.error->message});
        return;
    }

    // Note: Fast-hash matches are CANDIDATES ONLY — never silently treated as proof of equality.
    const auto hashCandidates =
        m_registry.findCandidatesByFastHash(*fastHashRes.value, valRes.value->sizeBytes);
    const bool hasHashCandidate = !hashCandidates.empty();

    // 3. Probe metadata via injected IMediaProber.
    if (m_prober == nullptr) {
        emitEvent(ImportEvent{job.jobId, {}, valRes.value->canonicalPath, ImportStage::Failed,
                         std::nullopt, 0.5f, MediaDiagnosticCode::None, "No media prober configured."});
        return;
    }
    emitEvent(ImportEvent{job.jobId, {}, valRes.value->canonicalPath, ImportStage::Probing,
                     std::nullopt, 0.5f, MediaDiagnosticCode::None, "Probing media streams."});
    const auto probeRes = m_prober->probe(valRes.value->canonicalPath, cancel);
    if (!probeRes.ok()) {
        const bool isCancel = (probeRes.error->code == ErrorCode::Cancelled);
        emitEvent(ImportEvent{job.jobId, {}, valRes.value->canonicalPath,
                         isCancel ? ImportStage::Cancelled : ImportStage::Failed,
                         std::nullopt, 0.5f,
                         cancel.isTimedOut() ? MediaDiagnosticCode::TimeoutExceeded : MediaDiagnosticCode::None,
                         probeRes.error->message});
        return;
    }

    // 4. Register AssetRecord (primary availability = Online).
    AssetRecord rec;
    rec.canonicalPath = valRes.value->canonicalPath;
    rec.uri = valRes.value->uri;
    rec.displayName = extractFilenameUtf8(valRes.value->canonicalPath);
    if (!m_config.projectBaseDirUtf8.empty()) {
        rec.relativeHint = computeRelativeHint(m_config.projectBaseDirUtf8, valRes.value->canonicalPath);
    }
    rec.availability = MediaAvailability::Online;
    rec.lastDiagnostic = hasHashCandidate ? MediaDiagnosticCode::DuplicateDetected : valRes.value->diagnostic;
    rec.fingerprint.sizeBytes = valRes.value->sizeBytes;
    rec.fingerprint.mtimeUtcMs = valRes.value->mtimeUtcMs;
    rec.fingerprint.fastHash = *fastHashRes.value;
    rec.metadata = *probeRes.value;

    const auto added = m_registry.add(std::move(rec));
    if (!added.ok()) {
        emitEvent(ImportEvent{job.jobId, {}, valRes.value->canonicalPath, ImportStage::Failed,
                         std::nullopt, 0.7f, MediaDiagnosticCode::None, added.error->message});
        return;
    }

    const EntityId assetId = *added.value;
    emitEvent(ImportEvent{job.jobId, assetId, valRes.value->canonicalPath, ImportStage::Registered,
                     std::nullopt, 0.75f,
                     hasHashCandidate ? MediaDiagnosticCode::DuplicateDetected : MediaDiagnosticCode::None,
                     hasHashCandidate ? "Registered (possible duplicate candidate detected)." : "Registered."});

    // Enqueue derived Heavy Lane jobs (failures here never turn the asset Offline).
    if (job.request.computeFullSha256) {
        (void)enqueueDerivedArtifact(assetId, DerivedArtifactKind::FullSha256);
    }
    if (job.request.generateThumbnail && m_thumbnailer != nullptr && probeRes.value->hasVideo()) {
        (void)enqueueDerivedArtifact(assetId, DerivedArtifactKind::PosterThumbnail);
    }
    if (job.request.generateWaveform && m_waveformer != nullptr && probeRes.value->hasAudio()) {
        (void)enqueueDerivedArtifact(assetId, DerivedArtifactKind::Waveform);
    }
}

void ImportPipeline::processHeavyJob(const HeavyJob &job, std::stop_token shutdownToken) {
    const auto recOpt = m_registry.get(job.assetId);
    if (!recOpt.has_value()) {
        return;
    }
    const AssetRecord rec = *recOpt;

    if (shutdownToken.stop_requested() || job.stopSource->stop_requested()) {
        (void)m_registry.updateArtifactStatus(
            job.assetId, job.kind,
            DerivedArtifactStatus{DerivedArtifactState::Cancelled, {}, "Cancelled."}
        );
        emitEvent(ImportEvent{job.jobId, job.assetId, rec.canonicalPath, ImportStage::Cancelled,
                         job.kind, 0.0f, MediaDiagnosticCode::None, "Derived job cancelled."});
        return;
    }

    CancelToken cancel{job.stopSource->get_token(), {}};
    (void)m_registry.updateArtifactStatus(
        job.assetId, job.kind,
        DerivedArtifactStatus{DerivedArtifactState::Running, {}, {}}
    );
    emitEvent(ImportEvent{job.jobId, job.assetId, rec.canonicalPath, ImportStage::GeneratingDerived,
                     job.kind, 0.8f, MediaDiagnosticCode::None, "Generating derived artifact."});

    if (job.kind == DerivedArtifactKind::FullSha256) {
        const auto shaRes = computeFullSha256(rec.canonicalPath, cancel);
        if (!shaRes.ok()) {
            const bool isCancel = (shaRes.error->code == ErrorCode::Cancelled);
            (void)m_registry.updateArtifactStatus(
                job.assetId, job.kind,
                DerivedArtifactStatus{
                    isCancel ? DerivedArtifactState::Cancelled : DerivedArtifactState::Failed,
                    {}, shaRes.error->message
                }
            );
            emitEvent(ImportEvent{job.jobId, job.assetId, rec.canonicalPath,
                             isCancel ? ImportStage::Cancelled : ImportStage::Completed,
                             job.kind, 1.0f,
                             isCancel ? MediaDiagnosticCode::None : MediaDiagnosticCode::SidecarFailed,
                             shaRes.error->message});
            return;
        }
        (void)m_registry.updateFullSha256(job.assetId, *shaRes.value);
        (void)m_registry.updateArtifactStatus(
            job.assetId, job.kind,
            DerivedArtifactStatus{DerivedArtifactState::Ready, *shaRes.value, {}}
        );
        emitEvent(ImportEvent{job.jobId, job.assetId, rec.canonicalPath, ImportStage::Completed,
                         job.kind, 1.0f, MediaDiagnosticCode::None, "Full SHA-256 ready."});
        return;
    }

    const std::string sourceIdentity = !rec.fingerprint.fullSha256.empty()
        ? rec.fingerprint.fullSha256
        : rec.fingerprint.fastHash;

    if (job.kind == DerivedArtifactKind::PosterThumbnail) {
        if (m_thumbnailer == nullptr) {
            return;
        }
        const std::string key = makeCacheKey(CacheKeyParams{
            sourceIdentity, rec.fingerprint.sizeBytes, rec.fingerprint.mtimeUtcMs,
            m_config.generatorVersion, "thumb",
            "h=" + std::to_string(m_config.thumbnailMaxHeight)
        });
        const auto thumbRes = m_thumbnailer->generate(
            rec.canonicalPath, std::nullopt, m_config.thumbnailMaxHeight, cancel
        );
        if (!thumbRes.ok()) {
            const bool isCancel = (thumbRes.error->code == ErrorCode::Cancelled);
            (void)m_registry.updateArtifactStatus(
                job.assetId, job.kind,
                DerivedArtifactStatus{
                    isCancel ? DerivedArtifactState::Cancelled : DerivedArtifactState::Failed,
                    key, thumbRes.error->message
                }
            );
            // Primary asset stays Online even if thumbnail fails.
            emitEvent(ImportEvent{job.jobId, job.assetId, rec.canonicalPath,
                             isCancel ? ImportStage::Cancelled : ImportStage::Completed,
                             job.kind, 1.0f,
                             isCancel ? MediaDiagnosticCode::None : MediaDiagnosticCode::SidecarFailed,
                             thumbRes.error->message});
            return;
        }
        QByteArray raw(
            reinterpret_cast<const char *>(thumbRes.value->pixels.data()),
            static_cast<qsizetype>(thumbRes.value->pixels.size())
        );
        const auto diskRes = m_cache.putDiskAtomic("thumbs", key, "raw", raw);
        if (!diskRes.ok()) {
            (void)m_registry.updateArtifactStatus(
                job.assetId, job.kind,
                DerivedArtifactStatus{DerivedArtifactState::Failed, key, diskRes.error->message}
            );
            emitEvent(ImportEvent{job.jobId, job.assetId, rec.canonicalPath, ImportStage::Completed,
                             job.kind, 1.0f, MediaDiagnosticCode::SidecarFailed, diskRes.error->message});
            return;
        }
        m_cache.putMemory(key, std::move(raw));
        (void)m_registry.updateArtifactStatus(
            job.assetId, job.kind,
            DerivedArtifactStatus{DerivedArtifactState::Ready, key, {}}
        );
        emitEvent(ImportEvent{job.jobId, job.assetId, rec.canonicalPath, ImportStage::Completed,
                         job.kind, 1.0f, MediaDiagnosticCode::None, "Poster thumbnail ready."});
        return;
    }

    if (job.kind == DerivedArtifactKind::Waveform) {
        if (m_waveformer == nullptr) {
            return;
        }
        const int streamIdx = (rec.metadata.has_value() && !rec.metadata->audioStreams.empty())
            ? rec.metadata->audioStreams.front().streamIndex
            : 0;
        const std::string key = makeCacheKey(CacheKeyParams{
            sourceIdentity, rec.fingerprint.sizeBytes, rec.fingerprint.mtimeUtcMs,
            m_config.generatorVersion, "waveform",
            "stream=" + std::to_string(streamIdx) + ";spb=64,512,4096"
        });
        const QString outPath = m_cache.artifactPath("waveforms", key, "sfpk");
        const auto wfRes = m_waveformer->generateToFile(rec.canonicalPath, streamIdx, outPath, cancel);
        if (!wfRes.ok()) {
            const bool isCancel = (wfRes.error->code == ErrorCode::Cancelled);
            (void)m_registry.updateArtifactStatus(
                job.assetId, job.kind,
                DerivedArtifactStatus{
                    isCancel ? DerivedArtifactState::Cancelled : DerivedArtifactState::Failed,
                    key, wfRes.error->message
                }
            );
            // Primary asset stays Online even if waveform fails.
            emitEvent(ImportEvent{job.jobId, job.assetId, rec.canonicalPath,
                             isCancel ? ImportStage::Cancelled : ImportStage::Completed,
                             job.kind, 1.0f,
                             isCancel ? MediaDiagnosticCode::None : MediaDiagnosticCode::SidecarFailed,
                             wfRes.error->message});
            return;
        }
        (void)m_registry.updateArtifactStatus(
            job.assetId, job.kind,
            DerivedArtifactStatus{DerivedArtifactState::Ready, key, {}}
        );
        emitEvent(ImportEvent{job.jobId, job.assetId, rec.canonicalPath, ImportStage::Completed,
                         job.kind, 1.0f, MediaDiagnosticCode::None, "Waveform ready."});
    }
}

}  // namespace studioflow::media
