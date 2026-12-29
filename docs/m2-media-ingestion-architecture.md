# M2 Architecture — Media Ingestion & Asset Management

This document plans **Milestone 2 (M2)** of StudioFlow's Windows desktop engine following the same architecture-first approach used for M1. It incorporates all architectural review amendments (independent `studioflow_common`, FFmpeg provenance & compliance checklist, strict hashing rules, hardened two-lane pipeline, and byte-level `.sfpk` v1 specification).

> **Status:** **M2a complete & CI-verified** (9/9 QtTest suites green on Windows MSVC x64 + Qt 6.8.1). **M2b detailed architecture plan:** see [m2b-ffmpeg-architecture.md](m2b-ffmpeg-architecture.md) (awaiting approval). M2c remains **not started**.
> **Prerequisite:** M1 Core Editing Foundation is complete and green on Windows CI (`desktop-windows`, 5/5 QtTest suites) and Linux/PostgreSQL CI (`backend`, 7/7 pytest).

---

## 1. Scope & Non-Goals

### In Scope (M2)
1. Foundational `studioflow_common` module (`EntityId`, `ErrorCode`, `EngineError`, `Result<T>`) shared by `studioflow_timeline` and `studioflow_media`.
2. Media import and file validation (path safety, magic-byte container sniffing, duplicate hints, error taxonomy).
3. Thread-safe `AssetRegistry` with immutable UUIDv4 `AssetId` values (decoupled from `timeline`!).
4. FFmpeg-based media probing (`libavformat`, `libavcodec`, `libavutil`) with RAII wrappers and timeout/cancel hooks (**M2b**).
5. Video, audio, and subtitle metadata extraction (exact `RationalRate`/`RationalTime`, color tags, SAR/PAR, rotation, CFR vs. VFR detection) (**M2b**).
6. Poster & filmstrip thumbnail generation (raw `ImageBuffer`, rotation & SAR correction) (**M2b**).
7. Hierarchical audio waveform peak format (`.sfpk` v1 in **M2a**; FFmpeg streaming generator in **M2b**).
8. Asynchronous, cancellable two-lane import pipeline with bounded queues, backpressure, and deduplication (**M2a**).
9. Missing-media detection and confidence-scored relinking (**M2a** service; **M2c** undoable command & UI).
10. Two-tier media cache architecture (bounded RAM LRU + `%LOCALAPPDATA%\StudioFlow\cache\` disk LRU) (**M2a**).
11. Offline-first synchronization adapter mapping local assets to FastAPI `/api/v1/assets` (**M2c**).
12. Mocked unit tests (**M2a**) + FFmpeg integration tests with generated fixtures (**M2b**).

### Explicit Non-Goals (Deferred to M3–M5)
- Continuous video/audio playback, transport clock, or `WASAPI` output (M3).
- `D3D11VA` hardware decoding or `QQuickRhiItem` GPU preview compositing (M4).
- Interactive QML timeline canvas or drag/trim gestures (M5).
- Media transcoding, proxy rendering execution, or export encoding (M6 / backend workers).
- Modifying M1 `RationalTime::scale` arithmetic or transition semantics.

---

## 2. Module Structure & Dependency Graph

`studioflow_media` **does not depend on `studioflow_timeline`**. Both depend on a tiny foundational target, `studioflow_common`, and `studioflow_time`.

```text
desktop/engine/
├── common/                       # studioflow_common (+ Qt6::Core for QUuid)
│   ├── CommonTypes.h             # EntityId, generateId(), ErrorCode, EngineError, Result<T>
│   └── CommonTypes.cpp
├── time/                         # studioflow_time (pure standard C++20)
├── timeline/                     # studioflow_timeline (links common, time, Qt6::Core)
│   └── Types.h                   # Re-exports studioflow::common aliases for M1 backward compatibility
├── commands/                     # studioflow_commands (links timeline)
├── project/                      # studioflow_project (links timeline, Qt6::Core)
└── media/                        # studioflow_media (links common, time, Qt6::Core — ZERO timeline/FFmpeg/GUI)
    ├── MediaTypes.h              # MediaMetadata, Stream infos, ImageBuffer, WaveformStats, AssetRecord, ArtifactStatus
    ├── MediaErrors.h             # MediaDiagnosticCode (media-local sub-codes) + Result helper builders
    ├── Interfaces.h              # IMediaProber, IThumbnailGenerator, IWaveformGenerator, CancelToken
    ├── PathUtils.{h,cpp}         # UTF-8 <-> UTF-16 Win32 \\?\ long-path normalization, URI, relativeHint
    ├── MediaValidator.{h,cpp}    # Existence, regular file, readability, size>0, magic-byte sniffing, allowlists
    ├── MediaHasher.{h,cpp}       # Fast candidate hash (first/mid/last 64 KiB) + streaming cancellable full SHA-256
    ├── AssetRegistry.{h,cpp}     # shared_mutex registry, immutable AssetId, primary vs derived artifact status
    ├── WaveformFormat.{h,cpp}    # .sfpk v1 binary encoder/decoder (IEEE CRC32, strict limits, atomic QSaveFile)
    ├── MediaCache.{h,cpp}        # Content-addressed CacheKey, RAM LRU + disk LRU budget, corruption recovery
    ├── RelinkService.{h,cpp}     # Availability sweep, candidate scan, confidence scoring, sibling prefix mapping
    ├── ImportPipeline.{h,cpp}    # Two-lane bounded pool, backpressure, cancellation, (assetId, kind) deduplication
    └── ffmpeg/                   # M2b ONLY (STUDIOFLOW_ENABLE_FFMPEG=ON -> studioflow_media_ffmpeg)
        ├── FFmpegRaii.h
        ├── FFmpegCommon.{h,cpp}
        ├── FFmpegProber.{h,cpp}
        ├── FFmpegThumbnailer.{h,cpp}
        └── FFmpegWaveformer.{h,cpp}
```

```mermaid
flowchart LR
    COMMON["studioflow_common (EntityId, Result, ErrorCode)"]
    TIME["studioflow_time (pure C++20)"]
    TL["studioflow_timeline (+ Qt6::Core)"]
    CMD["studioflow_commands"]
    PROJ["studioflow_project (+ Qt6::Core)"]
    MEDIA["studioflow_media (zero timeline/FFmpeg/GUI)"]
    FF["studioflow_media_ffmpeg (M2b optional, LGPL DLLs)"]
    APP["studioflow (QML / BackendClient)"]

    TL --> COMMON
    TL --> TIME
    CMD --> TL
    PROJ --> TL
    MEDIA --> COMMON
    MEDIA --> TIME
    FF --> MEDIA
    APP --> MEDIA
    APP -.->|"M2b when enabled"| FF
```

### Common vs. Media-Local Errors
- **`studioflow::common::ErrorCode`** (kept concise and cross-cutting):
  - Existing: `InvalidArgument`, `NotFound`, `AlreadyExists`, `Overlap`, `CycleDetected`, `InvalidTime`, `InvariantViolation`, `IoError`, `SchemaError`, `UnsupportedVersion`.
  - Added for M2: `UnsupportedFormat`, `CorruptMedia`, `MediaOffline`, `Cancelled`, `ProbeFailed`.
- **`studioflow::media::MediaDiagnosticCode`** (media-local, avoids bloating `common::ErrorCode`):
  - `None`, `ZeroByteFile`, `UnreadableFile`, `DisguisedExtension`, `UnknownContainer`, `DirectoryNotAllowed`, `TimeoutExceeded`, `QueueFull`, `DuplicateDetected`, `CacheCorrupted`, `ModifiedOnDisk`, `SidecarFailed`.

---

## 3. Asset Identity & Hashing Rules

1. **File path is location only — never asset identity.** Renaming, moving, or mounting on a different Windows drive letter (`D:\` → `E:\`) never changes `AssetId`.
2. **Fast hash (`sizeBytes` + SHA-256 of first/middle/last 64 KiB):** Identification **candidate** and duplicate-detection **hint** only. A fast-hash match must **never** be treated as proof that two files are byte-identical (files differing only outside those three windows can collide).
3. **Full SHA-256:** Authoritative **content identity** and **cache validation key**. Computed incrementally in 1 MiB streaming chunks on the Heavy Lane (never buffering the whole file in RAM) and cancellable via `CancelToken`.
4. **File modification (`ModifiedOnDisk`):** If `sizeBytes` or `fastHash` (or `fullSha256` when available) diverges from the recorded fingerprint for an existing asset, flag `ModifiedOnDisk` without silently overwriting the original `AssetId` or historical fingerprint.
5. **Relinking threshold:** Filename matching alone can never auto-relink an asset. Only verified `fullSha256` matches qualify as `VerifiedExact`; `sizeBytes + fastHash` is classified as `CandidateHigh` (strong hint requiring verification or explicit confirmation when full SHA-256 is absent).

---

## 4. FFmpeg Integration, Provenance & Licensing (M2b)

Selecting an `lgpl-shared` archive name alone does **not** establish legal compliance. Before merging **M2b**, complete all items in [third-party-notices.md](third-party-notices.md):

1. Pin an **exact release URL** (never `latest`).
2. Verify **SHA-256 checksum** before extraction in CI and setup scripts.
3. Record exact FFmpeg version, commit/build tag, archive URL, and SHA-256.
4. Audit actual `ffmpeg -buildconf` output and included dependencies.
5. Confirm **`--enable-shared`** is set and **`--enable-gpl`**, **`--enable-nonfree`**, `libx264`, `libx265`, `libfdk-aac`, `libvidstab`, etc. are **absent**.
6. Preserve corresponding source code reference and LGPL license notices shipped alongside StudioFlow DLLs.
7. Maintain [third-party-notices.md](third-party-notices.md) and a distribution-compliance checklist.
8. **Separate commercial codec/patent review:** LGPL compliance addresses software copyright only; patent obligations for codecs (e.g., H.264/AVC, H.265/HEVC, AAC) require independent legal review before commercial distribution.

Defensive runtime rules for M2b:
- RAII `std::unique_ptr` deleters for every FFmpeg object.
- `AVIOInterruptCB` wired to `CancelToken` (deadline + stop token) to abort stalled SMB/NAS reads or corrupt loops.
- Bounded `probesize` (10 MiB) and `analyzeduration` (5 s), with optional retry for broadcast MXF/TS.
- Modern FFmpeg 6/7 APIs (`AVChannelLayout`, `AV_PKT_DATA_DISPLAYMATRIX`, UTF-8 Windows paths).
- CFR vs. VFR sampling over first 120 video packets (`>2%` delta variance sets `isVfr = true`).

---

## 5. `.sfpk` v1 Binary Waveform Format Specification

All multi-byte integers are **little-endian**. Maximum limits are enforced on both write and read to prevent malicious or corrupted files from triggering excessive allocations or integer overflows.

### Hard Safety Limits
| Limit | Value | Rationale |
| --- | --- | --- |
| `kMaxFileSizeBytes` | `256 MiB` (`268,435,456`) | Bounds disk reads and prevents memory exhaustion. |
| `kMaxChannels` | `32` | Covers mono through Dolby Atmos/broadcast stems. |
| `kMaxLevels` | `16` | More than enough for multi-day recordings. |
| `kMaxBucketsPerLevel` | `16,777,216` (`2^24`) | Prevents overflow in offset/length calculations. |
| `kMinSampleRate` / `kMaxSampleRate` | `1` / `768,000` Hz | Rejects zero or absurd header rates. |

### Binary Layout

**Fixed Header (`32` bytes, offset `0x00..0x1F`):**

| Offset | Size | Type | Field | Notes |
| --- | --- | --- | --- | --- |
| `0x00` | `4` | `char[4]` | `magic` | Must equal `"SFPK"` (`0x53 0x46 0x50 0x4B`). |
| `0x04` | `4` | `uint32` | `version` | Must equal `1` (unsupported versions rejected with `UnsupportedVersion`). |
| `0x08` | `4` | `uint32` | `sampleRate` | In Hz (`1..768000`). |
| `0x0C` | `4` | `uint32` | `channels` | Channel count (`1..32`). |
| `0x10` | `8` | `uint64` | `totalFrames` | Total decoded PCM frames in source stream. |
| `0x18` | `4` | `uint32` | `numLevels` | Number of mipmap levels (`1..16`). |
| `0x1C` | `4` | `uint32` | `reserved` | Must be `0` in v1 (future flags). |

**Level Table (`24 × numLevels` bytes, starting at offset `0x20`):**

| Rel Offset | Size | Type | Field | Notes |
| --- | --- | --- | --- | --- |
| `+0x00` | `4` | `uint32` | `samplesPerBucket` | Strictly positive and strictly increasing across levels (e.g., `64, 512, 4096, 32768`). |
| `+0x04` | `4` | `uint32` | `reserved` | Must be `0` in v1. |
| `+0x08` | `8` | `uint64` | `bucketCount` | `<= kMaxBucketsPerLevel`. |
| `+0x10` | `8` | `uint64` | `dataOffsetBytes` | Exact byte offset from file start; must stay contiguous after header+table (or strictly within payload region, non-overlapping). |

*(Expected payload byte length for each level is `bucketCount × channels × 4` bytes — interleaved `(int16 min, int16 max)` normalized to `[-32768, 32767]` per channel.)*

**Payload Region:** Contiguous arrays of interleaved `int16_t min, int16_t max` pairs ordered by `[bucket][channel]`.

**Trailer (`4` bytes at EOF):**
- `uint32_t crc32`: **IEEE 802.3 CRC-32** (polynomial `0xEDB88320`, init `0xFFFFFFFF`, xorout `0xFFFFFFFF`) computed over **all preceding bytes** (`[0x00, fileSize - 4)` — covering header, level table, and full payload).

### Error & Recovery Behavior
- **Truncated file** (`size < 36`, `size < expectedHeaderAndTable`, or any level `offset + length > fileSize - 4`): reject with `CorruptMedia`.
- **Bad magic / non-zero reserved / invalid `channels`/`sampleRate`/non-monotonic `samplesPerBucket` / limit exceeded**: reject with `CorruptMedia`.
- **Unsupported `version != 1`**: reject with `UnsupportedVersion`.
- **CRC-32 mismatch**: reject with `CorruptMedia`.
- **In cache reads:** evict corrupt `.sfpk` automatically and re-enqueue waveform generation.
- **On write:** compute CRC-32 sequentially and persist atomically via `QSaveFile`.

### Cache Identity for Waveforms
Cache key includes: **`sourceContentHash`** (full SHA-256 once known; `fastHash+sizeBytes+mtimeUtc` prior to completion, never conflating two versions), **`audioStreamIndex`**, **`waveformGeneratorVersion`**, and **`samplesPerBucket` ladder parameters**. Changing generation parameters or source content invalidates cached waveforms automatically.

---

## 6. Two-Lane Asynchronous Import Pipeline

```mermaid
flowchart LR
    UI["UI Thread (enqueue / cancel / receive batched events)"]
    FAST["Fast Lane (bounded queue, 2-4 workers): Validate -> FastHash -> Probe -> Register"]
    HEAVY["Heavy Lane (bounded queue, 1-2 workers): Thumbnails -> Waveform .sfpk -> Full SHA-256"]
    CACHE["MediaCache (RAM LRU + %LOCALAPPDATA% Disk LRU)"]
    REG["AssetRegistry (shared_mutex)"]
    SYNC["AssetSyncAdapter (M2c, /api/v1/assets)"]

    UI -->|"ImportRequest + CancelToken"| FAST
    FAST -->|"upsert AssetRecord"| REG
    FAST -->|"AssetProbed event"| UI
    FAST -->|"deduped derived jobs"| HEAVY
    HEAVY --> CACHE
    HEAVY -->|"fullSha256 / artifact status"| REG
    HEAVY -->|"Progress / Completed"| UI
    REG -.->|"M2c when online"| SYNC
```

### Mandatory Safeguards
1. **Bounded queues & explicit backpressure:** Configurable `maxFastQueueSize` (default `256`) and `maxHeavyQueueSize` (default `256`). When full, `enqueue()` fails immediately with `ErrorCode::InvalidArgument` + `MediaDiagnosticCode::QueueFull` rather than growing memory unboundedly.
2. **Per-job & shutdown cancellation:** Each job holds a `CancelToken` (`std::stop_source`). Users can cancel individual assets or batches; `~ImportPipeline()` trips shutdown cancellation on every queued/active job and joins all worker threads cleanly.
3. **No unbounded RAM buffering:** Hashing streams in `1 MiB` chunks; waveform generation streams chunk-by-chunk.
4. **Atomic sidecar writes:** Every `.sfpk`, thumbnail, and cache metadata/index file uses `QSaveFile`.
5. **Decoupled primary vs. derived status:**
   - Primary asset availability (`MediaAvailability`: `PendingProbe`, `Online`, `ProxyOnly`, `Offline`, `ModifiedOnDisk`, `Error`).
   - Per-artifact `DerivedArtifactStatus` tracked independently for `PosterThumbnail`, `Waveform`, and `FullSha256` (`NotRequested`, `Queued`, `Running`, `Ready`, `Failed`, `Cancelled`).
   - A thumbnail or waveform failure **never** turns an `Online` asset into `Offline` or `Error`.
6. **Job deduplication:** An active-job set keyed by `(assetId, artifactKind)` prevents enqueueing duplicate thumbnail, waveform, or SHA-256 jobs for the same asset while one is already queued or running.

---

## 7. Missing-Media Detection & Relinking

- Startup/refresh sweep verifies file presence and fingerprint (`sizeBytes`, `fastHash`, and `fullSha256` when recorded).
- **Confidence tiers:**

| Evidence | Tier | Auto-Apply Eligible? |
| --- | --- | --- |
| `fullSha256` match (verified content identity) | `VerifiedExact` | Yes |
| `relativeHint` + `sizeBytes` + `fastHash` match | `CandidateHigh` | Opt-in / confirm when SHA-256 absent |
| Folder scan: `sizeBytes` + `fastHash` match | `CandidateHigh` | Opt-in / confirm when SHA-256 absent |
| Folder scan: `filename` + `sizeBytes` | `Medium` | No — requires user confirmation |
| Folder scan: `filename` only | `Low` | No — requires explicit user selection |

- **Sibling prefix remapping:** After relinking `D:\OldShoot\CamA\01.mov` → `E:\Archive\CamA\01.mov`, derive the replaced root prefix and propose candidate paths for sibling offline assets.

---

## 8. Media Cache Architecture

- Root: `%LOCALAPPDATA%\StudioFlow\cache\<project-id>\` (`meta/`, `thumbs/`, `waveforms/`, `tmp/`), strictly outside `.sfproj/`.
- Content-addressed `CacheKey`: `sha256(sourceIdentity | sizeBytes | mtimeUtc | generatorVersion | artifactKind | params)`.
- Bounded **Memory LRU** (default `256 MiB`) + bounded **Disk LRU** (default `2 GiB`, persisted atomically in `cache_index.json`).
- Pin/unpin support prevents eviction of active artifacts; corrupt entries are deleted and reported for regeneration.

---

## 9. Backend Database Synchronization (M2c)

- Offline-first local imports always succeed with `backendAssetId = std::nullopt`.
- State mapping: `PendingProbe → pending`, `Online/ProxyOnly → ready`, `Error → failed`, `Offline → preserve server status`.
- Exact rational metadata (`fps_num`, `fps_den`, `duration_num`, `duration_den`, `is_vfr`, `rotation_deg`, `color_space`, `streams`) stored in `media_assets.metadata_json` alongside coarse `duration_ms`/`codec`/`resolution` so backend schema v1 needs no breaking migration.

---

## 10. Acceptance Gates by Sub-Phase

| Sub-Phase | Scope | Must Pass Before Proceeding |
| --- | --- | --- |
| **M2a (Approved Now)** | `studioflow_common` extraction + `studioflow_media` (FFmpeg-free core: `MediaTypes`, `MediaErrors`, `Interfaces`, `PathUtils`, `MediaValidator`, `MediaHasher`, `AssetRegistry`, `WaveformFormat`, `MediaCache`, `RelinkService`, `ImportPipeline`) + 4 mocked QtTest suites | Compiles cleanly **without FFmpeg** on Windows MSVC x64 + Qt 6.8.1 CI; all M1 + M2a suites pass (`test_media_core`, `test_media_cache`, `test_media_pipeline`, `test_media_relink`); backend CI remains green. |
| **M2b (Hold for Review)** | Pinned, SHA-256-verified LGPL FFmpeg shared DLL archive, `third-party-notices.md` audit filled in, `studioflow_media_ffmpeg` (`FFmpegProber`, `FFmpegThumbnailer`, `FFmpegWaveformer`), `test_media_ffmpeg` | Integration tests covering: **MP4, MOV, MKV, WAV, MP3**; unsupported types; corrupted/truncated media; VFR media; rotation & SAR metadata; audio-only & video-only files; Windows long & Unicode paths; cancelled imports; duplicate imports; missing & modified source files; timeout handling. |
| **M2c (Hold for Review)** | `AssetSyncAdapter`, `BackendClient` `createAsset`/`updateAsset`, `RelinkAssetCommand`, minimal UI import status hook | Offline queue + backend sync + relink undo/redo tests green. |
